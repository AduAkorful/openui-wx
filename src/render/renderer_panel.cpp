#include "openui/wx/renderer_panel.hpp"

#include "openui/wx/utf8_stream.hpp"
#include "runtime_ffi.hpp"
#include "catalog_controls.hpp"
#include "markdown_control.hpp"
#include "media_controls.hpp"
#include "list_controls.hpp"
#include "card_controls.hpp"
#include "modal_control.hpp"
#include "flex_layout.hpp"
#include "editable_table_control.hpp"
#include "gtk_accessibility.hpp"

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/collpane.h>
#include <wx/dataview.h>
#include <wx/datectrl.h>
#include <wx/dateevt.h>
#include <wx/notebook.h>
#include <wx/radiobox.h>
#include <wx/scrolwin.h>
#include <wx/slider.h>
#include <wx/statline.h>
#include <wx/sizer.h>
#include <wx/wrapsizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/thread.h>
#include <wx/weakref.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace openui::wx {
namespace {

using detail::IngestMode;
using detail::NodeKind;
using detail::NodeView;

constexpr std::size_t no_parent = std::numeric_limits<std::size_t>::max();
using ProfileClock = std::chrono::steady_clock;

std::uint64_t elapsed_ns(ProfileClock::time_point start) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(ProfileClock::now() - start).count());
}

constexpr int max_input_length = 16 * 1024;

wxString display_text(detail::Text text) {
    return text.size ? wxString::FromUTF8(reinterpret_cast<const char*>(text.data), text.size)
                     : wxString{};
}

struct Widget {
    NodeKind kind = NodeKind::label;
    wxWindow* window = nullptr;
    wxSizer* owner = nullptr;
    wxSizer* children = nullptr;
    wxStaticText* heading = nullptr;
    wxStaticText* footer = nullptr;
    wxNotebook* notebook = nullptr;
    wxNotebook* book_owner = nullptr;
    wxWindow* child_parent = nullptr;
    detail::NativeRows data;
    wxString placeholder;
#if defined(__linux__) && defined(__WXGTK3__)
    wxString accessible_name;
#endif
    const NativeComponent* native = nullptr;
    wxWeakRef<wxWindow> native_child;
    std::optional<std::vector<NativeValue>> native_values;
    bool native_failed = false;
    const char* media_error = nullptr;
    std::size_t index = 0;
    std::uint64_t instance = 0;
    std::string component;
    std::string statement;
};

void record_change(StreamProfile* profile, WidgetChangeKind kind, const Widget& widget) {
    if (!profile) return;
    if (profile->changes.size() < 128) {
        profile->changes.push_back({kind, widget.instance, widget.component, widget.statement});
    } else {
        ++profile->omitted_changes;
    }
}

class ApplyGuard {
public:
    explicit ApplyGuard(bool& applying) : applying_(applying) { applying_ = true; }
    ~ApplyGuard() { applying_ = false; }
    ApplyGuard(const ApplyGuard&) = delete;
    ApplyGuard& operator=(const ApplyGuard&) = delete;

private:
    bool& applying_;
};

UpdateResult result_of(StreamStatus status) {
    switch (status) {
    case StreamStatus::byte_limit: return UpdateResult::byte_limit;
    case StreamStatus::invalid_utf8: return UpdateResult::invalid_utf8;
    case StreamStatus::truncated_utf8: return UpdateResult::truncated_utf8;
    default: return UpdateResult::closed;
    }
}

const char* stream_code(StreamStatus status) {
    switch (status) {
    case StreamStatus::byte_limit: return "source-byte-limit";
    case StreamStatus::invalid_utf8: return "invalid-utf8";
    case StreamStatus::truncated_utf8: return "truncated-utf8";
    default: return "stream-closed";
    }
}

} // namespace

class RendererPanel::Impl {
public:
    Impl(RendererPanel& panel, RendererOptions options, InspectionMode inspection, NativeComponentRegistry registry)
        : panel_(panel), options_(std::move(options)), inspection_mode_(inspection), registry_(std::move(registry)),
          viewport_(new wxScrolledWindow(&panel, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                         wxHSCROLL | wxVSCROLL | wxTAB_TRAVERSAL)),
          layout_(new wxBoxSizer(wxVERTICAL)) {
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(viewport_, 1, wxEXPAND);
        panel_.SetSizer(outer);
        viewport_->SetSizer(layout_);
        viewport_->SetScrollRate(panel_.FromDIP(16), panel_.FromDIP(16));
    }

    bool register_image(std::string_view source, const wxBitmap& bitmap) {
        return wxIsMainThread() && !applying_ && generation_ == 0 && images_.add(source, bitmap);
    }

    SessionId begin(bool replay = false) {
        if (!wxIsMainThread() || applying_) {
            return 0;
        }
        const ApplyGuard guard(applying_);
        replay_ = replay;
        replay_elapsed_ms_ = 0;
        clear_widgets();
        images_.clear_cache();
        diagnostics_.clear();
        inspection_.reset();
        profile_.reset();
        last_instance_ = 0;
        stream_.reset();
        runtime_.reset(create_runtime());
        active_ = false;
        if (!runtime_ || generation_ == std::numeric_limits<SessionId>::max()) {
            diagnostics_.push_back({"runtime-initialization-failed", {}});
            return 0;
        }
        if (!replay_) {
            for (const auto& permission : options_.allowed_tools) {
                if (!detail::ouwx_runtime_allow_tool(runtime_.get(), detail::view(permission.name),
                                                     permission.kind == ToolKind::mutation)) {
                    runtime_failure();
                    return 0;
                }
            }
            for (const auto& action : options_.allowed_actions) {
                if (!detail::ouwx_runtime_allow_action(runtime_.get(), detail::view(action))) {
                    runtime_failure();
                    return 0;
                }
            }
        }
        clock_start_ = std::chrono::steady_clock::now();
        stream_ = std::make_unique<Utf8Stream>(options_.source_byte_limit);
        ++generation_;
        revision_ = 0;
        delivered_ = 0;
        active_ = true;
        if (inspection_mode_ == InspectionMode::enabled) {
            inspection_ = InspectionSnapshot{generation_, revision_, {}, "{}"};
        }
        return generation_;
    }

    bool set_replay_time(SessionId session, std::uint64_t elapsed_ms) {
        if (check_session(session) != UpdateResult::applied || !replay_ || elapsed_ms < replay_elapsed_ms_) return false;
        replay_elapsed_ms_ = elapsed_ms;
        return true;
    }

    void set_stream_profiling(bool enabled) {
        if (!wxIsMainThread() || applying_) return;
        profiling_ = enabled;
        profile_.reset();
    }

    const StreamProfile* stream_profile() const noexcept {
        return wxIsMainThread() && profile_ ? &*profile_ : nullptr;
    }

    UpdateResult ingest(SessionId session, std::string_view bytes, IngestMode mode) {
        const auto gate = check_stream(session);
        if (gate == UpdateResult::wrong_thread || gate == UpdateResult::busy) return gate;
        if (profiling_) {
            profile_.emplace();
            profile_->session = session;
        }
        if (gate != UpdateResult::applied) return gate;
        const ApplyGuard guard(applying_);
        if (mode == IngestMode::batch && started_) {
            return UpdateResult::closed;
        }
        const auto status = stream_->append(bytes);
        if (status != StreamStatus::open) {
            return stream_failure(status);
        }
        if (!bytes.empty()) {
            started_ = true;
        }

        const auto source = stream_->source();
        const auto delta = source.substr(delivered_);
        if (mode == IngestMode::append && delta.empty()) {
            return UpdateResult::applied;
        }
        if (mode != IngestMode::append) {
            const auto final_status = stream_->finish();
            if (final_status != StreamStatus::finished) {
                return stream_failure(final_status);
            }
        }

        sync_clock();
        auto* profile = profile_ ? &*profile_ : nullptr;
        const auto start = profile ? ProfileClock::now() : ProfileClock::time_point{};
        const bool succeeded = detail::ouwx_runtime_ingest(runtime_.get(), detail::view(delta), mode);
        if (profile) profile->runtime_ns = elapsed_ns(start);
        if (!succeeded) return runtime_failure();
        delivered_ = source.size();
        refresh(profile);
        return UpdateResult::applied;
    }

    UpdateResult cancel(SessionId session) {
        if (const auto gate = check_session(session); gate != UpdateResult::applied) {
            return gate;
        }
        const ApplyGuard guard(applying_);
        stream_->cancel();
        deactivate();
        return UpdateResult::applied;
    }

    UpdateResult edit_source(SessionId session, std::string_view bytes) {
        if (const auto gate = check_finished(session); gate != UpdateResult::applied) {
            return gate;
        }
        const ApplyGuard guard(applying_);
        Utf8Stream patch(options_.source_byte_limit);
        const auto status = patch.append(bytes);
        if (status != StreamStatus::open) return result_of(status);
        const auto finished = patch.finish();
        if (finished != StreamStatus::finished) return result_of(finished);

        sync_clock();
        const auto result = detail::ouwx_runtime_edit(runtime_.get(), detail::view(patch.source()),
                                                       options_.source_byte_limit);
        if (result == 2) return UpdateResult::byte_limit;
        if (result == 3) return UpdateResult::busy;
        if (result != 1) return runtime_failure();
        refresh();
        return UpdateResult::applied;
    }

    std::vector<ToolRequest> poll(SessionId session) {
        if (check_finished(session) != UpdateResult::applied || replay_ || options_.allowed_tools.empty()) {
            return {};
        }
        const ApplyGuard guard(applying_);
        const auto tick = detail::ouwx_runtime_tool_tick(runtime_.get(), elapsed_millis());
        if (tick == 0) {
            runtime_failure();
            return {};
        }
        if (tick == 1) refresh();
        std::vector<ToolRequest> requests;
        const auto count = detail::ouwx_runtime_tool_count(runtime_.get());
        requests.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto tool = detail::ouwx_runtime_tool(runtime_.get(), i);
            requests.push_back({session, tool.id, detail::copy(tool.statement), detail::copy(tool.name),
                                detail::copy(tool.arguments), tool.mutation ? ToolKind::mutation : ToolKind::query,
                                tool.confirmed});
        }
        return requests;
    }

    UpdateResult confirm(SessionId session, std::uint64_t id, bool approved) {
        return operate_tool(session, [this, id, approved] {
            return detail::ouwx_runtime_confirm_tool(runtime_.get(), id, approved);
        });
    }

    UpdateResult complete(SessionId session, std::uint64_t id, bool success, std::string_view result) {
        return operate_tool(session, [this, id, success, result] {
            return detail::ouwx_runtime_complete_tool(runtime_.get(), id, success, detail::view(result));
        });
    }

    void set_text_edit_handler(std::function<void(std::string_view, std::string_view)> handler) {
        if (wxIsMainThread()) text_edit_handler_ = std::move(handler);
    }

    wxTextCtrl* text_input(std::string_view key) const {
        if (!wxIsMainThread()) return nullptr;
        const auto found = widgets_.find(std::string(key));
        if (found == widgets_.end() || found->second.kind != NodeKind::input) return nullptr;
        auto* input = static_cast<wxTextCtrl*>(found->second.window);
        return input->HasFlag(wxTE_PASSWORD) ? nullptr : input;
    }

    std::string focused_text_input_key() const {
        if (!wxIsMainThread()) return {};
        auto* focus = wxWindow::FindFocus();
        if (!focus || !panel_.IsDescendant(focus)) return {};
        for (const auto& [key, widget] : widgets_) {
            if (widget.window == focus && text_input(key)) return key;
        }
        return {};
    }

    UpdateResult replay_text_edit(SessionId session, std::string_view key, std::string_view value) {
        if (const auto gate = check_session(session); gate != UpdateResult::applied) return gate;
        if (!replay_ || !text_input(key)) return UpdateResult::closed;
        if (value.size() > 4 * static_cast<std::size_t>(max_input_length)) return UpdateResult::byte_limit;
        const auto text = display_text(detail::view(value));
        if ((!value.empty() && text.empty()) || value.find('\0') != std::string_view::npos) {
            return UpdateResult::invalid_utf8;
        }
        if (text.size() > static_cast<std::size_t>(max_input_length)) return UpdateResult::byte_limit;
        return edit(std::string(key), value);
    }

    const std::vector<Diagnostic>& diagnostics() const noexcept { return diagnostics_; }

    const InspectionSnapshot* inspection() const noexcept {
        return wxIsMainThread() && inspection_ ? &*inspection_ : nullptr;
    }

    void set_handler(std::function<void(const ActionEvent&)> handler) {
        if (wxIsMainThread()) {
            handler_ = std::move(handler);
        }
    }

private:
    detail::Session* create_runtime() {
        if (replay_) return detail::ouwx_runtime_new(nullptr, 0);
        std::vector<std::vector<detail::NativePropertySpec>> properties;
        std::vector<detail::NativeComponentSpec> components;
        properties.reserve(registry_.size());
        components.reserve(registry_.size());
        for (const auto& definition : registry_) {
            if (!definition.create || !definition.update) return nullptr;
            auto& specs = properties.emplace_back();
            specs.reserve(definition.properties.size());
            for (const auto& property : definition.properties) {
                specs.push_back({detail::view(property.name), static_cast<std::uint32_t>(property.type),
                                 property.required});
            }
            components.push_back({detail::view(definition.name), specs.data(), specs.size()});
        }
        return detail::ouwx_runtime_new(components.data(), components.size());
    }

    UpdateResult check_session(SessionId session) const {
        if (!wxIsMainThread()) {
            return UpdateResult::wrong_thread;
        }
        if (applying_) {
            return UpdateResult::busy;
        }
        if (!session || session != generation_) {
            return UpdateResult::stale_session;
        }
        return active_ ? UpdateResult::applied : UpdateResult::closed;
    }

    UpdateResult check_stream(SessionId session) const {
        const auto gate = check_session(session);
        if (gate != UpdateResult::applied) return gate;
        return stream_->status() == StreamStatus::open ? gate : UpdateResult::closed;
    }

    UpdateResult check_finished(SessionId session) const {
        const auto gate = check_session(session);
        if (gate != UpdateResult::applied) return gate;
        return stream_->status() == StreamStatus::finished ? gate : UpdateResult::closed;
    }

    std::uint64_t elapsed_millis() const {
        if (replay_) return replay_elapsed_ms_;
        const auto elapsed = std::chrono::steady_clock::now() - clock_start_;
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    }

    void sync_clock() {
        detail::ouwx_runtime_set_clock(runtime_.get(), elapsed_millis());
    }

    template <typename Operation>
    UpdateResult operate_tool(SessionId session, Operation operation) {
        if (replay_) return UpdateResult::closed;
        if (const auto gate = check_finished(session); gate != UpdateResult::applied) {
            return gate;
        }
        auto status = UpdateResult::applied;
        {
            const ApplyGuard guard(applying_);
            const auto tick = detail::ouwx_runtime_tool_tick(runtime_.get(), elapsed_millis());
            if (tick == 0) return runtime_failure();
            const auto result = operation();
            if (result == 0) return runtime_failure();
            if (result == 2) status = UpdateResult::tool_rejected;
            if (tick == 1 || result == 1) refresh();
        }
        if (status == UpdateResult::applied) dispatch_events();
        return status;
    }

    // An open modal blocks the generated content behind it, as upstream's backdrop does.
    void update_backdrop() {
        const bool blocked = std::any_of(widgets_.begin(), widgets_.end(), [](const auto& entry) {
            return entry.second.kind == NodeKind::modal
                && static_cast<detail::ModalControl*>(entry.second.window)->showing();
        });
        if (viewport_->IsThisEnabled() == blocked) viewport_->Enable(!blocked);
    }

    void deactivate() {
        runtime_.reset();
        active_ = false;
        for (auto& entry : widgets_) {
            entry.second.window->Disable();
        }
    }

    UpdateResult stream_failure(StreamStatus status) {
        diagnostics_.push_back({stream_code(status), {}});
        deactivate();
        return result_of(status);
    }

    UpdateResult runtime_failure() {
        diagnostics_.push_back({"runtime-failure", {}});
        deactivate();
        return UpdateResult::runtime_failure;
    }

    void remove(Widget& widget) {
        if (widget.book_owner) {
            const auto page = widget.book_owner->FindPage(widget.window);
            if (page != wxNOT_FOUND) widget.book_owner->RemovePage(page);
        } else {
            widget.owner->Detach(widget.window);
        }
        widget.window->Hide();
        const wxWeakRef<wxWindow> removed(widget.window);
        panel_.CallAfter([removed] {
            if (removed) removed->Destroy();
        });
    }

    void clear_widgets() {
        for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
            remove(widgets_.at(*it));
        }
        order_.clear();
        widgets_.clear();
        started_ = false;
        viewport_->Scroll(0, 0);
        viewport_->FitInside();
        panel_.Layout();
    }

    Widget create(wxWindow* parent, wxSizer* owner, wxNotebook* book_owner,
                  NodeView node, const std::string& key, const detail::NativeRows& data) {
        Widget widget;
        widget.kind = node.kind;
        widget.owner = owner;
        widget.book_owner = book_owner;
        const auto text = display_text(node.text);
        const std::weak_ptr<int> lifetime = lifetime_;
        const auto choose = [this, key, lifetime](auto* source) {
            if (lifetime.expired() || !is_current(key, source)) return;
            const auto index = source->GetSelection();
            const auto selection = index <= 0 ? no_parent : static_cast<std::size_t>(index - 1);
            select(key, selection);
        };

        switch (node.kind) {
        case NodeKind::column:
        case NodeKind::row:
        case NodeKind::page: {
            auto* container = new detail::FlexPanel(parent);
            auto* outer = new wxBoxSizer(wxVERTICAL);
            if (node.kind != NodeKind::page) {
                widget.heading = new wxStaticText(container, wxID_ANY, {});
                outer->Add(widget.heading, 0, wxEXPAND);
                widget.footer = new wxStaticText(container, wxID_ANY, {});
            }
            const auto orientation = node.kind == NodeKind::row ? wxHORIZONTAL : wxVERTICAL;
            // Wrapping is chosen at creation; the runtime gives a wrapping container its own key.
            if (node.kind != NodeKind::page && detail::FlexSpec::from(node.extent).wrap) {
                widget.children = new wxWrapSizer(orientation, wxREMOVE_LEADING_SPACES);
            } else {
                widget.children = new detail::FlexBoxSizer(orientation);
            }
            outer->Add(widget.children, 1, wxEXPAND);
            if (widget.footer) outer->Add(widget.footer, 0, wxEXPAND);
            container->SetSizer(outer);
            widget.window = container;
            break;
        }
        case NodeKind::label:
            if (node.flags & detail::markdown_label) widget.window = new detail::MarkdownLabel(parent);
            else widget.window = new wxStaticText(parent, wxID_ANY, {});
            break;
        case NodeKind::native: {
            const auto component = detail::copy(node.component);
            const auto definition = std::find_if(registry_.begin(), registry_.end(),
                [&component](const auto& entry) { return component == entry.name; });
            auto* mount = new wxPanel(parent);
            auto* layout = new wxBoxSizer(wxVERTICAL);
            mount->SetSizer(layout);
            widget.window = mount;
            if (definition != registry_.end()) {
                widget.native = &*definition;
                try {
                    widget.native_child = definition->create(mount);
                } catch (...) {
                    // The mount owns any children allocated before the factory failed.
                }
            }
            if (!widget.native_child || widget.native_child->GetParent() != mount
                || mount->GetChildren().GetCount() != 1) {
                mount->DestroyChildren();
                widget.native_failed = true;
                widget.native_child = new wxStaticText(mount, wxID_ANY, "Custom component unavailable");
            }
            layout->Add(widget.native_child.get(), 1, wxEXPAND);
            break;
        }
        case NodeKind::input: {
            auto style = node.flags & detail::multiline ? wxTE_MULTILINE : 0;
            // Password text is masked natively and excluded from text_input(), so the
            // edit observer, focus lookup and replay never see it.
            if (node.flags & detail::password) style |= wxTE_PASSWORD;
            auto* input = new wxTextCtrl(parent, wxID_ANY, text, wxDefaultPosition, wxDefaultSize, style);
            // GTK implements a native single-line length property. Other
            // controls are also bounded by the event adapter.
            if (!(style & wxTE_MULTILINE)) input->SetMaxLength(max_input_length);
            if (replay_) input->SetEditable(false);
            input->Bind(wxEVT_TEXT, [this, key, input, lifetime](wxCommandEvent&) {
                if (lifetime.expired() || !is_current(key, input)) return;
                const auto original = input->GetValue();
                const auto value = original.Left(max_input_length).utf8_string();
                if (edit(key, value) == UpdateResult::applied && text_edit_handler_ && text_input(key)) {
                    const auto handler = text_edit_handler_;
                    handler(key, value);
                }
            });
            widget.window = input;
            break;
        }
        case NodeKind::button: {
            auto* button = new wxButton(parent, wxID_ANY, {});
            button->Bind(wxEVT_BUTTON, [this, key, button, lifetime](wxCommandEvent&) {
                if (!lifetime.expired() && is_current(key, button) && button->IsEnabled()) click(key);
            });
            widget.window = button;
            break;
        }
        case NodeKind::choice: {
            auto* choice = new wxChoice(parent, wxID_ANY);
            choice->Bind(wxEVT_CHOICE, [choose, choice](wxCommandEvent&) { choose(choice); });
            widget.window = choice;
            break;
        }
        case NodeKind::radio: {
            auto* radio = new wxRadioBox(parent, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                                         choices(data, {}), 1, wxRA_SPECIFY_COLS);
            for (std::size_t i = 0; i < data.size(); ++i) {
                if (data[i].front().number) radio->Enable(i + 1, false);
            }
            radio->Bind(wxEVT_RADIOBOX, [choose, radio](wxCommandEvent&) { choose(radio); });
            widget.window = radio;
            break;
        }
        case NodeKind::check: {
            auto* checkbox = new wxCheckBox(parent, wxID_ANY, {});
            checkbox->Bind(wxEVT_CHECKBOX, [this, key, checkbox, lifetime](wxCommandEvent&) {
                if (!lifetime.expired() && is_current(key, checkbox)) {
                    select(key, checkbox->GetValue() ? 1 : 0);
                }
            });
            widget.window = checkbox;
            break;
        }
        case NodeKind::separator:
            widget.window = new wxStaticLine(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                             node.flags & detail::vertical_line ? wxLI_VERTICAL : wxLI_HORIZONTAL);
            break;
        case NodeKind::table: {
            auto* table = new wxDataViewListCtrl(parent, wxID_ANY);
            table->SetMinSize({panel_.FromDIP(200), panel_.FromDIP(150)});
            widget.window = table;
            break;
        }
        case NodeKind::notebook:
            widget.notebook = new wxNotebook(parent, wxID_ANY);
            widget.window = widget.notebook;
            break;
        case NodeKind::chart:
            widget.window = new detail::Chart(parent);
            break;
        case NodeKind::slider: {
            auto* slider = new wxSlider(parent, wxID_ANY, node.aux, 0, node.extent);
            slider->Bind(wxEVT_SLIDER, [this, key, slider, lifetime](wxCommandEvent&) {
                if (!lifetime.expired() && is_current(key, slider)) select(key, slider->GetValue());
            });
            widget.window = slider;
            break;
        }
        case NodeKind::date: {
            auto* date = new wxDatePickerCtrl(parent, wxID_ANY, wxDefaultDateTime,
                                               wxDefaultPosition, wxDefaultSize, wxDP_DROPDOWN | wxDP_ALLOWNONE);
            date->Bind(wxEVT_DATE_CHANGED, [this, key, date, lifetime](wxDateEvent&) {
                if (lifetime.expired() || !is_current(key, date)) return;
                const auto value = date->GetValue();
                edit(key, value.IsValid() ? value.FormatISODate().utf8_string() : std::string{});
            });
            widget.window = date;
            break;
        }
        case NodeKind::accordion_page: {
            auto* page = new wxCollapsiblePane(parent, wxID_ANY, text, wxDefaultPosition, wxDefaultSize,
                                                wxCP_NO_TLW_RESIZE);
            widget.child_parent = page->GetPane();
            widget.children = new wxBoxSizer(wxVERTICAL);
            widget.child_parent->SetSizer(widget.children);
            page->Bind(wxEVT_COLLAPSIBLEPANE_CHANGED, [this, key, page, lifetime](wxCollapsiblePaneEvent& event) {
                if (!lifetime.expired() && is_current(key, page)) {
                    viewport_->FitInside();
                    viewport_->Layout();
                }
                event.Skip();
            });
            widget.window = page;
            break;
        }
        case NodeKind::card_block: {
            auto* block = new detail::CardBlockControl(parent);
            widget.window = block;
            widget.child_parent = block->viewport();
            widget.children = block->items();
            break;
        }
        case NodeKind::editable_table: {
            auto* table = new detail::EditableTableControl(parent);
            table->set_on_save([this, key, table, lifetime](const std::string& json) {
                if (!lifetime.expired() && is_current(key, table)) save_table(key, json);
            });
            widget.window = table;
            break;
        }
        case NodeKind::modal: {
            auto* modal = new detail::ModalControl(parent);
            widget.window = modal;
            widget.child_parent = modal->content();
            widget.children = modal->children();
            modal->set_on_close([this, key, modal, lifetime] {
                if (lifetime.expired()) return;
                // Replay and inactive sessions close locally without writing state.
                if (is_current(key, modal)) {
                    select(key, 0);
                } else {
                    update_backdrop();
                }
            });
            break;
        }
        case NodeKind::card_item: {
            auto* card = new detail::CardItemControl(parent, node.flags & detail::card_snippet,
                                                     node.flags & detail::carousel_slide);
            widget.window = card;
            widget.children = card->contents();
            auto* button = card->action_button();
            button->Bind(wxEVT_BUTTON, [this, key, card, button, lifetime](wxCommandEvent&) {
                if (!lifetime.expired() && is_current(key, card) && button->IsShown() && button->IsEnabled()) click(key);
            });
            break;
        }
        case NodeKind::entity_list:
            widget.window = new detail::EntityListControl(parent);
            break;
        case NodeKind::list_item: {
            auto* item = new detail::ListItemControl(parent);
            auto* button = item->action_button();
            button->Bind(wxEVT_BUTTON, [this, key, item, button, lifetime](wxCommandEvent&) {
                if (!lifetime.expired() && is_current(key, item) && button->IsShown() && button->IsEnabled()) click(key);
            });
            widget.window = item;
            break;
        }
        case NodeKind::metric:
            widget.window = new detail::MetricControl(parent, node.flags & detail::metric_inline);
            break;
        case NodeKind::media:
            widget.window = new detail::MediaControl(parent);
            break;
        case NodeKind::gallery:
            widget.window = new detail::GalleryControl(parent);
            break;
        case NodeKind::markdown:
            widget.window = new detail::MarkdownControl(parent);
            break;
        case NodeKind::code: {
            auto* code = new wxTextCtrl(parent, wxID_ANY, text, wxDefaultPosition, wxDefaultSize,
                                        wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP);
            auto font = code->GetFont();
            font.SetFamily(wxFONTFAMILY_TELETYPE);
            code->SetFont(font);
            code->SetMinSize({panel_.FromDIP(180), panel_.FromDIP(100)});
            widget.window = code;
            break;
        }
        }
        if (replay_ && (node.kind == NodeKind::button || node.kind == NodeKind::choice ||
                       node.kind == NodeKind::radio || node.kind == NodeKind::check ||
                       node.kind == NodeKind::slider || node.kind == NodeKind::date)) {
            widget.window->Disable();
        }
        const auto statement = display_text(node.statement);
        if (!statement.empty()) {
            auto* named = widget.native_child ? widget.native_child.get() : widget.window;
            named->SetName("openui:" + statement);
        } else if (node.kind == NodeKind::choice || node.kind == NodeKind::radio) {
            widget.window->SetName(text);
        }
        return widget;
    }

    bool is_current(const std::string& key, const wxWindow* window) const {
        const auto found = widgets_.find(key);
        return active_ && !applying_ && !replay_ && found != widgets_.end() && found->second.window == window;
    }

    static wxArrayString choices(const detail::NativeRows& data, const wxString& placeholder) {
        wxArrayString options;
        options.Add(placeholder.empty() ? wxString("No selection") : placeholder);
        for (const auto& row : data) options.Add(row.front().text);
        return options;
    }

    detail::NativeRows read_data(std::size_t index, std::size_t rows) const {
        detail::NativeRows data;
        data.reserve(rows);
        for (std::size_t row = 0; row < rows; ++row) {
            auto& values = data.emplace_back();
            const auto count = detail::ouwx_runtime_columns(runtime_.get(), index, row);
            values.reserve(count);
            for (std::size_t column = 0; column < count; ++column) {
                const auto cell = detail::ouwx_runtime_cell(runtime_.get(), index, row, column);
                values.push_back({display_text(cell.text),
                                  std::isfinite(cell.number) ? std::optional{cell.number} : std::nullopt});
            }
        }
        return data;
    }

    bool update_native(Widget& widget) {
        if (!widget.native || widget.native_failed) return false;
        const auto child_is_attached = [&] {
            return widget.native_child && !widget.native_child->IsBeingDeleted()
                && widget.native_child->GetParent() == widget.window;
        };
        if (!child_is_attached()) {
            widget.native_failed = true;
            widget.window->Disable();
            return true;
        }

        std::vector<NativeValue> values;
        values.reserve(widget.native->properties.size());
        for (std::size_t i = 0; i < widget.native->properties.size(); ++i) {
            const auto value = detail::ouwx_runtime_native_value(runtime_.get(), widget.index, i);
            switch (static_cast<NativePropertyType>(value.kind)) {
            case NativePropertyType::string: values.emplace_back(detail::copy(value.text)); break;
            case NativePropertyType::number: values.emplace_back(value.number); break;
            case NativePropertyType::boolean: values.emplace_back(value.boolean); break;
            default: values.emplace_back(std::monostate{}); break;
            }
        }
        if (widget.native_values == values) return false;
        try {
            widget.native->update(*widget.native_child, values);
            if (child_is_attached()) {
                widget.window->Layout();
                widget.native_values = std::move(values);
                return true;
            }
        } catch (...) {
            // Host callback failed. Keep diagnostics local to this widget.
        }
        widget.native_failed = true;
        widget.window->Disable();
        return true;
    }

    bool update(Widget& widget, NodeView node, detail::NativeRows data) {
        const auto text = display_text(node.text);
        const auto hint = display_text(node.hint);
        bool changed = false;
        switch (node.kind) {
        case NodeKind::column:
        case NodeKind::row: {
            const auto orientation = node.kind == NodeKind::row ? wxHORIZONTAL : wxVERTICAL;
            auto* children = static_cast<wxBoxSizer*>(widget.children);
            if (children->GetOrientation() != orientation) {
                children->SetOrientation(orientation);
                changed = true;
            }
            if (widget.heading->GetLabelText() != text) {
                widget.heading->SetLabelText(text);
                changed = true;
            }
            changed |= widget.heading->Show(!text.empty());
            if (widget.footer->GetLabelText() != hint) {
                widget.footer->SetLabelText(hint);
                changed = true;
            }
            changed |= widget.footer->Show(!hint.empty());
            const auto spec = detail::FlexSpec::from(node.extent);
            if (auto* flex = dynamic_cast<detail::FlexBoxSizer*>(children)) changed |= flex->set_justify(spec.justify);
            changed |= static_cast<detail::FlexPanel*>(widget.window)->set_variant(spec.variant);
            // Upstream sunk cards pad all sides by space-l; clear cards pad only the sides.
            const int padding = spec.variant == 2 || spec.variant == 3 ? panel_.FromDIP(18) : 0;
            const int sides = spec.variant == 2 ? wxALL : spec.variant == 3 ? wxLEFT | wxRIGHT : 0;
            if (auto* item = widget.window->GetSizer()->GetItem(widget.children)) {
                if (item->GetBorder() != padding || (item->GetFlag() & wxALL) != sides) {
                    item->SetBorder(padding);
                    item->SetFlag((item->GetFlag() & ~wxALL) | sides);
                    changed = true;
                }
            }
            break;
        }
        case NodeKind::label: {
            auto* label = static_cast<wxStaticText*>(widget.window);
            const auto weight = node.bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL;
            if (node.flags & detail::markdown_label) {
                changed = static_cast<detail::MarkdownLabel*>(widget.window)->update(detail::copy(node.text), hint, node.bold);
                break;
            }
            if (label->GetLabelText() != text) {
                label->SetLabelText(text);
                changed = true;
            }
            auto font = label->GetFont();
            if (font.GetWeight() != weight) {
                font.SetWeight(weight);
                label->SetFont(font);
                changed = true;
            }
            break;
        }
        case NodeKind::button: {
            auto* button = static_cast<wxButton*>(widget.window);
            if (button->GetLabelText() != text) {
                button->SetLabelText(text);
                changed = true;
            }
            if (node.flags & detail::icon_button) {
                if (widget.data != data) {
                    const auto& icon = data.front();
                    const auto bundle = detail::resolve_icon(icon[0].text, icon[1].text,
                                                              static_cast<int>(*icon[2].number));
                    button->SetBitmap(bundle);
                    widget.media_error = bundle.IsOk() ? nullptr : "icon-unavailable";
                    widget.data = std::move(data);
                    changed = true;
                }
                const bool enabled = !replay_ && stream_->status() == StreamStatus::finished;
                if (button->IsThisEnabled() != enabled) {
                    button->Enable(enabled);
                    changed = true;
                }
            }
            break;
        }
        case NodeKind::input: {
            auto* input = static_cast<wxTextCtrl*>(widget.window);
            if (input->GetHint() != hint) {
                input->SetHint(hint);
                changed = true;
            }
            if (node.flags & detail::multiline) {
                const wxSize minimum(wxDefaultCoord, node.aux * input->GetCharHeight() + input->FromDIP(12));
                if (input->GetMinSize() != minimum) {
                    input->SetMinSize(minimum);
                    changed = true;
                }
            }
            if (input->GetValue() != text) {
                long from = 0;
                long to = 0;
                input->GetSelection(&from, &to);
                const auto caret = input->GetInsertionPoint();
                input->ChangeValue(text);
                changed = true;
                const auto last = input->GetLastPosition();
                if (from == to) {
                    input->SetInsertionPoint(std::min(caret, last));
                } else {
                    input->SetSelection(std::min(from, last), std::min(to, last));
                }
            }
            break;
        }
        case NodeKind::choice: {
            auto* choice = static_cast<wxChoice*>(widget.window);
            if (widget.data != data || widget.placeholder != hint || choice->GetCount() == 0) {
                choice->Set(choices(data, hint));
                changed = true;
                widget.data = std::move(data);
                widget.placeholder = hint;
            }
            if (choice->GetSelection() != node.aux + 1) {
                choice->SetSelection(node.aux + 1);
                changed = true;
            }
            break;
        }
        case NodeKind::radio: {
            auto* radio = static_cast<wxRadioBox*>(widget.window);
            if (radio->GetSelection() != node.aux + 1) {
                radio->SetSelection(node.aux + 1);
                changed = true;
            }
            break;
        }
        case NodeKind::check: {
            auto* checkbox = static_cast<wxCheckBox*>(widget.window);
            if (checkbox->GetLabelText() != text) {
                checkbox->SetLabelText(text);
                changed = true;
            }
            if (checkbox->GetValue() != (node.aux != 0)) {
                checkbox->SetValue(node.aux != 0);
                changed = true;
            }
            if (checkbox->GetToolTipText() != hint) {
                checkbox->SetToolTip(hint);
                changed = true;
            }
            const bool enabled = !replay_ && !(node.flags & detail::disabled);
            if (checkbox->IsThisEnabled() != enabled) {
                checkbox->Enable(enabled);
                changed = true;
            }
            break;
        }
        case NodeKind::table:
            changed = detail::update_table(*static_cast<wxDataViewListCtrl*>(widget.window), widget.data, data);
            if (changed) widget.data = std::move(data);
            break;
        case NodeKind::chart:
            changed = static_cast<detail::Chart*>(widget.window)->update(std::move(data), text, hint, node.aux,
                                                                         node.flags);
            break;
        case NodeKind::slider: {
            auto* slider = static_cast<wxSlider*>(widget.window);
            if (slider->GetMax() != node.extent) {
                slider->SetRange(0, node.extent);
                changed = true;
            }
            if (slider->GetValue() != node.aux) {
                slider->SetValue(node.aux);
                changed = true;
            }
            const auto help = text + ": " + hint;
            if (slider->GetToolTipText() != help) {
                slider->SetToolTip(help);
                changed = true;
            }
            break;
        }
        case NodeKind::date: {
            auto* picker = static_cast<wxDatePickerCtrl*>(widget.window);
            wxDateTime desired;
            if (!text.empty() && !desired.ParseISODate(text)) desired = wxInvalidDateTime;
            const auto current = picker->GetValue();
            if (current.IsValid() != desired.IsValid() || (desired.IsValid() && current != desired)) {
                picker->SetValue(desired);
                changed = true;
            }
            break;
        }
        case NodeKind::accordion_page:
            if (widget.window->GetLabel() != text) {
                widget.window->SetLabel(text);
                changed = true;
            }
            break;
        case NodeKind::card_block:
            changed = static_cast<detail::CardBlockControl*>(widget.window)->update(
                (node.flags & detail::card_carousel) != 0, (node.flags & detail::card_fixed) == 0, node.aux,
                (node.flags & detail::carousel_paged) != 0);
            break;
        case NodeKind::editable_table:
            changed = static_cast<detail::EditableTableControl*>(widget.window)->update(data, !replay_);
            break;
        case NodeKind::modal:
            changed = static_cast<detail::ModalControl*>(widget.window)->update(
                text, node.aux, (node.flags & detail::modal_open) != 0);
            break;
        case NodeKind::card_item:
            changed = static_cast<detail::CardItemControl*>(widget.window)->update(
                text, (node.flags & detail::card_action) != 0, !replay_ && stream_->status() == StreamStatus::finished,
                (node.flags & detail::card_tint) != 0);
            break;
        case NodeKind::entity_list:
            changed = static_cast<detail::EntityListControl*>(widget.window)->update(data, node.flags & detail::list_small);
            break;
        case NodeKind::list_item: {
            detail::ListItemSpec spec;
            spec.title = text;
            spec.subtitle = hint;
            spec.ordinal = node.aux;
            spec.image = node.flags & detail::list_image;
            spec.small = node.flags & detail::list_small;
            spec.action = node.flags & detail::list_action;
            spec.enabled = !replay_;
            const auto& row = data.front();
            spec.source = row[0].text.utf8_string();
            spec.alt = row[1].text;
            spec.action_label = row[2].text;
            auto* item = static_cast<detail::ListItemControl*>(widget.window);
            changed = item->update(spec, images_);
            widget.media_error = item->unavailable() ? "list-image-unavailable" : nullptr;
            break;
        }
        case NodeKind::metric:
            changed = static_cast<detail::MetricControl*>(widget.window)->update(text, hint, data);
            break;
        case NodeKind::media: {
            detail::MediaSpec spec;
            spec.source = detail::copy(node.text);
            spec.alt = hint;
            spec.icon = node.flags & detail::media_icon;
            spec.horizontal = node.flags & detail::media_horizontal;
            spec.bold = node.bold;
            spec.width = node.aux;
            spec.height = node.extent;
            if (!data.empty()) {
                spec.title = data[0][0].text;
                spec.subtitle = data[0][1].text;
            }
            auto* media = static_cast<detail::MediaControl*>(widget.window);
            changed = media->update(spec, images_);
            widget.media_error = media->unavailable()
                ? (spec.icon ? "icon-unavailable" : "image-unavailable") : nullptr;
            break;
        }
        case NodeKind::gallery: {
            auto* gallery = static_cast<detail::GalleryControl*>(widget.window);
            changed = gallery->update(data, images_);
            widget.media_error = gallery->unavailable() ? "gallery-image-unavailable" : nullptr;
            break;
        }
        case NodeKind::markdown:
            changed = static_cast<detail::MarkdownControl*>(widget.window)->update(detail::copy(node.text), hint);
            break;
        case NodeKind::code: {
            auto* code = static_cast<wxTextCtrl*>(widget.window);
            if (code->GetValue() != text) {
                code->ChangeValue(text);
                changed = true;
            }
            if (code->GetToolTipText() != hint) {
                code->SetToolTip(hint);
                changed = true;
            }
            break;
        }
        case NodeKind::native:
            changed = update_native(widget);
            break;
        case NodeKind::separator:
        case NodeKind::notebook:
        case NodeKind::page:
            break;
        }
        return changed;
    }

    void refresh(StreamProfile* profile = nullptr) {
        const auto start = profile ? ProfileClock::now() : ProfileClock::time_point{};
        const auto counts = detail::ouwx_runtime_counts(runtime_.get());
        std::vector<std::string> keys;
        keys.reserve(counts.nodes);
        std::vector<NodeView> views;
        views.reserve(counts.nodes);
        std::unordered_set<std::string> desired;
        for (std::size_t index = 0; index < counts.nodes; ++index) {
            const auto node = detail::ouwx_runtime_node(runtime_.get(), index);
            views.push_back(node);
            keys.push_back(detail::copy(node.key));
            desired.insert(keys.back());
        }

        std::unordered_map<wxNotebook*, wxWindow*> selected_pages;
        for (const auto& [key, widget] : widgets_) {
            if (widget.notebook && widget.notebook->GetSelection() != wxNOT_FOUND) {
                selected_pages.emplace(widget.notebook, widget.notebook->GetCurrentPage());
            }
        }
        const wxWeakRef<wxWindow> focus(wxWindow::FindFocus());

        for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
            if (!desired.contains(*it)) {
                auto widget = widgets_.find(*it);
                remove(widget->second);
                record_change(profile, WidgetChangeKind::removed, widget->second);
                widgets_.erase(widget);
            }
        }

        std::unordered_map<wxSizer*, std::size_t> positions;
        std::unordered_map<wxNotebook*, std::size_t> book_positions;
        for (std::size_t index = 0; index < views.size(); ++index) {
            const auto node = views[index];
            const auto& key = keys[index];
            wxWindow* parent = viewport_;
            wxSizer* owner = layout_;
            wxNotebook* book_owner = nullptr;
            if (node.parent != no_parent) {
                const auto& parent_widget = widgets_.at(keys[node.parent]);
                parent = parent_widget.child_parent ? parent_widget.child_parent : parent_widget.window;
                owner = parent_widget.children;
                book_owner = parent_widget.notebook;
            }
            auto data = read_data(index, node.rows);
            auto it = widgets_.find(key);
            const bool created = it == widgets_.end();
            if (created) {
                it = widgets_.emplace(key, create(parent, owner, book_owner, node, key, data)).first;
                auto& widget = it->second;
                widget.instance = ++last_instance_;
                if (node.component.size <= 128) widget.component = detail::copy(node.component);
                if (node.statement.size <= 128) widget.statement = detail::copy(node.statement);
                record_change(profile, WidgetChangeKind::created, widget);
            }
            auto& widget = it->second;
            widget.index = index;
            bool changed = update(widget, node, std::move(data));
#if defined(__linux__) && defined(__WXGTK3__)
            if (node.kind == NodeKind::input) {
                auto name = display_text(node.hint);
                if (node.parent != no_parent) {
                    const auto form = views[node.parent];
                    if (detail::copy(form.component) == "FormControl" && form.text.size) {
                        name = display_text(form.text);
                    }
                }
                if (widget.accessible_name != name) {
                    auto* input = static_cast<wxTextCtrl*>(widget.window);
                    if (detail::set_gtk_accessible_name(input->GetConnectWidget(), name)) {
                        widget.accessible_name = std::move(name);
                    }
                }
            }
#endif
            bool moved = false;

            if (book_owner) {
                const auto position = book_positions[book_owner]++;
                const auto current = book_owner->FindPage(widget.window);
                const auto label = display_text(node.text);
                if (current == wxNOT_FOUND || static_cast<std::size_t>(current) != position) {
                    if (current != wxNOT_FOUND) book_owner->RemovePage(current);
                    book_owner->InsertPage(position, widget.window, label);
                    moved = true;
                } else if (book_owner->GetPageText(position) != label) {
                    book_owner->SetPageText(position, label);
                    changed = true;
                }
            } else {
                const auto position = positions[owner]++;
                auto* item = position < owner->GetItemCount() ? owner->GetItem(position) : nullptr;
                const bool in_card_block = node.parent != no_parent && views[node.parent].kind == NodeKind::card_block;
                const bool snippet_label = node.parent != no_parent && views[node.parent].kind == NodeKind::card_item
                    && (views[node.parent].flags & detail::card_snippet) && position == 0;
                int proportion = node.kind == NodeKind::notebook || snippet_label ? 1 : 0;
                int flags = wxEXPAND | (in_card_block ? 0 : wxALL);
                int border = in_card_block ? 0 : panel_.FromDIP(4);
                if (node.parent != no_parent && (views[node.parent].kind == NodeKind::column
                                                 || views[node.parent].kind == NodeKind::row)) {
                    const auto spec = detail::FlexSpec::from(views[node.parent].extent);
                    if (spec.flex) {
                        const bool horizontal = views[node.parent].kind == NodeKind::row;
                        // Gaps come from the upstream spacing tokens, split across both neighbours.
                        flags = detail::flex_child_flags(spec, horizontal) | wxALL;
                        border = panel_.FromDIP(views[node.parent].aux) / 2;
                        // Upstream cards flex to share a row.
                        if (horizontal && detail::copy(node.component) == "Card") proportion = 1;
                    }
                }
                if (!item || item->GetWindow() != widget.window) {
                    owner->Detach(widget.window);
                    owner->Insert(position, widget.window, proportion, flags, border);
                    moved = true;
                } else if (item->GetProportion() != proportion || item->GetFlag() != flags
                           || item->GetBorder() != border) {
                    item->SetProportion(proportion);
                    item->SetFlag(flags);
                    item->SetBorder(border);
                    changed = true;
                }
            }
            if (!created && changed) record_change(profile, WidgetChangeKind::updated, widget);
            if (!created && moved) record_change(profile, WidgetChangeKind::moved, widget);
        }

        for (const auto& [book, position] : book_positions) {
            if (const auto saved = selected_pages.find(book); saved != selected_pages.end()) {
                const auto page = book->FindPage(saved->second);
                if (page != wxNOT_FOUND && book->GetSelection() != page) book->ChangeSelection(page);
            }
        }
        if (focus && wxWindow::FindFocus() != focus.get() && focus->IsShownOnScreen() && focus->IsEnabled()) {
            focus->SetFocus();
        }

        order_ = std::move(keys);
        for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
            auto& widget = widgets_.at(*it);
            if (widget.kind == NodeKind::card_block) {
                static_cast<detail::CardBlockControl*>(widget.window)->reflow();
            }
            widget.window->InvalidateBestSize();
        }
        panel_.InvalidateBestSize();
        panel_.Layout();
        viewport_->FitInside();
        viewport_->Layout();
        for (const auto& key : order_) {
            auto& widget = widgets_.at(key);
            if (widget.children) {
                if (widget.child_parent) widget.child_parent->Layout();
                widget.window->Layout();
            }
            if (widget.kind == NodeKind::modal) static_cast<detail::ModalControl*>(widget.window)->fit();
        }
        update_backdrop();

        if (profile) profile->reconciliation_ns = elapsed_ns(start);

        diagnostics_.clear();
        for (std::size_t i = 0; i < counts.diagnostics; ++i) {
            const auto diagnostic = detail::ouwx_runtime_diagnostic(runtime_.get(), i);
            diagnostics_.push_back({detail::copy(diagnostic.code), detail::copy(diagnostic.statement)});
        }
        for (const auto& key : order_) {
            const auto& widget = widgets_.at(key);
            if (widget.native_failed) {
                diagnostics_.push_back({"native-component-failed", detail::copy(views[widget.index].statement)});
            }
            if (widget.media_error) {
                diagnostics_.push_back({widget.media_error, detail::copy(views[widget.index].statement)});
            }
        }
        ++revision_;
        if (inspection_) {
            std::vector<ComponentInspection> components;
            components.reserve(views.size());
            for (const auto& node : views) {
                const auto parent = node.parent == no_parent ? std::nullopt : std::optional(node.parent);
                components.push_back({parent, detail::copy(node.component), detail::copy(node.key),
                                      detail::copy(node.statement), detail::copy(node.text)});
            }
            *inspection_ = {generation_, revision_, std::move(components),
                            detail::copy(detail::ouwx_runtime_state(runtime_.get()))};
        }
    }

    UpdateResult edit(const std::string& key, std::string_view value) {
        const ApplyGuard guard(applying_);
        const auto found = widgets_.find(key);
        if (!active_ || found == widgets_.end()) return UpdateResult::closed;
        sync_clock();
        if (!detail::ouwx_runtime_input(runtime_.get(), found->second.index, detail::view(value))) {
            return runtime_failure();
        }
        refresh();
        return UpdateResult::applied;
    }

    void save_table(const std::string& key, const std::string& json) {
        if (edit(key, json) == UpdateResult::applied) dispatch_events();
    }

    void select(const std::string& key, std::size_t selection) {
        const ApplyGuard guard(applying_);
        const auto found = widgets_.find(key);
        if (!active_ || found == widgets_.end()) return;
        sync_clock();
        if (!detail::ouwx_runtime_select(runtime_.get(), found->second.index, selection)) {
            runtime_failure();
            return;
        }
        refresh();
    }

    void click(std::string key) {
        const auto found = widgets_.find(key);
        if (!active_ || found == widgets_.end()) {
            return;
        }
        {
            const ApplyGuard guard(applying_);
            sync_clock();
            if (!detail::ouwx_runtime_click(runtime_.get(), found->second.index)) {
                runtime_failure();
                return;
            }
            refresh();
        }
        dispatch_events();
    }

    void dispatch_events() {
        const auto handler = handler_;
        if (!handler) {
            return;
        }
        const auto session = generation_;
        const auto revision = revision_;
        const auto count = detail::ouwx_runtime_counts(runtime_.get()).events;
        std::vector<ActionEvent> events;
        events.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto event = detail::ouwx_runtime_event(runtime_.get(), i);
            auto action = detail::copy(event.action);
            auto kind = ActionKind::custom;
            if (action == "continue_conversation") kind = ActionKind::continue_conversation;
            if (action == "open_url") kind = ActionKind::open_url;
            events.push_back({kind, session, revision,
                              detail::copy(event.component), detail::copy(event.statement), detail::copy(event.message),
                              detail::copy(event.context_json), detail::copy(event.form_json),
                              detail::copy(event.form_name), std::move(action), detail::copy(event.params_json)});
        }

        const wxWeakRef<RendererPanel> panel(&panel_);
        for (const auto& event : events) {
            try {
                handler(event);
            } catch (...) {
                if (panel && generation_ == session) diagnostics_.push_back({"action-handler-failed", event.statement});
                break;
            }
            if (!panel || !active_ || generation_ != session || revision_ != revision) {
                break;
            }
        }
    }

    RendererPanel& panel_;
    RendererOptions options_;
    InspectionMode inspection_mode_;
    NativeComponentRegistry registry_;
    detail::ImageRegistry images_;
    std::chrono::steady_clock::time_point clock_start_;
    wxScrolledWindow* viewport_;
    wxBoxSizer* layout_;
    std::unique_ptr<Utf8Stream> stream_;
    std::unique_ptr<detail::Session, decltype(&detail::ouwx_runtime_drop)> runtime_{
        nullptr, detail::ouwx_runtime_drop};
    std::unordered_map<std::string, Widget> widgets_;
    std::vector<std::string> order_;
    std::vector<Diagnostic> diagnostics_;
    std::optional<InspectionSnapshot> inspection_;
    std::optional<StreamProfile> profile_;
    bool profiling_ = false;
    std::uint64_t last_instance_ = 0;
    std::function<void(const ActionEvent&)> handler_;
    SessionId generation_ = 0;
    std::uint64_t revision_ = 0;
    std::size_t delivered_ = 0;
    bool active_ = false;
    bool replay_ = false;
    std::uint64_t replay_elapsed_ms_ = 0;
    std::function<void(std::string_view, std::string_view)> text_edit_handler_;
    bool started_ = false;
    bool applying_ = false;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
};

RendererPanel::RendererPanel(wxWindow* parent, RendererOptions options)
    : RendererPanel(parent, std::move(options), InspectionMode::disabled) {}

RendererPanel::RendererPanel(wxWindow* parent, RendererOptions options, InspectionMode inspection)
    : RendererPanel(parent, std::move(options), inspection, {}) {}

RendererPanel::RendererPanel(wxWindow* parent, RendererOptions options, InspectionMode inspection,
                             NativeComponentRegistry registry)
    : wxPanel(parent), impl_(std::make_unique<Impl>(*this, std::move(options), inspection, std::move(registry))) {}

RendererPanel::~RendererPanel() = default;

bool RendererPanel::register_image(std::string_view source, const wxBitmap& bitmap) {
    return impl_->register_image(source, bitmap);
}

SessionId RendererPanel::begin_stream() { return impl_->begin(); }
SessionId RendererPanel::begin_replay_stream() { return impl_->begin(true); }
bool RendererPanel::set_replay_time(SessionId session, std::uint64_t elapsed_ms) {
    return impl_->set_replay_time(session, elapsed_ms);
}
void RendererPanel::set_text_edit_handler(std::function<void(std::string_view, std::string_view)> handler) {
    impl_->set_text_edit_handler(std::move(handler));
}
wxTextCtrl* RendererPanel::text_input(std::string_view key) const { return impl_->text_input(key); }
std::string RendererPanel::focused_text_input_key() const { return impl_->focused_text_input_key(); }
UpdateResult RendererPanel::replay_text_edit(SessionId session, std::string_view key, std::string_view value) {
    return impl_->replay_text_edit(session, key, value);
}

UpdateResult RendererPanel::append_chunk(SessionId session, std::string_view bytes) {
    return impl_->ingest(session, bytes, IngestMode::append);
}

UpdateResult RendererPanel::finish_stream(SessionId session) {
    return impl_->ingest(session, {}, IngestMode::finish);
}

UpdateResult RendererPanel::cancel_stream(SessionId session) { return impl_->cancel(session); }

UpdateResult RendererPanel::replace_document(SessionId session, std::string_view source) {
    return impl_->ingest(session, source, IngestMode::batch);
}

UpdateResult RendererPanel::apply_edit(SessionId session, std::string_view patch) {
    return impl_->edit_source(session, patch);
}

std::vector<ToolRequest> RendererPanel::poll_tools(SessionId session) {
    return impl_->poll(session);
}

UpdateResult RendererPanel::confirm_mutation(SessionId session, std::uint64_t id, bool approved) {
    return impl_->confirm(session, id, approved);
}

UpdateResult RendererPanel::complete_tool(SessionId session, std::uint64_t id, bool success,
                                         std::string_view result) {
    return impl_->complete(session, id, success, result);
}

void RendererPanel::set_action_handler(std::function<void(const ActionEvent&)> handler) {
    impl_->set_handler(std::move(handler));
}

const std::vector<Diagnostic>& RendererPanel::diagnostics() const noexcept { return impl_->diagnostics(); }

void RendererPanel::set_stream_profiling(bool enabled) { impl_->set_stream_profiling(enabled); }

const StreamProfile* RendererPanel::stream_profile() const noexcept { return impl_->stream_profile(); }

const InspectionSnapshot* RendererPanel::inspection() const noexcept { return impl_->inspection(); }

} // namespace openui::wx

#include "openui/wx/renderer_panel.hpp"

#include "openui/wx/utf8_stream.hpp"
#include "runtime_ffi.hpp"

#include <wx/button.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/thread.h>
#include <wx/weakref.h>

#include <algorithm>
#include <chrono>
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
constexpr int max_input_length = 16 * 1024;

wxString display_text(detail::Text text) {
    return text.size ? wxString::FromUTF8(reinterpret_cast<const char*>(text.data), text.size)
                     : wxString{};
}

struct Widget {
    wxWindow* window = nullptr;
    wxBoxSizer* owner = nullptr;
    wxBoxSizer* children = nullptr;
    wxStaticText* heading = nullptr;
    std::size_t index = 0;
};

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
    Impl(RendererPanel& panel, RendererOptions options)
        : panel_(panel), options_(options), layout_(new wxBoxSizer(wxVERTICAL)) {
        panel_.SetSizer(layout_);
    }

    SessionId begin() {
        if (!wxIsMainThread() || applying_) {
            return 0;
        }
        const ApplyGuard guard(applying_);
        clear_widgets();
        diagnostics_.clear();
        stream_.reset();
        runtime_.reset(detail::ouwx_runtime_new());
        active_ = false;
        if (!runtime_ || generation_ == std::numeric_limits<SessionId>::max()) {
            diagnostics_.push_back({"runtime-initialization-failed", {}});
            return 0;
        }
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
        clock_start_ = std::chrono::steady_clock::now();
        stream_ = std::make_unique<Utf8Stream>(options_.source_byte_limit);
        ++generation_;
        revision_ = 0;
        delivered_ = 0;
        active_ = true;
        return generation_;
    }

    UpdateResult ingest(SessionId session, std::string_view bytes, IngestMode mode) {
        if (const auto gate = check_stream(session); gate != UpdateResult::applied) {
            return gate;
        }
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
        if (!detail::ouwx_runtime_ingest(runtime_.get(), detail::view(delta), mode)) {
            return runtime_failure();
        }
        delivered_ = source.size();
        refresh();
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
        if (check_finished(session) != UpdateResult::applied || options_.allowed_tools.empty()) {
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

    const std::vector<Diagnostic>& diagnostics() const noexcept { return diagnostics_; }

    void set_handler(std::function<void(const ActionEvent&)> handler) {
        if (wxIsMainThread()) {
            handler_ = std::move(handler);
        }
    }

private:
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
        const auto elapsed = std::chrono::steady_clock::now() - clock_start_;
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    }

    void sync_clock() {
        detail::ouwx_runtime_set_clock(runtime_.get(), elapsed_millis());
    }

    template <typename Operation>
    UpdateResult operate_tool(SessionId session, Operation operation) {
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
        widget.owner->Detach(widget.window);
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
        panel_.Layout();
    }

    Widget create(wxWindow* parent, wxBoxSizer* owner, NodeView node, const std::string& key) {
        Widget widget;
        widget.owner = owner;
        const auto text = display_text(node.text);
        const std::weak_ptr<int> lifetime = lifetime_;
        switch (node.kind) {
        case NodeKind::column:
        case NodeKind::row: {
            auto* container = new wxPanel(parent);
            auto* outer = new wxBoxSizer(wxVERTICAL);
            widget.heading = new wxStaticText(container, wxID_ANY, text);
            outer->Add(widget.heading, 0, wxEXPAND);
            widget.heading->Show(!text.empty());
            widget.children = new wxBoxSizer(node.kind == NodeKind::row ? wxHORIZONTAL : wxVERTICAL);
            outer->Add(widget.children, 1, wxEXPAND);
            container->SetSizer(outer);
            widget.window = container;
            break;
        }
        case NodeKind::label:
            widget.window = new wxStaticText(parent, wxID_ANY, text);
            break;
        case NodeKind::input: {
            auto* input = new wxTextCtrl(parent, wxID_ANY, text);
            input->SetMaxLength(max_input_length);
            input->Bind(wxEVT_TEXT, [this, key, input, lifetime](wxCommandEvent&) {
                if (lifetime.expired() || !is_current(key, input)) return;
                const auto value = input->GetValue().utf8_string();
                edit(key, value);
            });
            widget.window = input;
            break;
        }
        case NodeKind::button: {
            auto* button = new wxButton(parent, wxID_ANY, text);
            button->Bind(wxEVT_BUTTON, [this, key, button, lifetime](wxCommandEvent&) {
                if (!lifetime.expired() && is_current(key, button)) click(key);
            });
            widget.window = button;
            break;
        }
        }
        const auto statement = display_text(node.statement);
        if (!statement.empty()) {
            widget.window->SetName("openui:" + statement);
        }
        return widget;
    }

    bool is_current(const std::string& key, const wxWindow* window) const {
        const auto found = widgets_.find(key);
        return active_ && !applying_ && found != widgets_.end() && found->second.window == window;
    }

    void update(Widget& widget, NodeView node) {
        const auto text = display_text(node.text);
        switch (node.kind) {
        case NodeKind::column:
        case NodeKind::row:
            widget.children->SetOrientation(node.kind == NodeKind::row ? wxHORIZONTAL : wxVERTICAL);
            if (widget.heading->GetLabelText() != text) widget.heading->SetLabelText(text);
            widget.heading->Show(!text.empty());
            break;
        case NodeKind::label: {
            auto* label = static_cast<wxStaticText*>(widget.window);
            if (label->GetLabelText() != text) label->SetLabelText(text);
            const auto weight = node.bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL;
            auto font = label->GetFont();
            if (font.GetWeight() != weight) {
                font.SetWeight(weight);
                label->SetFont(font);
            }
            break;
        }
        case NodeKind::button: {
            auto* button = static_cast<wxButton*>(widget.window);
            if (button->GetLabelText() != text) button->SetLabelText(text);
            break;
        }
        case NodeKind::input: {
            auto* input = static_cast<wxTextCtrl*>(widget.window);
            const auto hint = display_text(node.hint);
            if (input->GetHint() != hint) input->SetHint(hint);
            if (input->GetValue() != text) {
                long from = 0;
                long to = 0;
                input->GetSelection(&from, &to);
                const auto caret = input->GetInsertionPoint();
                input->ChangeValue(text);
                const auto last = input->GetLastPosition();
                if (from == to) {
                    input->SetInsertionPoint(std::min(caret, last));
                } else {
                    input->SetSelection(std::min(from, last), std::min(to, last));
                }
            }
            break;
        }
        }
    }

    void refresh() {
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

        for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
            if (!desired.contains(*it)) {
                remove(widgets_.at(*it));
                widgets_.erase(*it);
            }
        }

        std::unordered_map<wxBoxSizer*, std::size_t> positions;
        for (std::size_t index = 0; index < views.size(); ++index) {
            const auto node = views[index];
            const auto& key = keys[index];
            wxWindow* parent = &panel_;
            auto* owner = layout_;
            if (node.parent != no_parent) {
                const auto& parent_widget = widgets_.at(keys[node.parent]);
                parent = parent_widget.window;
                owner = parent_widget.children;
            }
            auto it = widgets_.find(key);
            if (it == widgets_.end()) {
                it = widgets_.emplace(key, create(parent, owner, node, key)).first;
            }
            auto& widget = it->second;
            widget.index = index;
            update(widget, node);
            const auto position = positions[owner]++;
            const auto* item = position < owner->GetItemCount() ? owner->GetItem(position) : nullptr;
            if (!item || item->GetWindow() != widget.window) {
                owner->Detach(widget.window);
                owner->Insert(position, widget.window, 0, wxEXPAND | wxALL, panel_.FromDIP(4));
            }
        }

        order_ = std::move(keys);
        for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
            widgets_.at(*it).window->InvalidateBestSize();
        }
        panel_.InvalidateBestSize();
        panel_.Layout();
        for (const auto& key : order_) {
            auto& widget = widgets_.at(key);
            if (widget.children) widget.window->Layout();
        }

        diagnostics_.clear();
        for (std::size_t i = 0; i < counts.diagnostics; ++i) {
            const auto diagnostic = detail::ouwx_runtime_diagnostic(runtime_.get(), i);
            diagnostics_.push_back({detail::copy(diagnostic.code), detail::copy(diagnostic.statement)});
        }
        ++revision_;
    }

    void edit(const std::string& key, std::string_view value) {
        const ApplyGuard guard(applying_);
        const auto found = widgets_.find(key);
        if (!active_ || found == widgets_.end()) {
            return;
        }
        sync_clock();
        if (!detail::ouwx_runtime_input(runtime_.get(), found->second.index, detail::view(value))) {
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
    std::chrono::steady_clock::time_point clock_start_;
    wxBoxSizer* layout_;
    std::unique_ptr<Utf8Stream> stream_;
    std::unique_ptr<detail::Session, decltype(&detail::ouwx_runtime_drop)> runtime_{
        nullptr, detail::ouwx_runtime_drop};
    std::unordered_map<std::string, Widget> widgets_;
    std::vector<std::string> order_;
    std::vector<Diagnostic> diagnostics_;
    std::function<void(const ActionEvent&)> handler_;
    SessionId generation_ = 0;
    std::uint64_t revision_ = 0;
    std::size_t delivered_ = 0;
    bool active_ = false;
    bool started_ = false;
    bool applying_ = false;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
};

RendererPanel::RendererPanel(wxWindow* parent, RendererOptions options)
    : wxPanel(parent), impl_(std::make_unique<Impl>(*this, options)) {}

RendererPanel::~RendererPanel() = default;

SessionId RendererPanel::begin_stream() { return impl_->begin(); }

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

} // namespace openui::wx

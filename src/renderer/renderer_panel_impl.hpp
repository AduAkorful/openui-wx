#pragma once

// Internal to the renderer library and not installed: the private implementation
// behind openui::wx::RendererPanel, shared by the panel_*.cpp translation units.

#include "openui/wx/renderer_panel.hpp"

#include "openui/wx/utf8_stream.hpp"
#include "runtime_ffi.hpp"
#include "charts/chart_control.hpp"
#include "controls/markdown_control.hpp"
#include "controls/media_controls.hpp"
#include "controls/list_controls.hpp"
#include "controls/calm_controls.hpp"
#include "controls/card_controls.hpp"
#include "controls/code_view.hpp"
#include "controls/modal_control.hpp"
#include "controls/relayout.hpp"
#include "layout/flex_layout.hpp"
#include "controls/date_range_control.hpp"
#include "controls/choice_items.hpp"
#include "controls/range_slider.hpp"
#include "controls/table_grid.hpp"
#include "controls/text_lines.hpp"
#include "controls/toggle_controls.hpp"
#include "controls/editable_table_control.hpp"
#include "platform/gtk_accessibility.hpp"
#include "theme/vector_icons.hpp"

#include <wx/bmpbuttn.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/collpane.h>
#include <wx/dataview.h>
#include <wx/datectrl.h>
#include <wx/dateevt.h>
#include <wx/notebook.h>
#include <wx/statbmp.h>
#include <wx/scrolwin.h>
#include <wx/slider.h>
#include <wx/statline.h>
#include <wx/sizer.h>
#include <wx/dialog.h>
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
namespace detail {

inline constexpr std::size_t no_parent = std::numeric_limits<std::size_t>::max();
using ProfileClock = std::chrono::steady_clock;

inline std::uint64_t elapsed_ns(ProfileClock::time_point start) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(ProfileClock::now() - start).count());
}

inline constexpr int max_input_length = 16 * 1024;

inline wxString display_text(detail::Text text) {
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
    // The alert icon a FormControl's footer shows beside a validation error, made on first use.
    wxStaticBitmap* footer_icon = nullptr;
    wxNotebook* notebook = nullptr;
    wxNotebook* book_owner = nullptr;
    wxWindow* child_parent = nullptr;
    detail::NativeRows data;
    wxString placeholder;
    const NativeComponent* native = nullptr;
    wxWeakRef<wxWindow> native_child;
    std::optional<std::vector<NativeValue>> native_values;
    bool native_failed = false;
    const char* media_error = nullptr;
    int button_style = -1;
    std::size_t index = 0;
    std::uint64_t instance = 0;
    std::string component;
    std::string statement;
};

inline void record_change(StreamProfile* profile, WidgetChangeKind kind, const Widget& widget) {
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

inline UpdateResult result_of(StreamStatus status) {
    switch (status) {
    case StreamStatus::byte_limit: return UpdateResult::byte_limit;
    case StreamStatus::invalid_utf8: return UpdateResult::invalid_utf8;
    case StreamStatus::truncated_utf8: return UpdateResult::truncated_utf8;
    default: return UpdateResult::closed;
    }
}

inline const char* stream_code(StreamStatus status) {
    switch (status) {
    case StreamStatus::byte_limit: return "source-byte-limit";
    case StreamStatus::invalid_utf8: return "invalid-utf8";
    case StreamStatus::truncated_utf8: return "truncated-utf8";
    default: return "stream-closed";
    }
}

} // namespace detail

// The panel implementation refers to these internal names unqualified.
using detail::IngestMode;
using detail::NodeKind;
using detail::NodeView;
using detail::no_parent;
using detail::ProfileClock;
using detail::elapsed_ns;
using detail::max_input_length;
using detail::display_text;
using detail::Widget;
using detail::record_change;
using detail::ApplyGuard;
using detail::result_of;
using detail::stream_code;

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
        // Calm surfaces sit on a page tone a step away from the window colour.
        viewport_->SetBackgroundColour(detail::calm_palette().page);
        // Cards' shadows and focus outlines show over the page between them.
        detail::paint_outside_beneath(*viewport_);
        viewport_->Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
            viewport_->SetBackgroundColour(detail::calm_palette().page);
            viewport_->Refresh();
            event.Skip();
        });
        panel_.Bind(detail::EVT_OPENUI_RELAYOUT, [this](wxCommandEvent&) { schedule_relayout(); });
    }

    bool register_image(std::string_view source, const wxBitmap& bitmap);
    SessionId begin(bool replay = false);
    bool set_replay_time(SessionId session, std::uint64_t elapsed_ms);
    void set_stream_profiling(bool enabled);
    const StreamProfile* stream_profile() const noexcept;
    UpdateResult ingest(SessionId session, std::string_view bytes, IngestMode mode);
    UpdateResult cancel(SessionId session);
    UpdateResult edit_source(SessionId session, std::string_view bytes);
    std::vector<ToolRequest> poll(SessionId session);
    UpdateResult confirm(SessionId session, std::uint64_t id, bool approved);
    UpdateResult complete(SessionId session, std::uint64_t id, bool success, std::string_view result);
    void set_text_edit_handler(std::function<void(std::string_view, std::string_view)> handler);
    wxTextCtrl* text_input(std::string_view key) const;
    std::string focused_text_input_key() const;
    UpdateResult replay_text_edit(SessionId session, std::string_view key, std::string_view value);

    const std::vector<Diagnostic>& diagnostics() const noexcept { return diagnostics_; }
    const InspectionSnapshot* inspection() const noexcept;
    void set_handler(std::function<void(const ActionEvent&)> handler);

private:
    detail::Session* create_runtime();
    UpdateResult check_session(SessionId session) const;
    UpdateResult check_stream(SessionId session) const;
    UpdateResult check_finished(SessionId session) const;
    std::uint64_t elapsed_millis() const;
    void sync_clock();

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

    // Lays the document out again after widgets changed their minimum sizes.
    void relayout();
    // Coalesces requests from controls that resized themselves, such as wrapped text.
    // Whether a streamed value may be incomplete: the stream is open and the value is missing
    // or ends its unfinished last line.
    bool still_arriving(std::string_view value) const;
    void schedule_relayout();
    // An open modal blocks the generated content behind it, as upstream's backdrop does.
    void update_backdrop();
    void deactivate();
    UpdateResult stream_failure(StreamStatus status);
    UpdateResult runtime_failure();
    void remove(Widget& widget);
    void clear_widgets();

    Widget create(wxWindow* parent, wxSizer* owner, wxNotebook* book_owner,
                  NodeView node, const std::string& key);

    bool is_current(const std::string& key, const wxWindow* window) const;
    static wxArrayString choices(const detail::NativeRows& data, const wxString& placeholder);
    detail::NativeRows read_data(std::size_t index, std::size_t rows) const;
    bool update_native(Widget& widget);
    bool update(Widget& widget, NodeView node, detail::NativeRows data);
    bool show_footer(Widget& widget, const wxString& error, const wxString& hint);
    // `revealing` marks a refresh that only creates grid rows coming into view.
    void refresh(StreamProfile* profile = nullptr, bool revealing = false);
    void reveal_rows(const std::string& key);
    UpdateResult edit(const std::string& key, std::string_view value);
    void save_table(const std::string& key, const std::string& json);
    void blur(const std::string& key);
    void select(const std::string& key, std::size_t selection);
    void select_range(const std::string& key, int low, int high);
    void click(std::string key);
    void follow_link(std::string key, const std::string& url);
    void focus_first_invalid_field();
    // Names and links a field for screen readers; `control` and `form` are its parent's.
    void expose_field(const Widget& field, NodeView node, const detail::NativeRows& data, const Widget* control,
                      const NodeView* form);
    void dispatch_events();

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
    // How many body rows each table grid has created, by the grid's key.
    std::unordered_map<std::string, std::size_t> grid_rows_;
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
    bool relayout_pending_ = false;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
};

} // namespace openui::wx

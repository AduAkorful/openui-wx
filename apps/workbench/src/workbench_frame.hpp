#pragma once

// The Workbench main window. Its members are defined across the files of this directory by concern.

#include "openui/wx/renderer_panel.hpp"
#include "openui/wx/utf8_stream.hpp"
#include "report_fixture.hpp"
#include "source_trace.hpp"
#include "trace_clock.hpp"
#include "trace_report.hpp"
#include "ui_text.hpp"

#ifdef OPENUIWX_WORKBENCH_RESPONSES
#include "providers.hpp"
#include "responses_provider.hpp"
#endif

#include <wx/accel.h>
#ifdef OPENUIWX_WORKBENCH_VERIFY
#include <wx/evtloop.h>
#endif
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/file.h>
#include <wx/filedlg.h>
#include <wx/listbox.h>
#include <wx/msgdlg.h>
#include <wx/utils.h>
#include <wx/frame.h>
#include <wx/notebook.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <wx/treectrl.h>
#include <wx/wrapsizer.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

// Ends a --verify run with an exit code once the frame closes. Defined in app.cpp.
void finish_workbench_verification(wxFrame& frame, int code);

// Scripted checks of the running Workbench, defined in tests/verify.cpp.
#ifdef OPENUIWX_WORKBENCH_VERIFY
void verify_workbench(wxFrame& frame, std::function<bool()> save_trace = {});
void verify_local_workbench(wxFrame& frame);
#endif
#if defined(OPENUIWX_WORKBENCH_VERIFY) && defined(OPENUIWX_WORKBENCH_RESPONSES)
void verify_live_workbench(wxFrame& frame);
void verify_openrouter_workbench(wxFrame& frame);
void verify_local_provider_workbench(wxFrame& frame);
#endif

namespace openui::workbench {

using wx::ComponentInspection;
using wx::RendererPanel;
using wx::SessionId;
using wx::UpdateResult;
using wx::Utf8Stream;

inline constexpr std::size_t source_byte_limit = 1024 * 1024;
inline constexpr int local_chunk_interval = 120;
inline constexpr int max_chunk_bytes = 65536;

enum class Mode { replay, local, live, trace };
enum class Playback { ready, complete, cancelled, failed };

inline constexpr auto& chunks = report_chunks;

class ComponentRow final : public wxTreeItemData {
public:
    explicit ComponentRow(std::size_t index) : index(index) {}
    const std::size_t index;
};

class Workbench final : public wxFrame {
public:
    explicit Workbench(int chunk_interval, [[maybe_unused]] unsigned test_port);
    void restart_replay(bool autoplay);
    void check_trace_file(const wxString& path, bool verify_visible_form = false);

#ifdef OPENUIWX_WORKBENCH_VERIFY
    void verify_trace_difference(const wxString& path, const wxString& prefix_path);
    void verify_form_capture(const wxString& path);
    void verify_trace(const wxString& replay_path);
#endif

private:
    void begin_preview(Mode mode);
    void make_local_editor(wxNotebook& tabs);
    void run_local(bool stream);
    void stop_local();

#ifdef OPENUIWX_WORKBENCH_RESPONSES
    void add_generation_controls(wxPanel& surface, wxBoxSizer& layout);
    void update_generation_controls();
    const ProviderSettings& selected_provider() const;
    void set_live_status(const wxString& message);
    void start_generation();
    void cancel_generation();
    void poll_generation();
#endif

    void make_inspectors(wxNotebook& tabs);
    void make_trace_page(wxNotebook& tabs);
    void make_trace_differences_page(wxNotebook& tabs);
    void make_renderer_profile_page(wxNotebook& tabs);
    void refresh_renderer_profile();
    void refresh_trace_difference();
    void capture_text_position();
    UpdateResult update_stream(TraceKind kind, std::string_view bytes = {});
    void refresh_trace();
    void replay_trace();
    void reset_trace_renderer();
    void next_trace_event();
    void seek_trace(std::size_t boundary);
    void toggle_trace_playback();
    void advance_trace_seek();
    void apply_trace_event();
    void export_trace();
    void export_replay_file();
    void export_failing_prefix();
    bool save_failing_prefix(const wxString& path, std::size_t count);
    bool review_failing_prefix(std::size_t count, const wxString& path);
    void clear_prefix_command();
    void open_replay_file();
    bool load_replay_file(const wxString& path);
    bool can_advance() const;
    std::size_t chunk_count() const;
    std::string_view current_chunk() const;
    void toggle_playback();
    void advance();
    bool append_source(std::string_view chunk);
    void update_playback_controls();
    void update_playback_status();
    void show_source();
    void refresh_inspectors();
    const ComponentRow* selected_row() const;
    void update_tree(const std::vector<ComponentInspection>& components);
    void show_component();

#ifdef OPENUIWX_WORKBENCH_RESPONSES
    openui::workbench::ResponsesProvider provider_;
    wxChoice* provider_choice_ = nullptr;
    wxStaticText* provider_hint_ = nullptr;
    wxTextCtrl* prompt_ = nullptr;
    wxButton* generate_ = nullptr;
    wxButton* cancel_ = nullptr;
    std::string_view active_provider_;
    SessionId live_session_ = 0;
    unsigned test_port_ = 0;
#endif
    wxNotebook* tabs_ = nullptr;
    RendererPanel* renderer_ = nullptr;
    wxStaticText* mode_ = nullptr;
    wxButton* play_ = nullptr;
    wxButton* step_ = nullptr;
    wxButton* stop_ = nullptr;
    wxTextCtrl* editor_ = nullptr;
    wxSpinCtrl* chunk_bytes_ = nullptr;
    wxTextCtrl* source_ = nullptr;
    wxTextCtrl* diagnostics_ = nullptr;
    wxTreeCtrl* tree_ = nullptr;
    wxTextCtrl* details_ = nullptr;
    wxTextCtrl* state_ = nullptr;
    wxCheckBox* trace_arm_ = nullptr;
    wxCheckBox* trace_input_opt_in_ = nullptr;
    wxListBox* trace_rows_ = nullptr;
    wxStaticText* trace_status_ = nullptr;
    wxButton* trace_replay_ = nullptr;
    wxButton* trace_play_ = nullptr;
    wxChoice* trace_speed_ = nullptr;
    wxButton* trace_previous_ = nullptr;
    wxButton* trace_next_ = nullptr;
    wxButton* trace_export_ = nullptr;
    wxButton* trace_export_replay_ = nullptr;
    wxButton* trace_open_ = nullptr;
    wxButton* trace_first_difference_ = nullptr;
    wxPanel* trace_differences_page_ = nullptr;
    wxButton* trace_export_prefix_ = nullptr;
    wxTextCtrl* trace_prefix_command_ = nullptr;
    wxStaticText* trace_difference_event_ = nullptr;
    wxTextCtrl* trace_difference_source_ = nullptr;
    wxTextCtrl* trace_expected_ = nullptr;
    wxTextCtrl* trace_replayed_ = nullptr;
    wxStaticText* profile_event_ = nullptr;
    wxTextCtrl* captured_profile_ = nullptr;
    wxTextCtrl* replayed_profile_ = nullptr;
    std::optional<StreamMetrics> replayed_metrics_;
    SourceTrace trace_;
    TracePlaybackClock trace_clock_;
    bool checking_trace_file_ = false;
    bool verify_visible_form_ = false;
    bool verified_banner_profile_ = false;
    std::string recorded_text_focus_;
    std::uint64_t recorded_caret_ = 0;
    std::string replay_text_focus_;
    bool trace_focus_unavailable_ = false;
    bool capturing_ = false;
    std::size_t trace_position_ = 0;
    std::size_t trace_target_ = 0;
    std::size_t trace_differences_ = 0;
    std::optional<TraceDifference> first_trace_difference_;
    std::optional<TraceDifference> last_trace_difference_;
    wxTimer playback_;
    wxTimer inspector_timer_;
    wxTimer trace_timer_;
    const int replay_interval_;
    SessionId session_ = 0;
    SessionId inspected_session_ = 0;
    std::uint64_t inspected_revision_ = 0;
    std::size_t next_chunk_ = 0;
    Mode current_mode_ = Mode::replay;
    Playback playback_state_ = Playback::failed;
    std::size_t local_chunk_bytes_ = 1;
    std::string local_source_;
    std::optional<Utf8Stream> received_;
    std::vector<ComponentInspection> tree_components_;
    std::vector<wxTreeItemId> tree_items_;
};

} // namespace openui::workbench

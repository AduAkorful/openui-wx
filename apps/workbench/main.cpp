#include "openui/wx/renderer_panel.hpp"
#include "openui/wx/utf8_stream.hpp"
#include "source_trace.hpp"
#include "report_fixture.hpp"

#ifdef OPENUIWX_WORKBENCH_RESPONSES
#include "responses_provider.hpp"

#endif

#include <wx/accel.h>
#include <wx/app.h>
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

#ifdef OPENUIWX_WORKBENCH_VERIFY
void verify_workbench(wxFrame& frame, std::function<bool()> save_trace = {});
void verify_local_workbench(wxFrame& frame);
#endif

namespace {
std::optional<int> verification_result;
}

void finish_workbench_verification(wxFrame& frame, int code) {
    verification_result = code;
    frame.Close();
}
#if defined(OPENUIWX_WORKBENCH_VERIFY) && defined(OPENUIWX_WORKBENCH_RESPONSES)
void verify_live_workbench(wxFrame& frame);
void verify_openrouter_workbench(wxFrame& frame);
void verify_local_provider_workbench(wxFrame& frame);
#endif

namespace {

using openui::workbench::SourceEvent;
using openui::workbench::SourceTrace;
using openui::workbench::Structure;
using openui::workbench::StructureDetails;
using openui::workbench::StreamMetrics;
using openui::workbench::TraceKind;
using openui::workbench::structure_of;
using openui::workbench::structure_details_of;
using openui::workbench::state_fingerprint;
using openui::workbench::stream_metrics_of;
using openui::workbench::trace_name;
using openui::workbench::trace_result;
using openui::wx::ComponentInspection;
using openui::wx::RendererPanel;
using openui::wx::SessionId;
using openui::wx::UpdateResult;
using openui::wx::Utf8Stream;

constexpr std::size_t source_byte_limit = 1024 * 1024;
constexpr int local_chunk_interval = 120;
constexpr int max_chunk_bytes = 65536;

enum class Mode { replay, local, live, trace };
enum class Playback { ready, complete, cancelled, failed };


constexpr auto& chunks = openui::workbench::report_chunks;

wxString display(std::string_view text) {
    return text.empty() ? wxString{} : wxString::FromUTF8(text.data(), text.size());
}

wxTextCtrl* readonly_text(wxWindow* parent, const wxString& name, long style = 0) {
    auto* control = new wxTextCtrl(parent, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                                   wxTE_MULTILINE | wxTE_READONLY | style);
    control->SetName(name);
    return control;
}

void show_text(wxTextCtrl& control, const wxString& text) {
    if (control.GetValue() == text) return;
    long from;
    long to;
    control.GetSelection(&from, &to);
    control.ChangeValue(text);
    control.SetSelection(std::min(from, control.GetLastPosition()), std::min(to, control.GetLastPosition()));
}

#ifdef OPENUIWX_WORKBENCH_RESPONSES
using openui::workbench::ProviderResult;
using openui::workbench::ProviderStatus;
using openui::workbench::ResponsesService;

struct ProviderSettings {
    ResponsesService service;
    const char* name;
    const char* key_variable;
    const char* model_variable;
    const char* default_model;
    const char* url_variable = nullptr;
    const char* default_url = nullptr;
};

// A local server has no standard model, so Local needs OPENUIWX_LOCAL_MODEL; its key is optional.
constexpr std::array provider_settings{
    ProviderSettings{ResponsesService::openai, "OpenAI", "OPENAI_API_KEY", "OPENAI_MODEL", "gpt-5.4-mini"},
    ProviderSettings{ResponsesService::openrouter, "OpenRouter", "OPENROUTER_API_KEY", "OPENROUTER_MODEL",
                     "openai/gpt-5.4-mini"},
    ProviderSettings{ResponsesService::local, "Local", "OPENUIWX_LOCAL_API_KEY", "OPENUIWX_LOCAL_MODEL", "",
                     "OPENUIWX_LOCAL_BASE_URL", "http://localhost:11434/v1"},
};

std::string provider_model(const ProviderSettings& provider) {
    const auto* model = std::getenv(provider.model_variable);
    if (!model || !*model) return provider.default_model;
    std::string result(model);
    if (result.size() > 256 || !std::all_of(result.begin(), result.end(), [](unsigned char byte) {
            return byte > 32 && byte < 127;
        })) return {};
    return result;
}

std::string provider_base_url(const ProviderSettings& provider) {
    const auto* url = provider.url_variable ? std::getenv(provider.url_variable) : nullptr;
    return url && *url ? url : provider.default_url ? provider.default_url : "";
}

std::string provider_endpoint(const ProviderSettings& provider) {
    if (provider.service != ResponsesService::local) return {};
    return openui::workbench::local_responses_endpoint(provider_base_url(provider)).value_or(std::string{});
}

std::string provider_key(const ProviderSettings& provider) {
    const auto* key = std::getenv(provider.key_variable);
    if (!key) return {};
    std::string result(key);
    if (result.size() > 4096 || !std::all_of(result.begin(), result.end(), [](unsigned char byte) {
            return byte > 32 && byte < 127;
        })) return {};
    return result;
}

// Empty when the provider can generate; otherwise what to set before launching.
wxString provider_problem(const ProviderSettings& provider) {
    if (provider.service == ResponsesService::local) {
        if (provider_model(provider).empty()) {
            return wxString::Format("Set %s to a model your local server provides (for Ollama, a name from "
                                    "\"ollama list\") before launching.", provider.model_variable);
        }
        if (provider_endpoint(provider).empty()) {
            return wxString::Format("%s must be an https URL, or http on localhost.", provider.url_variable);
        }
        return {};
    }
    if (provider_key(provider).empty()) {
        return wxString::Format("Set %s before launching to enable live generation.", provider.key_variable);
    }
    return {};
}

wxString result_message(ProviderResult result) {
    switch (result.status) {
    case ProviderStatus::complete: return "Complete";
    case ProviderStatus::cancelled: return "Cancelled";
    case ProviderStatus::connection_error: return "Connection failed";
    case ProviderStatus::http_error: return wxString::Format("Provider returned HTTP %ld", result.http_status);
    case ProviderStatus::timeout: return "Request timed out";
    case ProviderStatus::invalid_stream: return "Invalid provider stream";
    case ProviderStatus::interrupted: return "Stream interrupted";
    case ProviderStatus::incomplete: return "Provider response incomplete";
    case ProviderStatus::refused: return "Provider refused the prompt";
    case ProviderStatus::failed: return "Provider generation failed";
    case ProviderStatus::output_limit: return "Response exceeded the size limit";
    }
    return "Unexpected provider result";
}
#endif

class ComponentRow final : public wxTreeItemData {
public:
    explicit ComponentRow(std::size_t index) : index(index) {}
    const std::size_t index;
};

struct TraceDifference {
    std::size_t event;
    UpdateResult result;
    Structure structure;
    std::uint64_t state_fingerprint;
    bool clock_set;
    std::optional<StructureDetails> details;
};

bool has_source_bytes(TraceKind kind) {
    return kind == TraceKind::append || kind == TraceKind::batch;
}

wxString format_stream_metrics(const std::optional<StreamMetrics>& metrics, const wxString& missing) {
    if (!metrics) return missing;
    const auto duration = [](const std::optional<std::uint64_t>& ns) -> wxString {
        if (!ns) return "Phase skipped";
        if (*ns < 1000) return wxString::Format("%llu ns", static_cast<unsigned long long>(*ns));
        return wxString::Format("%.3f ms", static_cast<double>(*ns) / 1'000'000.0);
    };
    auto value = "Runtime  " + duration(metrics->runtime_ns) +
        "\nNative reconciliation  " + duration(metrics->reconciliation_ns);
    if (metrics->reconciliation_ns) {
        value += "\n\nWidget changes\n";
        if (metrics->changes_omitted) value += "Widget changes omitted at capture limit.";
        else if (metrics->changes.empty()) value += "No widget changes.";
        else {
            value += "Operation / ID / Component / Statement\n";
            const auto marker = metrics->changes.rfind("\nOmitted ");
            const auto omitted = metrics->changes.starts_with("Omitted ") ? 0 :
                marker == std::string::npos ? marker : marker + 1;
            value += display(metrics->changes.substr(0, omitted));
            if (omitted != std::string::npos) {
                const auto count = metrics->changes.substr(omitted + 8);
                value += display(count.substr(0, count.find(' '))) + " widget changes omitted.";
            }
        }
    }
    return value;
}

#ifdef OPENUIWX_WORKBENCH_VERIFY
bool is_banner_event(const SourceEvent& event) {
    return event.kind == TraceKind::append && event.bytes.find("banner = Callout") != std::string::npos;
}

bool profiles_banner(const std::optional<StreamMetrics>& metrics) {
    if (!metrics || !metrics->runtime_ns || !metrics->reconciliation_ns) return false;
    bool created_banner = false;
    std::istringstream changes(metrics->changes);
    for (std::string line; std::getline(changes, line);) {
        if (line.starts_with("Created") && line.find("banner") != std::string::npos) created_banner = true;
        if (line.find("nameField") != std::string::npos &&
            (line.starts_with("Created") || line.starts_with("Removed"))) return false;
    }
    return created_banner;
}
#endif

constexpr std::size_t trace_preview_bytes = 512;

wxString escaped_trace_bytes(std::string_view bytes) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string excerpt;
    for (const unsigned char byte : bytes) {
        if (byte == '\n' || byte == '\t' || (byte >= 32 && byte <= 126 && byte != '\\')) {
            excerpt.push_back(static_cast<char>(byte));
        } else {
            excerpt += "\\x";
            excerpt.push_back(hex[byte >> 4]);
            excerpt.push_back(hex[byte & 15]);
        }
    }
    return display(excerpt);
}

wxString trace_source_excerpt(std::string_view bytes) {
    auto excerpt = escaped_trace_bytes(bytes.substr(0, trace_preview_bytes));
    if (bytes.size() > trace_preview_bytes) excerpt += display("\n…");
    return excerpt;
}

wxString trace_check_command(const wxString& path) {
    const auto quote = [](wxString argument) {
#ifdef __WXMSW__
        // PowerShell treats U+2018 through U+201B as single quotation marks.
        for (const auto quote : {"'", "‘", "’", "‚", "‛"}) {
            const auto character = display(quote);
            argument.Replace(character, character + character);
        }
#else
        argument.Replace("'", "'\\''");
#endif
        return "'" + argument + "'";
    };
    auto command = quote(wxStandardPaths::Get().GetExecutablePath()) + " --check-trace " + quote(path);
#ifdef __WXMSW__
    command.Prepend("& ");
#endif
    return command;
}

wxString trace_comparison_side(UpdateResult result, const Structure& structure,
                               const std::optional<StructureDetails>& details,
                               const std::optional<StructureDetails>& other,
                               std::optional<std::uint64_t> state, bool clock_set) {
    std::ostringstream side;
    side << "Result  " << trace_result(result)
         << "\nStructure fingerprint  " << std::hex << structure.fingerprint << std::dec;
    if (state) side << "\nState fingerprint  " << std::hex << *state << std::dec;
    if (!clock_set) side << "\nLogical clock rejected the event time.";
    const auto write_entries = [&](const std::string StructureDetails::* entries, bool numbered) {
        if (!details) {
            side << "Details unavailable.\n";
            return;
        }
        if ((details.value().*entries).empty()) {
            side << "None\n";
            return;
        }
        std::istringstream lines(details.value().*entries);
        std::istringstream comparison(other ? other.value().*entries : std::string{});
        std::string line;
        std::string counterpart;
        for (std::size_t index = 0; std::getline(lines, line); ++index) {
            const bool changed = other && (!std::getline(comparison, counterpart) || line != counterpart);
            side << (changed ? "* " : "  ");
            if (numbered) side << index << "  ";
            side << line << '\n';
        }
    };
    side << "\n\nComponents (" << structure.components << ")  [index, type, parent]\n";
    write_entries(&StructureDetails::components, true);
    side << "\nDiagnostic codes (" << structure.diagnostics << ")\n";
    write_entries(&StructureDetails::diagnostics, false);
    return display(side.str());
}

void print_trace_difference(const SourceEvent& expected, const TraceDifference& replayed, bool includes_state) {
    std::ostringstream report;
    report.imbue(std::locale::classic());
    report << R"({"type":"openui-wx-trace-difference","version":1,"event":)" << replayed.event << ",\"kind\":\"" << trace_name(expected.kind)
           << "\",\"clock_applied\":" << (replayed.clock_set ? "true" : "false");
    const auto write_side = [&](std::string_view name, UpdateResult result, const Structure& structure,
                                std::uint64_t state) {
        report << ",\"" << name << "\":{\"result\":\"" << trace_result(result)
               << "\",\"components\":" << structure.components << ",\"diagnostics\":" << structure.diagnostics
               << ",\"structure_fingerprint\":\"" << std::hex << structure.fingerprint << std::dec << '"';
        if (includes_state) report << ",\"state_fingerprint\":\"" << std::hex << state << std::dec << '"';
        report << '}';
    };
    write_side("expected", expected.result, expected.structure, expected.state_fingerprint);
    write_side("replayed", replayed.result, replayed.structure, replayed.state_fingerprint);
    report << "}\n";
    std::cerr << report.str();
}

struct TraceSpeed {
    std::string_view label;
    long double factor;
};

constexpr std::array trace_speeds{
    TraceSpeed{"0.25×", 0.25L}, TraceSpeed{"0.5×", 0.5L}, TraceSpeed{"1×", 1.0L},
    TraceSpeed{"2×", 2.0L}, TraceSpeed{"4×", 4.0L},
};
constexpr int normal_trace_speed = 2;

class TracePlaybackClock {
public:
    using Clock = std::chrono::steady_clock;

    bool running() const { return started_.has_value(); }

    void reset(std::uint64_t origin_ms) {
        origin_ms_ = origin_ms;
        elapsed_ms_ = 0;
        started_.reset();
    }

    void play(Clock::time_point now) {
        if (!running()) started_ = now;
    }

    void pause(Clock::time_point now) {
        elapsed_ms_ = elapsed(now);
        started_.reset();
    }

    void set_speed(long double speed, Clock::time_point now) {
        if (running()) {
            elapsed_ms_ = elapsed(now);
            started_ = now;
        }
        speed_ = speed;
    }

    long double remaining(std::uint64_t event_ms, Clock::time_point now) const {
        return (static_cast<long double>(event_ms - origin_ms_) - elapsed(now)) / speed_;
    }

private:
    long double elapsed(Clock::time_point now) const {
        return elapsed_ms_ + (started_
            ? std::chrono::duration<long double, std::milli>(now - *started_).count() * speed_
            : 0);
    }

    std::optional<Clock::time_point> started_;
    std::uint64_t origin_ms_ = 0;
    long double elapsed_ms_ = 0;
    long double speed_ = trace_speeds[normal_trace_speed].factor;
};

class Workbench final : public wxFrame {
public:
    explicit Workbench(int chunk_interval, [[maybe_unused]] unsigned test_port)
        : wxFrame(nullptr, wxID_ANY, "OpenUI WX Workbench"), playback_(this), inspector_timer_(this),
          trace_timer_(this), replay_interval_(chunk_interval) {
        SetSize(FromDIP(wxSize(1050, 740)));
        SetMinClientSize(FromDIP(wxSize(720, 510)));
        CreateStatusBar();

#ifdef OPENUIWX_WORKBENCH_RESPONSES
        test_port_ = test_port;
#endif

        auto* surface = new wxPanel(this);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        auto* controls = new wxBoxSizer(wxHORIZONTAL);
        mode_ = new wxStaticText(surface, wxID_ANY, "Offline replay");
        controls->Add(mode_, 1,
                      wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        play_ = new wxButton(surface, wxID_ANY, "Play", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator, "replay-play");
        step_ = new wxButton(surface, wxID_ANY, "Step", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator, "replay-step");
        auto* restart = new wxButton(surface, wxID_ANY, "Restart replay", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator, "replay-restart");
        controls->Add(play_, 0, wxRIGHT, FromDIP(6));
        controls->Add(step_, 0, wxRIGHT, FromDIP(6));
        stop_ = new wxButton(surface, wxID_ANY, "Stop local stream", wxDefaultPosition, wxDefaultSize,
                             0, wxDefaultValidator, "local-stop");
        controls->Add(stop_, 0, wxRIGHT, FromDIP(6));
        controls->Add(restart);
        layout->Add(controls, 0, wxEXPAND | wxALL, FromDIP(10));
#ifdef OPENUIWX_WORKBENCH_RESPONSES
        add_generation_controls(*surface, *layout);
#endif

        auto* splitter = new wxSplitterWindow(surface, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
        splitter->SetSashGravity(0.55);
        splitter->SetMinimumPaneSize(FromDIP(250));
        auto* preview = new wxPanel(splitter);
        auto* preview_layout = new wxBoxSizer(wxVERTICAL);
        preview_layout->Add(new wxStaticText(preview, wxID_ANY, "Native preview"), 0, wxALL, FromDIP(8));
        openui::wx::RendererOptions options;
        options.source_byte_limit = source_byte_limit;
        renderer_ = new RendererPanel(preview, options, openui::wx::InspectionMode::enabled);
        renderer_->SetName("native-preview");
        preview_layout->Add(renderer_, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(8));
        preview->SetSizer(preview_layout);
        renderer_->set_action_handler([this](const openui::wx::ActionEvent& event) {
            // Preview actions stay in this host and do not send provider requests.
            if (current_mode_ != Mode::trace) {
                SetStatusText(mode_->GetLabel() + display(" · Preview action · ") + display(event.message));
            }
        });

        renderer_->set_text_edit_handler([this](std::string_view key, std::string_view value) {
            if (!capturing_ || !trace_.includes_text_input()) return;
            trace_.record(TraceKind::text_edit, value, UpdateResult::applied, *renderer_, key);
            refresh_trace();
        });
        Bind(wxEVT_IDLE, [this](wxIdleEvent& event) {
            capture_text_position();
            event.Skip();
        });

        tabs_ = new wxNotebook(splitter, wxID_ANY);
        tabs_->SetName("inspectors");
        make_inspectors(*tabs_);
        make_local_editor(*tabs_);
        make_trace_page(*tabs_);
        make_trace_differences_page(*tabs_);
        make_renderer_profile_page(*tabs_);
        refresh_trace();
        splitter->SplitVertically(preview, tabs_, FromDIP(530));
        layout->Add(splitter, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
        surface->SetSizer(layout);
        auto* frame_layout = new wxBoxSizer(wxVERTICAL);
        frame_layout->Add(surface, 1, wxEXPAND);
        SetSizer(frame_layout);

        play_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggle_playback(); });
        step_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { advance(); });
        const wxAcceleratorEntry step_key(wxACCEL_NORMAL, WXK_F6, step_->GetId());
        SetAcceleratorTable(wxAcceleratorTable(1, &step_key));
        Bind(wxEVT_MENU, [this](wxCommandEvent&) {
            if (step_->IsEnabled()) advance();
        }, step_->GetId());
        stop_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { stop_local(); });
        restart->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { restart_replay(false); });
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            if (playback_.IsRunning()) advance();
        }, playback_.GetId());
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
#ifdef OPENUIWX_WORKBENCH_RESPONSES
            poll_generation();
#endif
            refresh_inspectors();
        }, inspector_timer_.GetId());
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { advance_trace_seek(); }, trace_timer_.GetId());
    }

    void restart_replay(bool autoplay) {
        begin_preview(Mode::replay);
        if (session_) {
            advance();
            if (autoplay && playback_state_ == Playback::ready) playback_.Start(replay_interval_);
        }
        update_playback_status();
        inspector_timer_.Start(125);
    }

    void check_trace_file(const wxString& path, bool verify_visible_form = false) {
        if (path.empty()) {
            std::cerr << "Usage: openuiwx_workbench --check-trace PATH\n";
            finish_workbench_verification(*this, 2);
            return;
        }
        if (!load_replay_file(path) || !session_) {
            std::cerr << "Could not open a replayable source trace.\n";
            finish_workbench_verification(*this, 2);
            return;
        }
        checking_trace_file_ = true;
        verify_visible_form_ = verify_visible_form;
        seek_trace(trace_.events().size());
    }

#ifdef OPENUIWX_WORKBENCH_VERIFY
    void verify_trace_difference(const wxString& path, const wxString& prefix_path) {
        if (!load_replay_file(path) || trace_.events().size() < 2) {
            finish_workbench_verification(*this, 1);
            return;
        }
        while (trace_next_->IsEnabled()) next_trace_event();
        const bool legacy = !trace_.events()[1].details;
        const bool found_first = first_trace_difference_ && first_trace_difference_->event == 2 &&
            last_trace_difference_ && last_trace_difference_->event == trace_.events().size();
        wxCommandEvent button(wxEVT_BUTTON, trace_first_difference_->GetId());
        trace_first_difference_->ProcessWindowEvent(button);
        if (trace_timer_.IsRunning()) {
            wxEventLoop loop;
            wxTimer poll;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            poll.Bind(wxEVT_TIMER, [&](wxTimerEvent&) {
                if (!trace_timer_.IsRunning() || std::chrono::steady_clock::now() >= deadline) loop.Exit();
            });
            if (poll.Start(5)) loop.Run();
        }
        const bool details_match = found_first && trace_position_ == 2 &&
            tabs_->GetCurrentPage() == trace_differences_page_ &&
            trace_difference_event_->GetLabel().Contains("Source bytes [0, ") &&
            (legacy
                ? trace_expected_->GetValue().Contains("Details unavailable.") &&
                  trace_replayed_->GetValue().Contains("0  TextContent")
                : trace_difference_source_->GetValue().Contains("UnknownTraceWidget") &&
                  trace_expected_->GetValue().Contains("* 0  InlineHeader") &&
                  trace_replayed_->GetValue().Contains("Components (0)") &&
                  trace_replayed_->GetValue().Contains("* unknown-component"));
        if (!details_match) {
            std::cerr << "The difference inspector did not show the first differing event.\n";
            finish_workbench_verification(*this, 1);
            return;
        }
        if (!prefix_path.empty()) {
            if (!trace_export_prefix_->IsEnabled() || !save_failing_prefix(prefix_path, first_trace_difference_->event)
                || !trace_prefix_command_->IsShown() ||
                !trace_prefix_command_->GetValue().Contains(" --check-trace ")) {
                std::cerr << "The difference inspector could not save its prefix and reproduction command.\n";
                finish_workbench_verification(*this, 1);
                return;
            }
            const auto prefix = SourceTrace::read_replay(prefix_path);
            if (!prefix || !prefix->is_prefix() || prefix->events().size() != 2) {
                std::cerr << "The exported prefix did not stop at the first difference.\n";
                finish_workbench_verification(*this, 1);
                return;
            }
            const auto unmarked_path = prefix_path + ".unmarked";
            // The replay header stores flags after the signature, session ID, and event count.
            constexpr wxFileOffset flags_offset = 24;
            constexpr char clear_flags = 0;
            if (!trace_.write_failing_prefix(unmarked_path, first_trace_difference_->event)) {
                finish_workbench_verification(*this, 1);
                return;
            }
            wxFile unmarked(unmarked_path, wxFile::read_write);
            if (unmarked.Seek(flags_offset) != flags_offset || unmarked.Write(&clear_flags, 1) != 1 ||
                !unmarked.Close()) {
                finish_workbench_verification(*this, 1);
                return;
            }
        }
        finish_workbench_verification(*this, 0);
    }

    void verify_form_capture(const wxString& path) {
        trace_arm_->SetValue(true);
        trace_input_opt_in_->SetValue(true);
        restart_replay(false);
        verify_workbench(*this, [this, path] {
            const auto& events = trace_.events();
            const bool captured_edit = std::ranges::any_of(events, [](const auto& event) {
                return event.kind == TraceKind::text_edit && event.bytes == "Axda";
            });
            const bool captured_caret = std::ranges::any_of(events, [](const auto& event) {
                return event.kind == TraceKind::text_position && event.caret == 2 && !event.input_key.empty();
            });
            const auto banner = std::ranges::find_if(events, is_banner_event);
            if (banner == events.end() || !profiles_banner(banner->metrics)) {
                std::cerr << "The captured banner update did not show native widget reuse.\n";
                return false;
            }
            trace_rows_->SetSelection(static_cast<int>(banner - events.begin()));
            refresh_renderer_profile();
            if (!captured_profile_->GetValue().Contains("Created") ||
                !captured_profile_->GetValue().Contains("banner") ||
                replayed_profile_->GetValue() != "Replay this event to measure it again.") {
                std::cerr << "The Renderer tab did not show the selected capture.\n";
                return false;
            }
            const auto summary = trace_.summary_jsonl();
            return captured_edit && captured_caret && summary.find("Axda") == std::string::npos &&
                summary.find("nameField") == std::string::npos && trace_.write_replay(path);
        });
    }

    void verify_trace(const wxString& replay_path) {
        const auto check = [](bool condition, const char* message) {
            if (!condition) std::cerr << message << '\n';
            return condition;
        };
        const auto exercise = [&] {
            if (!check(trace_.events().empty(), "Trace capture was active at startup.")) return false;

            constexpr std::string_view source =
                "$heading = \"trace-source-canary-é\"\n"
                "root = InlineHeader($heading, \"Trace test\")\n";
            editor_->ChangeValue(display(source));
            // One byte per chunk exercises replay at a split UTF-8 boundary.
            chunk_bytes_->SetValue(1);
            trace_arm_->SetValue(true);
            run_local(true);
            playback_.Stop();
            while (can_advance()) advance();
            const auto original_session = session_;
            const auto final_structure = structure_of(*renderer_);
            const auto* snapshot = renderer_->inspection();
            const bool rendered_canary = snapshot && std::any_of(snapshot->components.begin(),
                snapshot->components.end(), [](const auto& component) {
                    return component.display_text.find("trace-source-canary-é") != std::string::npos;
                });
            if (!check(playback_state_ == Playback::complete && !trace_arm_->GetValue()
                       && trace_.events().size() == source.size() + 2
                       && rendered_canary && final_structure.diagnostics == 0,
                       "The complete source stream did not produce a native capture.")) return false;
            const auto summary = trace_.summary_jsonl();
            if (!check(summary.find("trace-source-canary") == std::string::npos
                       && summary.find(R"("version":1)") != std::string::npos
                       && summary.find(R"("replayable":false)") != std::string::npos
                       && summary.find(R"("kind":"stream.end")") != std::string::npos,
                       "The export leaked source or omitted required metadata.")) return false;
            if (!replay_path.empty() &&
                !check(trace_.write_replay(replay_path) &&
                       trace_.write_failing_prefix(replay_path + ".begin-prefix", 1),
                       "Could not export the complete trace or its one-event prefix.")) return false;

            for (int run = 0; run < 2; ++run) {
                replay_trace();
                if (!check(session_ != original_session && trace_position_ == 1
                           && !renderer_->IsEnabled() && received_->source().empty(),
                           "Replay did not start at a fresh, read-only renderer boundary.")) return false;
                while (trace_next_->IsEnabled()) next_trace_event();
                if (!check(trace_position_ == trace_.events().size() && trace_differences_ == 0
                           && received_->source() == source && structure_of(*renderer_) == final_structure,
                           "Replay source or native structure diverged.")) return false;
            }

            // Compare seek results with snapshots from an independent forward pass.
            struct BoundarySnapshot {
                std::string source;
                std::string state;
                openui::workbench::Structure structure;
                bool operator==(const BoundarySnapshot&) const = default;
            };
            const auto snapshot_at_boundary = [this] {
                return BoundarySnapshot{std::string(received_->source()), renderer_->inspection()->state_json,
                                        structure_of(*renderer_)};
            };
            const auto select_row = [this](std::size_t boundary) {
                const auto row = static_cast<int>(boundary - 1);
                trace_rows_->SetSelection(row);
                wxCommandEvent event(wxEVT_LISTBOX, trace_rows_->GetId());
                event.SetInt(row);
                trace_rows_->ProcessWindowEvent(event);
            };
            const auto wait_until = [](auto ready, std::chrono::milliseconds timeout) {
                if (ready()) return;
                wxEventLoop loop;
                wxTimer poll;
                const auto deadline = std::chrono::steady_clock::now() + timeout;
                poll.Bind(wxEVT_TIMER, [&](wxTimerEvent&) {
                    if (ready() || std::chrono::steady_clock::now() >= deadline) loop.Exit();
                });
                if (poll.Start(5)) loop.Run();
            };
            const auto finish_seek = [&] {
                wait_until([this] { return !trace_timer_.IsRunning(); }, std::chrono::seconds(2));
            };
            const auto end = trace_.events().size();
            const std::array boundaries{std::size_t{1}, std::size_t{5}, end / 2, end - 2, end - 1, end};
            std::vector<BoundarySnapshot> expected;
            replay_trace();
            for (const auto boundary : boundaries) {
                while (trace_position_ < boundary && trace_next_->IsEnabled()) next_trace_event();
                if (!check(trace_position_ == boundary, "The forward pass skipped a trace boundary.")) return false;
                expected.push_back(snapshot_at_boundary());
            }
            if (!check(expected.front().state != expected.back().state
                       && expected.back().state.find("trace-source-canary") != std::string::npos,
                       "The seek fixture did not exercise a runtime state change.")) return false;

            const auto before_back = session_;
            wxCommandEvent previous(wxEVT_BUTTON, trace_previous_->GetId());
            trace_previous_->ProcessWindowEvent(previous);
            finish_seek();
            if (!check(session_ != before_back && trace_position_ == end - 1
                       && snapshot_at_boundary() == expected[boundaries.size() - 2],
                       "Previous event did not rebuild the right prefix.")) return false;

            constexpr std::array<std::size_t, 6> seek_order{0, 5, 2, 4, 1, 3};
            for (const auto index : seek_order) {
                const auto before_seek = session_;
                const bool backwards = boundaries[index] < trace_position_;
                select_row(boundaries[index]);
                finish_seek();
                if (!check(trace_position_ == boundaries[index] && trace_differences_ == 0
                           && snapshot_at_boundary() == expected[index]
                           && (session_ != before_seek) == backwards,
                           "Seeking to a timeline row did not reproduce its source, state, and structure.")) return false;
            }

            select_row(1);
            select_row(end);
            if (!check(trace_timer_.IsRunning() && trace_position_ < end && !trace_next_->IsEnabled(),
                       "A long seek did not yield to the event loop.")) return false;
            select_row(1);
            if (!check(!trace_timer_.IsRunning() && trace_position_ == 1 && snapshot_at_boundary() == expected[0],
                       "Retargeting a pending seek replayed the old target.")) return false;
            select_row(end);
            restart_replay(false);
            advance_trace_seek();
            if (!check(!trace_timer_.IsRunning() && current_mode_ == Mode::replay && renderer_->IsEnabled()
                       && received_->source() == chunks.front(),
                       "Leaving trace during a seek changed the new preview.")) return false;

            // A live timer capture gives the timed controls a real recorded gap.
            trace_arm_->SetValue(true);
            chunk_bytes_->SetValue(static_cast<int>(source.size() - 1));
            run_local(true);
            wait_until([this] { return !capturing_; }, std::chrono::seconds(2));
            if (!check(trace_.events().size() == 4 && trace_.events()[2].elapsed_ms > trace_.events()[1].elapsed_ms,
                       "The timed fixture did not capture an interval between source chunks.")) return false;

            const auto select_speed = [this](int speed) {
                trace_speed_->SetSelection(speed);
                wxCommandEvent event(wxEVT_CHOICE, trace_speed_->GetId());
                event.SetInt(speed);
                trace_speed_->ProcessWindowEvent(event);
            };
            const auto press_play = [this] {
                wxCommandEvent event(wxEVT_BUTTON, trace_play_->GetId());
                trace_play_->ProcessWindowEvent(event);
            };
            replay_trace();
            next_trace_event();
            select_speed(0);
            press_play();
            if (!check(trace_clock_.running() && trace_timer_.IsRunning() && trace_position_ == 2,
                       "Play advanced during a recorded gap.")) return false;
            press_play();
            wait_until([] { return false; }, std::chrono::milliseconds(100));
            if (!check(!trace_clock_.running() && !trace_timer_.IsRunning() && trace_position_ == 2,
                       "Pause did not hold the current event.")) return false;
            press_play();
            select_speed(static_cast<int>(trace_speeds.size() - 1));
            finish_seek();
            if (!check(!trace_clock_.running() && trace_position_ == trace_.events().size()
                       && received_->source() == source && trace_differences_ == 0,
                       "Timed replay diverged after resume and a speed change.")) return false;

            TracePlaybackClock clock;
            const auto now = TracePlaybackClock::Clock::time_point{};
            const auto event_ms = std::numeric_limits<std::uint64_t>::max();
            clock.reset(event_ms - 1000);
            clock.play(now);
            clock.pause(now + std::chrono::milliseconds(200));
            clock.set_speed(0.25L, now + std::chrono::seconds(5));
            const bool paused_interval = clock.remaining(event_ms, now + std::chrono::seconds(5)) == 3200;
            clock.play(now + std::chrono::seconds(5));
            const auto change = now + std::chrono::milliseconds(5400);
            clock.set_speed(4, change);
            if (!check(paused_interval && clock.remaining(event_ms, change) == 175
                       && clock.remaining(event_ms, change + std::chrono::milliseconds(175)) == 0,
                       "The playback clock lost elapsed trace time across pause or speed changes.")) return false;

            replay_trace();
            press_play();
            restart_replay(false);
            if (!check(!trace_clock_.running() && !trace_timer_.IsRunning() && current_mode_ == Mode::replay
                       && !renderer_->set_replay_time(session_, event_ms),
                       "Switching preview modes left timed replay active.")) return false;
            replay_trace();
            const auto replay_session = session_;
            if (!check(renderer_->set_replay_time(replay_session, 1000)
                       && !renderer_->set_replay_time(replay_session, 999)
                       && !renderer_->set_replay_time(original_session, 1000),
                       "The renderer accepted a backwards or stale replay clock update.")) return false;

            select_speed(normal_trace_speed);
            trace_arm_->SetValue(true);
            chunk_bytes_->SetValue(1);
            run_local(true);
            stop_local();
            if (!check(renderer_->IsEnabled() && !capturing_ && trace_.events().size() == 3
                       && trace_.events().back().kind == TraceKind::cancel,
                       "The interrupted stream did not capture cancellation.")) return false;
            if (!replay_path.empty() &&
                !check(trace_.write_replay(replay_path + ".cancel"), "Could not export the cancelled trace.")) return false;
            replay_trace();
            while (trace_next_->IsEnabled()) next_trace_event();
            if (!check(trace_differences_ == 0 && received_->source() == source.substr(0, 1)
                       && !renderer_->IsEnabled(), "The cancelled stream did not replay.")) return false;

            trace_arm_->SetValue(true);
            editor_->ChangeValue("root = UnknownTraceWidget()\n");
            run_local(false);
            const auto malformed_structure = structure_of(*renderer_);
            if (!check(malformed_structure.diagnostics > 0 && trace_.events().size() == 2
                       && trace_.events().back().kind == TraceKind::batch,
                       "The malformed batch did not capture a diagnostic.")) return false;
            if (!replay_path.empty() &&
                !check(trace_.write_replay(replay_path + ".malformed"), "Could not export the malformed trace.")) return false;
            replay_trace();
            next_trace_event();
            if (!check(trace_differences_ == 0 && structure_of(*renderer_) == malformed_structure,
                       "Replay did not reproduce the malformed batch diagnostic.")) return false;

            trace_arm_->SetValue(true);
            trace_input_opt_in_->SetValue(true);
            editor_->ChangeValue("root = Input(\"secret\", \"Password\", \"password\")\n");
            run_local(false);
            replay_trace();
            next_trace_event();
            const auto* password_snapshot = renderer_->inspection();
            if (!check(password_snapshot && !password_snapshot->components.empty(),
                       "The password fixture did not render a fallback.")) return false;
            const auto& key = password_snapshot->components.front().key;
            if (!check(!renderer_->text_input(key) &&
                       renderer_->replay_text_edit(session_, key, "password-canary") == UpdateResult::closed &&
                       trace_.summary_jsonl().find("password-canary") == std::string::npos,
                       "A password field was available to the text trace.")) return false;

            // Tab reconciliation keys include resolved values, which can come from text input.
            constexpr std::string_view private_value = "typed-profile-canary";
            trace_arm_->SetValue(true);
            begin_preview(Mode::local);
            if (!check(update_stream(TraceKind::append, R"($selected = "initial"
root = Stack([field, tabs])
field = Input("name", "Name", "text", {}, $selected)
tabs = Tabs([tab])
)") == UpdateResult::applied, "Could not start the profile privacy fixture.")) return false;
            const auto& components = renderer_->inspection()->components;
            const auto field = std::ranges::find(components, "field", &ComponentInspection::statement);
            auto* field_input = field == components.end() ? nullptr : renderer_->text_input(field->key);
            if (!check(field_input != nullptr, "The profile privacy fixture has no editable field.")) return false;
            field_input->SetValue(display(private_value));
            if (!check(update_stream(TraceKind::append, R"(tab = TabItem($selected, "Example", [TextContent("More")])
)") == UpdateResult::applied, "Could not render the tab from the edited value.")) return false;
            const auto& profiled = trace_.events().back();
            if (!check(!trace_.includes_text_input() &&
                       std::ranges::any_of(renderer_->inspection()->components, [&](const auto& component) {
                           return component.key.find(private_value) != std::string::npos;
                       }) && profiled.metrics && profiled.metrics->changes.find("TabItem tab") != std::string::npos &&
                       profiled.metrics->changes.find(private_value) == std::string::npos,
                       "A profile retained a typed value from an internal reconciliation key.")) return false;
            if (!check(update_stream(TraceKind::finish) == UpdateResult::applied,
                       "Could not finish the profile privacy fixture.")) return false;

            if (!replay_path.empty()) {
                // Keep the recorded observations intact and replace the attempted source bytes.
                constexpr std::string_view original = "root = InlineHeader(\"Difference\", \"Fixture\")\n";
                std::string changed = "root = UnknownTraceWidget()";
                changed.resize(original.size() - 1, ' ');
                changed += '\n';
                trace_arm_->SetValue(true);
                editor_->ChangeValue(display(original));
                chunk_bytes_->SetValue(256);
                run_local(true);

                const auto path = replay_path + ".diff";
                if (!check(trace_.events().size() == 3 && trace_.write_replay(path),
                           "Could not export the reference trace for the divergence test.")) return false;
                // V4 header, then two source-only event headers. The begin payload is empty.
                constexpr wxFileOffset chunk_offset = 32 + 2 * (9 + 3 + 4) * 8;
                wxFile altered(path, wxFile::read_write);
                if (!check(altered.Seek(chunk_offset) == chunk_offset &&
                           altered.Write(changed.data(), changed.size()) == changed.size() && altered.Close(),
                           "Could not replace the source chunk in the divergence fixture.")) return false;

                const auto invalid_path = replay_path + ".bad-details";
                if (!check(trace_.write_replay(invalid_path), "Could not export the structural detail fixture.")) return false;
                wxFile invalid(invalid_path, wxFile::read_write);
                const auto detail_offset = chunk_offset + static_cast<wxFileOffset>(original.size());
                if (!check(invalid.Seek(detail_offset) == detail_offset && invalid.Write("Z", 1) == 1 &&
                           invalid.Close(), "Could not corrupt the recorded component detail.")) return false;

                const auto profile_path = replay_path + ".bad-profile";
                const auto& event = trace_.events()[1];
                if (!check(event.details && event.metrics && event.metrics->changes.starts_with("Created") &&
                           trace_.write_replay(profile_path), "Could not export the profile validation fixture.")) {
                    return false;
                }
                wxFile invalid_profile(profile_path, wxFile::read_write);
                const auto profile_offset = detail_offset + static_cast<wxFileOffset>(event.details->size());
                if (!check(invalid_profile.Seek(profile_offset) == profile_offset &&
                           invalid_profile.Write("Z", 1) == 1 && invalid_profile.Close(),
                           "Could not corrupt the recorded lifecycle operation.")) return false;
            }

            // Verify that after a gap the trace keeps its contiguous recorded prefix.
            SourceTrace bounded;
            bounded.start(*renderer_);
            bounded.record(TraceKind::append, std::string(source_byte_limit + 1, 'x'), UpdateResult::byte_limit,
                           *renderer_);
            bounded.record(TraceKind::cancel, {}, UpdateResult::applied, *renderer_);
            return check(bounded.events().size() == 1 && bounded.dropped() == 2
                         && bounded.summary_jsonl().find(R"("dropped":2)") != std::string::npos,
                         "The trace did not report the capture limit.");
        };
        finish_workbench_verification(*this, exercise() ? 0 : 1);
    }
#endif

private:
    void begin_preview(Mode mode) {
        playback_.Stop();
        trace_timer_.Stop();
        trace_clock_.reset(0);
        trace_target_ = 0;
#ifdef OPENUIWX_WORKBENCH_RESPONSES
        if (mode != Mode::live) cancel_generation();
#endif
        if (capturing_) update_stream(TraceKind::cancel);
        current_mode_ = mode;
        if (mode != Mode::trace) clear_prefix_command();
        renderer_->Enable(mode != Mode::trace || trace_.includes_text_input());
        switch (mode) {
        case Mode::replay: mode_->SetLabel("Offline replay"); break;
        case Mode::local: mode_->SetLabel("Local source"); break;
        case Mode::live: mode_->SetLabel("Live generation"); break;
        case Mode::trace: mode_->SetLabel("Trace replay"); break;
        }
        local_source_.clear();
        next_chunk_ = 0;
        received_.emplace(source_byte_limit);
        session_ = mode == Mode::trace ? renderer_->begin_replay_stream() : renderer_->begin_stream();
        if (mode != Mode::trace && trace_arm_->GetValue()) {
            trace_arm_->SetValue(false);
            trace_.start(*renderer_, trace_input_opt_in_->GetValue());
            trace_input_opt_in_->SetValue(false);
            recorded_text_focus_.clear();
            recorded_caret_ = 0;
            trace_rows_->Clear();
            trace_position_ = 0;
            trace_differences_ = 0;
            first_trace_difference_.reset();
            last_trace_difference_.reset();
            capturing_ = session_ != 0;
        }
        renderer_->set_stream_profiling(capturing_ || mode == Mode::trace);
        refresh_trace();
        playback_state_ = session_ ? Playback::ready : Playback::failed;
        show_source();
        refresh_inspectors();
    }

    void make_local_editor(wxNotebook& tabs) {
        auto* page = new wxPanel(&tabs);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        editor_ = new wxTextCtrl(page, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                                 wxTE_MULTILINE | wxTE_DONTWRAP, wxDefaultValidator, "local-source-editor");
        auto font = editor_->GetFont();
        font.SetFamily(wxFONTFAMILY_TELETYPE);
        editor_->SetFont(font);
        wxString example;
        for (const auto part : chunks) example += display(part);
        editor_->ChangeValue(example);
        editor_->SetInsertionPoint(0);
        layout->Add(editor_, 1, wxEXPAND | wxALL, FromDIP(6));

        auto* controls = new wxBoxSizer(wxHORIZONTAL);
        auto* run = new wxButton(page, wxID_ANY, "Run", wxDefaultPosition, wxDefaultSize,
                                 0, wxDefaultValidator, "local-run");
        auto* stream = new wxButton(page, wxID_ANY, "Stream", wxDefaultPosition, wxDefaultSize,
                                    0, wxDefaultValidator, "local-stream");
        chunk_bytes_ = new wxSpinCtrl(page, wxID_ANY, {}, wxDefaultPosition, FromDIP(wxSize(80, -1)),
                                      wxSP_ARROW_KEYS, 1, max_chunk_bytes, 128, "local-chunk-bytes");
        controls->Add(run, 0, wxRIGHT, FromDIP(6));
        controls->Add(stream);
        layout->Add(controls, 0, wxLEFT | wxBOTTOM, FromDIP(6));
        auto* size = new wxBoxSizer(wxHORIZONTAL);
        size->Add(new wxStaticText(page, wxID_ANY, "Bytes per chunk"), 0,
                  wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        size->Add(chunk_bytes_, 0, wxALIGN_CENTER_VERTICAL);
        layout->Add(size, 0, wxLEFT | wxBOTTOM, FromDIP(6));
        page->SetSizer(layout);
        tabs.AddPage(page, "Local Source");
        run->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { run_local(false); });
        stream->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { run_local(true); });
    }

    void run_local(bool stream) {
        auto draft = editor_->GetValue().utf8_string();
        if (draft.size() > source_byte_limit) {
            SetStatusText("Local source exceeds the 1 MiB limit.");
            return;
        }
        if (draft.find('\0') != std::string::npos) {
            SetStatusText("Local source contains a NUL character.");
            return;
        }

        begin_preview(Mode::local);
        if (session_) {
            if (stream) {
                local_chunk_bytes_ = static_cast<std::size_t>(std::clamp(chunk_bytes_->GetValue(), 1, max_chunk_bytes));
                local_source_ = std::move(draft);
                advance();
                if (playback_state_ == Playback::ready) playback_.Start(local_chunk_interval);
            } else {
                if (update_stream(TraceKind::batch, draft) == UpdateResult::applied) {
                    received_->append(draft);
                    show_source();
                    playback_state_ = Playback::complete;
                } else {
                    playback_state_ = Playback::failed;
                }
                refresh_inspectors();
            }
        }
        update_playback_status();
    }

    void stop_local() {
        if (current_mode_ != Mode::local || playback_state_ != Playback::ready || !session_) return;
        playback_.Stop();
        playback_state_ = update_stream(TraceKind::cancel) == UpdateResult::applied ? Playback::cancelled : Playback::failed;
        update_playback_status();
        refresh_inspectors();
    }

#ifdef OPENUIWX_WORKBENCH_RESPONSES
    void add_generation_controls(wxPanel& surface, wxBoxSizer& layout) {
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        prompt_ = new wxTextCtrl(&surface, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                                 wxTE_PROCESS_ENTER, wxDefaultValidator, "live-prompt");
        prompt_->SetHint("Describe the interface to generate");
        prompt_->SetMaxLength(4096);
        generate_ = new wxButton(&surface, wxID_ANY, "Generate live", wxDefaultPosition, wxDefaultSize,
                                 0, wxDefaultValidator, "live-generate");
        cancel_ = new wxButton(&surface, wxID_ANY, "Cancel generation", wxDefaultPosition, wxDefaultSize,
                               0, wxDefaultValidator, "live-cancel");
        provider_choice_ = new wxChoice(&surface, wxID_ANY);
        provider_choice_->SetName("live-provider");
        for (const auto& provider : provider_settings) provider_choice_->Append(display(provider.name));
        // Open on the first configured provider, so a set key or local model is ready to use.
        int selection = 0;
        for (std::size_t index = 0; !test_port_ && index < provider_settings.size(); ++index) {
            if (provider_problem(provider_settings[index]).empty()) {
                selection = static_cast<int>(index);
                break;
            }
        }
        provider_choice_->SetSelection(selection);
        row->Add(provider_choice_, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP(6));
        row->Add(prompt_, 1, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP(6));
        row->Add(generate_, 0, wxRIGHT, FromDIP(6));
        row->Add(cancel_);
        layout.Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
        provider_hint_ = new wxStaticText(&surface, wxID_ANY, {});
        layout.Add(provider_hint_, 0, wxLEFT | wxBOTTOM, FromDIP(10));
        provider_choice_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { update_generation_controls(); });
        prompt_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { start_generation(); });
        generate_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { start_generation(); });
        cancel_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { cancel_generation(); });
        update_generation_controls();
    }

    void update_generation_controls() {
        const auto& settings = selected_provider();
        const auto problem = test_port_ ? wxString{} : provider_problem(settings);
        const bool available = problem.empty();
        auto hint = "Model: " + display(provider_model(settings));
        if (settings.service == ResponsesService::local) hint += display(" · ") + display(provider_base_url(settings));
        provider_hint_->SetLabel(available ? hint : problem);
        provider_choice_->Enable(!provider_.busy());
        generate_->Enable(available && !provider_.busy());
        cancel_->Enable(live_session_ != 0);
    }

    const ProviderSettings& selected_provider() const {
        return provider_settings[provider_choice_->GetSelection()];
    }

    void set_live_status(const wxString& message) {
        SetStatusText(display("Live generation · ") + message);
        update_generation_controls();
    }

    void start_generation() {
        if (provider_.busy()) return;
        const auto& settings = selected_provider();
        if (!test_port_ && !provider_problem(settings).empty()) return;
        const bool openrouter = settings.service == ResponsesService::openrouter;
        auto key = test_port_ ? std::string(openrouter ? "workbench-test-openrouter-key" : "workbench-test-key")
                              : provider_key(settings);
        auto model = test_port_ ? std::string(openrouter ? "workbench-test-openrouter-model" : "workbench-test-model")
                                : provider_model(settings);
        auto typed = prompt_->GetValue();
        typed.Trim(true).Trim(false);
        const auto prompt = typed.utf8_string();
        if (prompt.empty() || prompt.size() > 16 * 1024) {
            SetStatusText("Enter a prompt of up to 16 KiB.");
            return;
        }
        if (!provider_.start(settings.service, std::move(key), std::move(model), prompt, test_port_,
                             provider_endpoint(settings))) {
            SetStatusText("Could not start the " + display(settings.name) + " connection.");
            return;
        }

        begin_preview(Mode::live);
        active_provider_ = settings.name;
        live_session_ = session_;
        update_playback_controls();
        if (live_session_) {
            set_live_status("Waiting for " + display(active_provider_));
        } else {
            provider_.cancel();
            set_live_status("Could not start the renderer");
        }
    }

    void cancel_generation() {
        if (!live_session_) return;
        provider_.cancel();
        update_stream(TraceKind::cancel);
        live_session_ = 0;
        set_live_status("Cancelled");
    }

    void poll_generation() {
        if (!provider_.busy()) return;
        auto batch = provider_.poll();
        if (!live_session_ || live_session_ != session_) {
            if (batch.result) update_generation_controls();
            return;
        }

        if (!batch.text.empty()) {
            const bool first_chunk = received_->source().empty();
            if (!append_source(batch.text)) {
                provider_.cancel();
                live_session_ = 0;
                set_live_status("Renderer rejected the response");
                return;
            }
            if (first_chunk) set_live_status("Streaming from " + display(active_provider_));
        }

        if (!batch.result) return;
        live_session_ = 0;
        if (batch.result->status == ProviderStatus::complete) {
            const auto result = update_stream(TraceKind::finish);
            const auto* inspection = renderer_->inspection();
            if (result != UpdateResult::applied) set_live_status("Renderer could not finish the response");
            else if (!inspection || inspection->components.empty()) set_live_status("Response complete. No UI rendered.");
            else if (!renderer_->diagnostics().empty()) set_live_status("Response complete. See source diagnostics.");
            else set_live_status("Complete");
        } else {
            update_stream(TraceKind::cancel);
            set_live_status(result_message(*batch.result));
        }
    }
#endif

    void make_inspectors(wxNotebook& tabs) {
        auto* source_page = new wxPanel(&tabs);
        auto* source_layout = new wxBoxSizer(wxVERTICAL);
        source_ = readonly_text(source_page, "received-source", wxTE_DONTWRAP);
        auto font = source_->GetFont();
        font.SetFamily(wxFONTFAMILY_TELETYPE);
        source_->SetFont(font);
        source_layout->Add(source_, 1, wxEXPAND | wxALL, FromDIP(6));
        source_layout->Add(new wxStaticText(source_page, wxID_ANY, "Diagnostics"), 0, wxLEFT, FromDIP(6));
        diagnostics_ = readonly_text(source_page, "source-diagnostics");
        diagnostics_->SetMinSize(wxSize(-1, FromDIP(75)));
        source_layout->Add(diagnostics_, 0, wxEXPAND | wxALL, FromDIP(6));
        source_page->SetSizer(source_layout);
        tabs.AddPage(source_page, "Source");

        auto* tree_page = new wxPanel(&tabs);
        auto* tree_layout = new wxBoxSizer(wxVERTICAL);
        tree_ = new wxTreeCtrl(tree_page, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                               wxTR_DEFAULT_STYLE | wxTR_HIDE_ROOT | wxTR_SINGLE);
        tree_->SetName("component-tree");
        tree_layout->Add(tree_, 1, wxEXPAND | wxALL, FromDIP(6));
        details_ = readonly_text(tree_page, "component-details");
        details_->SetMinSize(wxSize(-1, FromDIP(112)));
        tree_layout->Add(details_, 0, wxEXPAND | wxALL, FromDIP(6));
        tree_page->SetSizer(tree_layout);
        tree_->Bind(wxEVT_TREE_SEL_CHANGED, [this](wxTreeEvent&) { show_component(); });
        tabs.AddPage(tree_page, "Components");

        auto* state_page = new wxPanel(&tabs);
        auto* state_layout = new wxBoxSizer(wxVERTICAL);
        state_layout->Add(new wxStaticText(state_page, wxID_ANY, "Runtime store and form edits"), 0, wxALL, FromDIP(6));
        state_ = readonly_text(state_page, "runtime-state", wxTE_DONTWRAP);
        state_->SetFont(font);
        state_layout->Add(state_, 1, wxEXPAND | wxALL, FromDIP(6));
        state_page->SetSizer(state_layout);
        tabs.AddPage(state_page, "State");
    }

    void make_trace_page(wxNotebook& tabs) {
        auto* page = new wxPanel(&tabs);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        trace_arm_ = new wxCheckBox(page, wxID_ANY, "Capture the next session");
        trace_arm_->SetName("trace-arm");
        layout->Add(trace_arm_, 0, wxALL, FromDIP(6));
        trace_input_opt_in_ = new wxCheckBox(page, wxID_ANY, "Include text edits, focus, and caret");
        layout->Add(trace_input_opt_in_, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
        layout->Add(new wxStaticText(page, wxID_ANY,
                    "Use non-sensitive source. Capture stays in memory.\nSummary export omits source and state."),
                    0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
        trace_rows_ = new wxListBox(page, wxID_ANY);
        trace_rows_->SetName("trace-events");
        layout->Add(trace_rows_, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(6));
        trace_status_ = new wxStaticText(page, wxID_ANY, {});
        trace_status_->SetName("trace-status");
        layout->Add(trace_status_, 0, wxALL, FromDIP(6));

        auto* controls = new wxWrapSizer(wxHORIZONTAL);
        trace_replay_ = new wxButton(page, wxID_ANY, "Replay");
        trace_replay_->SetName("trace-replay");
        trace_play_ = new wxButton(page, wxID_ANY, "Play events");
        trace_play_->SetName("trace-play");
        trace_speed_ = new wxChoice(page, wxID_ANY);
        trace_speed_->SetName("Trace playback speed");
        for (const auto& speed : trace_speeds) trace_speed_->Append(display(speed.label));
        trace_speed_->SetSelection(normal_trace_speed);
        trace_previous_ = new wxButton(page, wxID_ANY, "Previous event");
        trace_previous_->SetName("trace-previous");
        trace_next_ = new wxButton(page, wxID_ANY, "Next event");
        trace_next_->SetName("trace-next");
        for (auto* button : {trace_replay_, trace_play_, trace_previous_, trace_next_}) {
            controls->Add(button, 0, wxRIGHT | wxBOTTOM, FromDIP(6));
        }
        controls->Add(trace_speed_, 0, wxRIGHT | wxBOTTOM, FromDIP(6));
        trace_first_difference_ = new wxButton(page, wxID_ANY, "First difference");
        controls->Add(trace_first_difference_, 0, wxRIGHT | wxBOTTOM, FromDIP(6));
        layout->Add(controls, 0, wxEXPAND | wxLEFT, FromDIP(6));
        auto* files = new wxWrapSizer(wxHORIZONTAL);
        trace_export_ = new wxButton(page, wxID_ANY, "Export summary");
        trace_export_replay_ = new wxButton(page, wxID_ANY, "Export replay file");
        trace_open_ = new wxButton(page, wxID_ANY, "Open replay file");
        for (auto* button : {trace_export_, trace_open_, trace_export_replay_}) {
            files->Add(button, 0, wxRIGHT | wxBOTTOM, FromDIP(6));
        }
        layout->Add(files, 0, wxEXPAND | wxLEFT, FromDIP(6));
        page->SetSizer(layout);
        tabs.AddPage(page, "Trace");
        trace_replay_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { replay_trace(); });
        trace_play_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggle_trace_playback(); });
        trace_speed_->Bind(wxEVT_CHOICE, [this](wxCommandEvent& event) {
            const auto speed = event.GetSelection();
            if (speed == wxNOT_FOUND) return;
            trace_clock_.set_speed(trace_speeds[static_cast<std::size_t>(speed)].factor,
                                   TracePlaybackClock::Clock::now());
            if (trace_clock_.running()) advance_trace_seek();
        });
        trace_previous_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (trace_position_ > 1) seek_trace(trace_position_ - 1);
        });
        trace_next_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { next_trace_event(); });
        trace_rows_->Bind(wxEVT_LISTBOX, [this](wxCommandEvent& event) {
            if (event.GetSelection() != wxNOT_FOUND) {
                if (current_mode_ == Mode::trace) seek_trace(static_cast<std::size_t>(event.GetSelection()) + 1);
                else refresh_renderer_profile();
            }
        });
        trace_export_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { export_trace(); });
        trace_export_replay_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { export_replay_file(); });
        trace_open_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { open_replay_file(); });
        trace_first_difference_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (current_mode_ != Mode::trace || !first_trace_difference_) return;
            seek_trace(first_trace_difference_->event);
            tabs_->ChangeSelection(tabs_->FindPage(trace_differences_page_));
        });
    }

    void make_trace_differences_page(wxNotebook& tabs) {
        trace_differences_page_ = new wxPanel(&tabs);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        trace_export_prefix_ = new wxButton(trace_differences_page_, wxID_ANY, "Export failing prefix");
        layout->Add(trace_export_prefix_, 0, wxALL, FromDIP(6));
        trace_prefix_command_ = readonly_text(trace_differences_page_, "trace-prefix-command");
        trace_prefix_command_->SetMinSize(wxSize(-1, FromDIP(48)));
        trace_prefix_command_->Hide();
        layout->Add(trace_prefix_command_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
        trace_export_prefix_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { export_failing_prefix(); });
        trace_difference_event_ = new wxStaticText(trace_differences_page_, wxID_ANY, {});
        layout->Add(trace_difference_event_, 0, wxEXPAND | wxALL, FromDIP(6));

        trace_difference_source_ = readonly_text(trace_differences_page_, "trace-difference-source");
        trace_difference_source_->SetMinSize(wxSize(-1, FromDIP(72)));
        layout->Add(trace_difference_source_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

        auto* columns = new wxBoxSizer(wxHORIZONTAL);
        const auto side = [&](const char* label, const char* name) {
            auto* column = new wxBoxSizer(wxVERTICAL);
            column->Add(new wxStaticText(trace_differences_page_, wxID_ANY, label), 0, wxBOTTOM, FromDIP(4));
            auto* text = readonly_text(trace_differences_page_, name, wxTE_DONTWRAP);
            auto font = text->GetFont();
            font.SetFamily(wxFONTFAMILY_TELETYPE);
            text->SetFont(font);
            column->Add(text, 1, wxEXPAND);
            columns->Add(column, 1, wxEXPAND | wxRIGHT, FromDIP(6));
            return text;
        };
        trace_expected_ = side("Expected", "trace-expected");
        trace_replayed_ = side("Replayed", "trace-replayed");
        layout->Add(columns, 1, wxEXPAND | wxLEFT | wxBOTTOM, FromDIP(6));
        trace_differences_page_->SetSizer(layout);
        tabs.AddPage(trace_differences_page_, "Differences");
    }

    void make_renderer_profile_page(wxNotebook& tabs) {
        auto* page = new wxPanel(&tabs);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        profile_event_ = new wxStaticText(page, wxID_ANY, {});
        layout->Add(profile_event_, 0, wxEXPAND | wxALL, FromDIP(6));

        const auto add_section = [&](const char* label, const char* name) {
            layout->Add(new wxStaticText(page, wxID_ANY, label), 0, wxLEFT | wxBOTTOM, FromDIP(6));
            auto* text = readonly_text(page, name, wxTE_DONTWRAP);
            layout->Add(text, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
            return text;
        };
        captured_profile_ = add_section("Captured", "trace-captured-profile");
        replayed_profile_ = add_section("Replayed", "trace-replayed-profile");
        page->SetSizer(layout);
        tabs.AddPage(page, "Renderer");
    }

    void refresh_renderer_profile() {
        const auto& events = trace_.events();
        const auto selected = trace_rows_->GetSelection();
        const bool replaying = current_mode_ == Mode::trace;
        const auto position = replaying ? trace_position_ :
            selected == wxNOT_FOUND ? events.size() : static_cast<std::size_t>(selected) + 1;
        if (position == 0 || position > events.size()) {
            profile_event_->SetLabel("Capture a session or open a replay file.");
            show_text(*captured_profile_, {});
            show_text(*replayed_profile_, {});
            return;
        }
        const auto& event = events[position - 1];
        profile_event_->SetLabel(wxString::Format("Event %zu", position) + display(" · ") + display(trace_name(event.kind)));
        show_text(*captured_profile_, format_stream_metrics(event.metrics, "No captured measurement for this event."));
        show_text(*replayed_profile_, format_stream_metrics(replaying ? replayed_metrics_ : std::nullopt,
            replaying ? "No replay measurement for this event." : "Replay this event to measure it again."));
    }

    void refresh_trace_difference() {
        const auto* mismatch = current_mode_ != Mode::trace ? nullptr
            : last_trace_difference_ && last_trace_difference_->event == trace_position_ ? &*last_trace_difference_
            : first_trace_difference_ ? &*first_trace_difference_ : nullptr;
        trace_export_prefix_->Enable(current_mode_ == Mode::trace && first_trace_difference_.has_value());
        if (!mismatch) {
            trace_difference_event_->SetLabel(current_mode_ == Mode::trace
                ? "No differences through the current event." : "Replay a trace to inspect differences.");
            show_text(*trace_difference_source_, {});
            show_text(*trace_expected_, {});
            show_text(*trace_replayed_, {});
            return;
        }

        const auto& events = trace_.events();
        const auto& expected = events[mismatch->event - 1];
        auto label = wxString::Format("Event %zu", mismatch->event) + "  " + display(trace_name(expected.kind));
        if (has_source_bytes(expected.kind)) {
            std::size_t offset = 0;
            for (std::size_t i = 0; i + 1 < mismatch->event; ++i) {
                if (has_source_bytes(events[i].kind)) offset += events[i].bytes.size();
            }
            label += wxString::Format("  Source bytes [%zu, %zu)", offset, offset + expected.bytes.size());
            show_text(*trace_difference_source_, trace_source_excerpt(expected.bytes));
        } else {
            show_text(*trace_difference_source_, "This event carries no source chunk.");
        }
        trace_difference_event_->SetLabel(label);
        const auto state = [&](std::uint64_t hash) -> std::optional<std::uint64_t> {
            return trace_.includes_text_input() ? std::optional(hash) : std::nullopt;
        };
        show_text(*trace_expected_, trace_comparison_side(expected.result, expected.structure, expected.details,
                                                          mismatch->details, state(expected.state_fingerprint), true));
        show_text(*trace_replayed_, trace_comparison_side(mismatch->result, mismatch->structure, mismatch->details,
                                                          expected.details, state(mismatch->state_fingerprint),
                                                          mismatch->clock_set));
    }

    void capture_text_position() {
        if (!capturing_ || !trace_.includes_text_input()) return;
        const auto key = renderer_->focused_text_input_key();
        const auto* input = key.empty() ? nullptr : renderer_->text_input(key);
        const auto caret = input ? static_cast<std::uint64_t>(input->GetInsertionPoint()) : 0;
        if (key == recorded_text_focus_ && caret == recorded_caret_) return;
        recorded_text_focus_ = key;
        recorded_caret_ = caret;
        trace_.record(TraceKind::text_position, {}, UpdateResult::applied, *renderer_, key, caret);
        refresh_trace();
    }

    UpdateResult update_stream(TraceKind kind, std::string_view bytes = {}) {
        capture_text_position();
        auto result = UpdateResult::runtime_failure;
        switch (kind) {
        case TraceKind::append: result = renderer_->append_chunk(session_, bytes); break;
        case TraceKind::batch: result = renderer_->replace_document(session_, bytes); break;
        case TraceKind::finish: result = renderer_->finish_stream(session_); break;
        case TraceKind::cancel: result = renderer_->cancel_stream(session_); break;
        case TraceKind::begin:
        case TraceKind::text_edit:
        case TraceKind::text_position: break;
        }
        if (capturing_) {
            trace_.record(kind, bytes, result, *renderer_);
            capturing_ = kind == TraceKind::append && result == UpdateResult::applied;
            if (!capturing_) renderer_->set_stream_profiling(false);
            refresh_trace();
        }
        return result;
    }

    void refresh_trace() {
        const auto& events = trace_.events();
        for (auto i = static_cast<std::size_t>(trace_rows_->GetCount()); i < events.size(); ++i) {
            const auto& event = events[i];
            trace_rows_->Append(wxString::Format("%zu  +%llu ms  ", i + 1,
                static_cast<unsigned long long>(event.elapsed_ms)) + display(trace_name(event.kind)) +
                "  " + display(trace_result(event.result)));
        }
        const bool replaying = current_mode_ == Mode::trace;
        trace_replay_->Enable(!capturing_ && !events.empty());
        trace_replay_->SetLabel(replaying ? "Restart trace" : "Replay");
        const bool playing = trace_clock_.running();
        const bool seeking = replaying && !playing && trace_target_ > trace_position_;
        trace_play_->SetLabel(playing ? "Pause events" : "Play events");
        trace_play_->Enable(replaying && session_ && !seeking && trace_position_ < events.size());
        trace_speed_->Enable(replaying && session_);
        trace_first_difference_->Enable(replaying && first_trace_difference_.has_value());
        trace_previous_->Enable(replaying && session_ && !seeking && trace_position_ > 1);
        trace_next_->Enable(replaying && session_ && !seeking && trace_position_ < events.size());
        trace_export_->Enable(!capturing_ && !events.empty());
        trace_export_replay_->Enable(!capturing_ && trace_.can_export_replay());
        trace_open_->Enable(!capturing_);
        wxString status;
        if (replaying) {
            status = wxString::Format("Event %zu of %zu. %zu differences.", trace_position_, events.size(),
                                      trace_differences_);
            if (seeking) status += wxString::Format("\nSeeking to event %zu", trace_target_);
            if (trace_focus_unavailable_) status += "\nThe recorded text control could not receive focus.";
            if (first_trace_difference_) {
                status += wxString::Format("\nFirst difference at event %zu.", first_trace_difference_->event);
            }
        } else if (capturing_) {
            status = "Recording source updates…";
        } else {
            status = events.empty() ? "No capture yet." : wxString::Format("%zu events captured.", events.size());
        }
        if (trace_.is_prefix() && !events.empty()) status += "\nSaved replay prefix.";
        if (trace_.dropped()) status += wxString::Format("\n%zu events omitted at capture limit.", trace_.dropped());
        if (trace_status_->GetLabel() != status) {
            trace_status_->SetLabel(status);
            if (trace_status_->IsShownOnScreen()) trace_status_->GetParent()->Layout();
        }
        refresh_trace_difference();
        refresh_renderer_profile();
    }

    void replay_trace() {
        if (capturing_ || trace_.events().empty()) return;
        reset_trace_renderer();
        seek_trace(1);
    }

    void reset_trace_renderer() {
        trace_position_ = 0;
        trace_differences_ = 0;
        first_trace_difference_.reset();
        last_trace_difference_.reset();
        replay_text_focus_.clear();
        trace_focus_unavailable_ = false;
        replayed_metrics_.reset();
        begin_preview(Mode::trace);
        update_playback_controls();
        SetStatusText(session_ ? "Trace replay · Offline, source updates only"
                               : "Trace replay could not start the renderer.");
    }

    void next_trace_event() {
        seek_trace(trace_position_ + 1);
    }

    void seek_trace(std::size_t boundary) {
        if (current_mode_ != Mode::trace || !session_ || boundary == 0 || boundary > trace_.events().size()) return;
        trace_clock_.pause(TracePlaybackClock::Clock::now());
        if (boundary < trace_position_) reset_trace_renderer();
        trace_target_ = boundary;
        advance_trace_seek();
    }

    void toggle_trace_playback() {
        if (!trace_play_->IsEnabled()) return;
        const auto now = TracePlaybackClock::Clock::now();
        if (trace_clock_.running()) {
            trace_clock_.pause(now);
            trace_timer_.Stop();
            trace_target_ = trace_position_;
            trace_rows_->SetSelection(static_cast<int>(trace_position_ - 1));
            refresh_trace();
        } else {
            trace_clock_.play(now);
            advance_trace_seek();
        }
    }

    void advance_trace_seek() {
        if (current_mode_ != Mode::trace || !session_ || trace_target_ == 0) return;
        const auto& events = trace_.events();
        if (trace_clock_.running()) {
            const auto now = TracePlaybackClock::Clock::now();
            trace_target_ = trace_position_;
            while (trace_target_ < events.size() && trace_clock_.remaining(events[trace_target_].elapsed_ms, now) <= 0) {
                ++trace_target_;
            }
        }

        // Yield to the event loop between batches so a long prefix can be interrupted.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
        constexpr std::size_t events_per_batch = 16;
        for (std::size_t i = 0; trace_position_ < trace_target_ && i < events_per_batch; ++i) {
            apply_trace_event();
            if (std::chrono::steady_clock::now() >= deadline) break;
        }
        int delay = trace_position_ < trace_target_ ? 1 : 0;
        if (trace_clock_.running() && trace_position_ < events.size() && !delay) {
            const auto remaining = trace_clock_.remaining(events[trace_position_].elapsed_ms,
                                                          TracePlaybackClock::Clock::now());
            delay = static_cast<int>(std::clamp(std::ceil(remaining), 1.0L, 60000.0L));
        }
        if (delay && !trace_timer_.StartOnce(delay)) {
            if (checking_trace_file_) {
                std::cerr << "Could not finish replaying the trace.\n";
                finish_workbench_verification(*this, 2);
                return;
            }
            trace_target_ = trace_position_;
            delay = 0;
            SetStatusText("Trace transport stopped. Select an event to retry.");
        }
        if (!delay) {
            trace_timer_.Stop();
            trace_clock_.reset(events[trace_position_ - 1].elapsed_ms);
        }
        if (trace_clock_.running() || trace_position_ == trace_target_) {
            trace_rows_->SetSelection(static_cast<int>(trace_position_ - 1));
        }
        show_source();
        refresh_inspectors();
        trace_focus_unavailable_ = false;
        if (trace_position_ == trace_target_ && !replay_text_focus_.empty() && IsShownOnScreen()) {
            auto* input = renderer_->text_input(replay_text_focus_);
            if (input && input->IsShownOnScreen() && input->IsEnabled()) input->SetFocus();
            trace_focus_unavailable_ = !input || wxWindow::FindFocus() != input;
        }
        refresh_trace();
        if (checking_trace_file_ && trace_position_ == trace_.events().size()) {
            if (verify_visible_form_) {
                const auto* input = renderer_->text_input(replay_text_focus_);
                const auto* send = wxWindow::FindWindowByName("openui:send", renderer_);
                if (!verified_banner_profile_) {
                    std::cerr << "The reopened trace did not show both captured and replayed banner measurements.\n";
                    finish_workbench_verification(*this, 1);
                    return;
                }
                if (!input || input != wxWindow::FindFocus() || input->GetValue() != "Axda" ||
                    input->GetInsertionPoint() != 2 || renderer_->inspection()->state_json.find("Axda") == std::string::npos ||
                    input->IsEditable() || !send || send->IsEnabled()) {
                    std::cerr << "The reopened form did not restore its value, runtime state, focus, and caret.\n";
                    finish_workbench_verification(*this, 1);
                    return;
                }
            }
            std::cout << "Replayed " << trace_position_ << " events. " << trace_differences_ << " differences.\n";
            if (first_trace_difference_) {
                const auto& difference = *first_trace_difference_;
                print_trace_difference(events[difference.event - 1], difference, trace_.includes_text_input());
            }
            finish_workbench_verification(*this, trace_differences_ ? 1 : 0);
        }
    }

    void apply_trace_event() {
        const auto& event = trace_.events()[trace_position_];
        const auto clock_set = renderer_->set_replay_time(session_, event.elapsed_ms);
        auto result = UpdateResult::applied;
        switch (event.kind) {
        case TraceKind::begin: break;
        case TraceKind::text_edit:
            result = renderer_->replay_text_edit(session_, event.input_key, event.bytes);
            break;
        case TraceKind::text_position:
            if (event.input_key.empty()) {
                if (!renderer_->focused_text_input_key().empty()) {
                    trace_replay_->SetFocus();
                }
                replay_text_focus_.clear();
            } else if (auto* input = renderer_->text_input(event.input_key);
                       input && event.caret <= static_cast<std::uint64_t>(input->GetLastPosition())) {
                input->SetInsertionPoint(static_cast<long>(event.caret));
                replay_text_focus_ = event.input_key;
                if (input->GetInsertionPoint() != static_cast<long>(event.caret)) result = UpdateResult::closed;
            } else {
                result = UpdateResult::closed;
            }
            break;
        default: result = update_stream(event.kind, event.bytes); break;
        }
        if (result == UpdateResult::applied &&
            (event.kind == TraceKind::append || event.kind == TraceKind::batch)) {
            received_->append(event.bytes);
        }
        replayed_metrics_ = stream_metrics_of(event.kind, result, *renderer_);
#ifdef OPENUIWX_WORKBENCH_VERIFY
        if (verify_visible_form_ && is_banner_event(event)) {
            verified_banner_profile_ = profiles_banner(event.metrics) && profiles_banner(replayed_metrics_);
        }
#endif
        ++trace_position_;
        const auto structure = structure_of(*renderer_);
        const auto state = trace_.includes_text_input() ? state_fingerprint(*renderer_) : 0;
        if (!clock_set || result != event.result || structure != event.structure || state != event.state_fingerprint) {
            ++trace_differences_;
            last_trace_difference_ = TraceDifference{trace_position_, result, structure, state, clock_set,
                                                       structure_details_of(*renderer_)};
            if (!first_trace_difference_) first_trace_difference_ = last_trace_difference_;
        }
    }

    void export_trace() {
        if (capturing_ || trace_.events().empty()) return;
        wxFileDialog dialog(this, "Export trace summary", {}, "openui-trace.jsonl", "JSON Lines (*.jsonl)|*.jsonl",
                            wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dialog.ShowModal() != wxID_OK) return;
        const auto& events = trace_.events();
        const auto& sample = events[std::min<std::size_t>(1, events.size() - 1)];
        const auto message = "Save a metadata summary to:\n" + dialog.GetPath() +
            "\n\nIncludes sequence, session and revision IDs, relative times, event kinds, results, and counts."
            "\nOmits source, prompts, and form state. The summary cannot be replayed." +
            "\n\nSample event: " + display(trace_name(sample.kind)) + " · " + display(trace_result(sample.result));
        wxMessageDialog confirmation(this, message, "Review trace export", wxOK | wxCANCEL);
        confirmation.SetOKLabel("Export summary");
        if (confirmation.ShowModal() != wxID_OK) return;

        wxTempFile file(dialog.GetPath());
        const auto summary = trace_.summary_jsonl();
        const bool saved = file.IsOpened() && file.Write(summary.data(), summary.size()) && file.Commit();
        SetStatusText(saved ? "Trace summary exported." : "Could not save the trace summary.");
    }

    void export_replay_file() {
        if (capturing_ || !trace_.can_export_replay()) return;
        wxFileDialog dialog(this, "Export replay file", {}, "openui-trace.ouwxtrace",
                            "OpenUI WX replay files (*.ouwxtrace)|*.ouwxtrace",
                            wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dialog.ShowModal() != wxID_OK) return;
        const auto& events = trace_.events();
        const auto& sample = events[std::min<std::size_t>(1, events.size() - 1)];
        const wxString inputs = trace_.includes_text_input()
            ? "\nAlso includes typed text, control IDs, focus and caret positions, and runtime state fingerprints."
            : wxString{};
        const auto message = "Save a replay file to:\n" + dialog.GetPath() +
            "\n\nIncludes raw source bytes, event results, revisions, component types and parent indexes, and diagnostic codes."
            "\nAvailable renderer measurements include runtime and native reconciliation durations and widget operations with session-local IDs." +
            inputs + "\nExport only non-sensitive sessions. Recorded source and opted-in text are stored verbatim." +
            "\n\nSample event: " + display(trace_name(sample.kind)) + " · " + display(trace_result(sample.result)) +
            display(" · ") + wxString::Format("%zu source bytes", sample.bytes.size());
        wxMessageDialog confirmation(this, message, "Export unredacted source?",
                                     wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
        confirmation.SetYesNoLabels("Export source", "Cancel");
        if (confirmation.ShowModal() != wxID_YES) return;
        SetStatusText(trace_.write_replay(dialog.GetPath()) ? "Replay file exported." : "Could not save the replay file.");
    }

    void export_failing_prefix() {
        if (current_mode_ != Mode::trace || !first_trace_difference_) return;
        const auto count = first_trace_difference_->event;
        wxFileDialog destination(this, "Export failing prefix", {}, "failing-prefix.ouwxtrace",
                                 "OpenUI WX replay files (*.ouwxtrace)|*.ouwxtrace",
                                 wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (destination.ShowModal() != wxID_OK) return;
        const auto path = destination.GetPath();
        if (review_failing_prefix(count, path) && !save_failing_prefix(path, count)) {
            SetStatusText("Could not save the failing prefix.");
        }
    }

    bool save_failing_prefix(const wxString& path, std::size_t count) {
        if (!trace_.write_failing_prefix(path, count)) return false;
#ifdef __WXMSW__
        trace_prefix_command_->SetName("PowerShell reproduction command");
        trace_prefix_command_->SetToolTip("Copy this command into PowerShell.");
#else
        trace_prefix_command_->SetName("Shell reproduction command");
#endif
        trace_prefix_command_->ChangeValue(trace_check_command(path));
        trace_prefix_command_->SetInsertionPoint(0);
        trace_prefix_command_->Show();
        trace_differences_page_->Layout();
        SetStatusText("Failing prefix exported. Copy the reproduction command from the Differences tab.");
        return true;
    }

    bool review_failing_prefix(std::size_t count, const wxString& path) {
        wxDialog review(this, wxID_ANY, "Review failing prefix", wxDefaultPosition, FromDIP(wxSize(700, 430)),
                        wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        auto* description = new wxStaticText(&review, wxID_ANY,
            wxString::Format("Export events 1 through %zu to ", count) + path +
            "\nSource and typed values are saved verbatim. Select an event and page through its payload to review it.");
        description->Wrap(FromDIP(650));
        layout->Add(description, 0, wxEXPAND | wxALL, FromDIP(8));

        auto* columns = new wxBoxSizer(wxHORIZONTAL);
        auto* rows = new wxListBox(&review, wxID_ANY);
        rows->SetName("Included trace events");
        auto* preview = readonly_text(&review, "Included event preview");
        auto* preview_column = new wxBoxSizer(wxVERTICAL);
        auto* pagination = new wxBoxSizer(wxHORIZONTAL);
        pagination->Add(new wxStaticText(&review, wxID_ANY, "Payload page"), 0,
                        wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        auto* page = new wxSpinCtrl(&review, wxID_ANY, {}, wxDefaultPosition, FromDIP(wxSize(90, -1)),
                                    wxSP_ARROW_KEYS | wxTE_PROCESS_ENTER, 1, 1, 1, "payload-page");
        auto* page_count = new wxStaticText(&review, wxID_ANY, "of 1");
        pagination->Add(page, 0, wxRIGHT, FromDIP(6));
        pagination->Add(page_count, 0, wxALIGN_CENTER_VERTICAL);
        preview_column->Add(pagination, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
        preview_column->Add(preview, 1, wxEXPAND);

        columns->Add(rows, 1, wxEXPAND | wxRIGHT, FromDIP(8));
        columns->Add(preview_column, 2, wxEXPAND);
        layout->Add(columns, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(8));

        const auto& events = trace_.events();
        for (std::size_t i = 0; i < count; ++i) {
            const auto& event = events[i];
            auto label = wxString::Format("%zu  ", i + 1) + display(trace_name(event.kind));
            if (has_source_bytes(event.kind) || event.kind == TraceKind::text_edit) {
                label += wxString::Format("  (%zu bytes)", event.bytes.size());
            }
            rows->Append(label);
        }
        const auto show_payload = [this, preview, rows, page] {
            const auto selection = rows->GetSelection();
            if (selection == wxNOT_FOUND) return;
            const auto& event = trace_.events()[static_cast<std::size_t>(selection)];
            wxString text = display(trace_name(event.kind)) + "\n";
            if (event.metrics) text += format_stream_metrics(event.metrics, {}) + "\n\n";
            if (!event.input_key.empty()) text += "Control  " + escaped_trace_bytes(event.input_key) + "\n";
            if (event.kind == TraceKind::text_position && !event.input_key.empty()) {
                text += wxString::Format("Caret  %llu", static_cast<unsigned long long>(event.caret));
            } else if (has_source_bytes(event.kind) || event.kind == TraceKind::text_edit) {
                const auto offset = std::min(event.bytes.size(),
                    static_cast<std::size_t>(page->GetValue() - 1) * trace_preview_bytes);
                const auto bytes = std::string_view(event.bytes).substr(offset, trace_preview_bytes);
                text += wxString::Format("Bytes [%zu, %zu) of %zu\n", offset, offset + bytes.size(), event.bytes.size());
                text += bytes.empty() ? wxString("(Empty)") : escaped_trace_bytes(bytes);
            }
            preview->ChangeValue(text);
            preview->SetInsertionPoint(0);
        };
        const auto select_event = [this, rows, page, page_count, pagination, show_payload] {
            const auto selection = rows->GetSelection();
            if (selection == wxNOT_FOUND) return;
            const auto size = trace_.events()[static_cast<std::size_t>(selection)].bytes.size();
            const auto pages = static_cast<int>(std::max<std::size_t>(1, (size + trace_preview_bytes - 1) / trace_preview_bytes));
            page->SetRange(1, pages);
            page->SetValue(1);
            page->Enable(pages > 1);
            page_count->SetLabel(wxString::Format("of %d", pages));
            pagination->Layout();
            show_payload();
        };
        rows->Bind(wxEVT_LISTBOX, [select_event](wxCommandEvent&) { select_event(); });
        page->Bind(wxEVT_SPINCTRL, [show_payload](wxSpinEvent&) { show_payload(); });
        page->Bind(wxEVT_TEXT_ENTER, [show_payload](wxCommandEvent&) { show_payload(); });
        rows->SetSelection(0);
        select_event();

        auto* buttons = review.CreateSeparatedButtonSizer(wxOK | wxCANCEL);
        auto* export_button = static_cast<wxButton*>(review.FindWindow(wxID_OK));
        auto* cancel = static_cast<wxButton*>(review.FindWindow(wxID_CANCEL));
        export_button->SetLabel("Export prefix");
        cancel->SetDefault();
        cancel->SetFocus();
        layout->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(8));
        review.SetSizer(layout);
        review.SetMinSize(FromDIP(wxSize(500, 300)));
        return review.ShowModal() == wxID_OK;
    }

    void clear_prefix_command() {
        if (!trace_prefix_command_->IsShown()) return;
        trace_prefix_command_->Clear();
        trace_prefix_command_->Hide();
        trace_differences_page_->Layout();
    }

    void open_replay_file() {
        if (capturing_) return;
        wxFileDialog dialog(this, "Open replay file", {}, {}, "OpenUI WX replay files (*.ouwxtrace)|*.ouwxtrace",
                            wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dialog.ShowModal() == wxID_OK && !load_replay_file(dialog.GetPath())) {
            SetStatusText("Invalid or unsupported replay file.");
        }
    }

    bool load_replay_file(const wxString& path) {
        if (capturing_) return false;
        auto imported = SourceTrace::read_replay(path);
        if (!imported) return false;
        clear_prefix_command();
        trace_ = std::move(*imported);
        trace_rows_->Clear();
        tabs_->ChangeSelection(tabs_->FindPage(trace_rows_->GetParent()));
        replay_trace();
        return true;
    }

    bool can_advance() const {
        return (current_mode_ == Mode::replay || current_mode_ == Mode::local)
            && session_ && playback_state_ == Playback::ready;
    }

    std::size_t chunk_count() const {
        if (current_mode_ == Mode::replay) return chunks.size();
        return (local_source_.size() + local_chunk_bytes_ - 1) / local_chunk_bytes_;
    }

    std::string_view current_chunk() const {
        if (current_mode_ == Mode::replay) return chunks[next_chunk_];
        return std::string_view(local_source_).substr(next_chunk_ * local_chunk_bytes_, local_chunk_bytes_);
    }

    void toggle_playback() {
        if (!can_advance()) return;
        if (playback_.IsRunning()) playback_.Stop();
        else playback_.Start(current_mode_ == Mode::replay ? replay_interval_ : local_chunk_interval);
        update_playback_status();
    }

    void advance() {
        if (!can_advance()) return;
        const auto total = chunk_count();
        if (next_chunk_ < total) {
            if (append_source(current_chunk())) ++next_chunk_;
            else playback_state_ = Playback::failed;
        }
        if (playback_state_ == Playback::ready && next_chunk_ == total) {
            playback_state_ = update_stream(TraceKind::finish) == UpdateResult::applied
                ? Playback::complete : Playback::failed;
        }
        if (playback_state_ != Playback::ready) playback_.Stop();
        update_playback_status();
        refresh_inspectors();
    }

    bool append_source(std::string_view chunk) {
        if (update_stream(TraceKind::append, chunk) != UpdateResult::applied) return false;
        received_->append(chunk);
        show_source();
        return true;
    }

    void update_playback_controls() {
        const bool playing = playback_.IsRunning();
        play_->SetLabel(playing ? "Pause" : "Play");
        play_->Enable(can_advance());
        step_->Enable(can_advance() && !playing);
        stop_->Enable(can_advance() && current_mode_ == Mode::local);
    }

    void update_playback_status() {
        update_playback_controls();
        wxString status;
        switch (playback_state_) {
        case Playback::ready: status = playback_.IsRunning() ? "Playing" : "Paused"; break;
        case Playback::complete:
            status = current_mode_ == Mode::local && !renderer_->diagnostics().empty()
                ? "Complete with diagnostics" : "Complete";
            break;
        case Playback::cancelled: status = "Stopped"; break;
        case Playback::failed: status = "Failed"; break;
        }
        wxString message = mode_->GetLabel() + display(" · ") + status;
        if (const auto total = chunk_count()) {
            message += display(" · ") + wxString::Format("%zu/%zu chunks", next_chunk_, total);
        }
        SetStatusText(message);
    }

    void show_source() {
        std::ostringstream numbered;
        std::istringstream source(std::string(received_->source()));
        std::string line;
        for (std::size_t index = 1; std::getline(source, line); ++index) {
            numbered << index << "  " << line << '\n';
        }
        show_text(*source_, display(numbered.str()));
    }

    void refresh_inspectors() {
        wxString diagnostic_text;
        for (const auto& diagnostic : renderer_->diagnostics()) {
            diagnostic_text += display(diagnostic.code);
            if (!diagnostic.statement.empty()) diagnostic_text += display(" · ") + display(diagnostic.statement);
            diagnostic_text += "\n";
        }
        show_text(*diagnostics_, diagnostic_text.empty() ? "No diagnostics" : diagnostic_text);

        const auto* snapshot = renderer_->inspection();
        if (!snapshot) {
            update_tree({});
            show_text(*details_, {});
            show_text(*state_, {});
            return;
        }
        if (inspected_session_ == snapshot->session && inspected_revision_ == snapshot->revision) return;
        inspected_session_ = snapshot->session;
        inspected_revision_ = snapshot->revision;
        show_text(*state_, display(snapshot->state_json));
        update_tree(snapshot->components);
        show_component();
    }

    const ComponentRow* selected_row() const {
        const auto item = tree_->GetSelection();
        return item.IsOk() ? static_cast<const ComponentRow*>(tree_->GetItemData(item)) : nullptr;
    }

    void update_tree(const std::vector<ComponentInspection>& components) {
        if (std::equal(tree_components_.begin(), tree_components_.end(), components.begin(), components.end(),
                       [](const auto& left, const auto& right) {
                           return left.key == right.key && left.parent == right.parent
                               && left.type == right.type && left.statement == right.statement;
                       })) return;

        const auto* selected = selected_row();
        const auto selected_key = selected ? tree_components_[selected->index].key : std::string{};
        std::unordered_set<std::string> collapsed;
        for (std::size_t index = 0; index < tree_items_.size(); ++index) {
            if (tree_->ItemHasChildren(tree_items_[index]) && !tree_->IsExpanded(tree_items_[index])) {
                collapsed.insert(tree_components_[index].key);
            }
        }
        tree_->Freeze();
        tree_->DeleteAllItems();
        tree_items_.clear();
        tree_components_ = components;
        const auto root = tree_->AddRoot("Rendered components");
        wxTreeItemId selection;
        for (std::size_t index = 0; index < components.size(); ++index) {
            const auto& component = components[index];
            const auto parent = component.parent ? tree_items_[*component.parent] : root;
            auto label = display(component.type);
            if (!component.statement.empty()) label += "  " + display(component.statement);
            const auto item = tree_->AppendItem(parent, label, -1, -1, new ComponentRow(index));
            tree_items_.push_back(item);
            if (component.key == selected_key) selection = item;
        }
        for (std::size_t index = 0; index < components.size(); ++index) {
            if (!collapsed.contains(components[index].key) && tree_->ItemHasChildren(tree_items_[index])) {
                tree_->Expand(tree_items_[index]);
            }
        }
        if (selection.IsOk()) tree_->SelectItem(selection);
        tree_->Thaw();
    }

    void show_component() {
        const auto* snapshot = renderer_->inspection();
        const auto* row = selected_row();
        if (!snapshot || !row || row->index >= snapshot->components.size()) {
            show_text(*details_, {});
            return;
        }
        const auto& component = snapshot->components[row->index];
        show_text(*details_, "Type: " + display(component.type) + "\nStatement: " + display(component.statement)
            + "\nInstance: " + display(component.key) + "\nDisplay text: " + display(component.display_text));
    }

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

} // namespace

class WorkbenchApp final : public wxApp {
public:
    bool OnInit() override {
        const bool check_trace = argc >= 2 && wxString(argv[1]) == "--check-trace";
#ifdef OPENUIWX_WORKBENCH_VERIFY
        const bool verify_form_capture = argc == 3 && wxString(argv[1]) == "--verify-form-capture";
        const bool verify_form_trace = argc == 3 && wxString(argv[1]) == "--verify-form-trace";
        const bool verify_difference = (argc == 3 || argc == 4) && wxString(argv[1]) == "--verify-trace-difference";
        const bool verify = argc == 2 && wxString(argv[1]) == "--verify";
        const bool verify_local = argc == 2 && wxString(argv[1]) == "--verify-local";
        const bool verify_trace = (argc == 2 || argc == 3) && wxString(argv[1]) == "--verify-trace";
#else
        constexpr bool verify_form_capture = false;
        constexpr bool verify_form_trace = false;
        constexpr bool verify_difference = false;
        bool verify = false;
        bool verify_local = false;
        bool verify_trace = false;
#endif
        unsigned port = 0;
        bool verify_openrouter = false;
        bool verify_local_provider = false;
#if defined(OPENUIWX_WORKBENCH_VERIFY) && defined(OPENUIWX_WORKBENCH_RESPONSES)
        verify_openrouter = argc == 2 && wxString(argv[1]) == "--verify-openrouter";
        verify_local_provider = argc == 2 && wxString(argv[1]) == "--verify-local-provider";
        if (argc == 3 && wxString(argv[1]) == "--verify-live") {
            unsigned long parsed = 0;
            if (!wxString(argv[2]).ToULong(&parsed) || parsed == 0 || parsed > 65535) return false;
            port = static_cast<unsigned>(parsed);
        }
#endif
        if (verify || verify_local || verify_trace || port || verify_openrouter || verify_local_provider || check_trace ||
            verify_form_capture || verify_form_trace || verify_difference) verification_result = 1;
        const auto trace_path = (argc == 3 || (verify_difference && argc == 4)) ? wxString(argv[2]) : wxString{};
        [[maybe_unused]] const auto prefix_path = verify_difference && argc == 4 ? wxString(argv[3]) : wxString{};
        auto* frame = new Workbench(verify ? 450 : 3000, port);
        if (!check_trace) frame->Show();
        frame->CallAfter([=] {
            if (check_trace || verify_form_trace) {
                frame->check_trace_file(trace_path, verify_form_trace);
                return;
            }
#ifdef OPENUIWX_WORKBENCH_VERIFY
            if (verify_difference) {
                frame->verify_trace_difference(trace_path, prefix_path);
                return;
            }
            if (verify_form_capture) {
                frame->verify_form_capture(trace_path);
                return;
            }
#endif
            frame->restart_replay(!verify && !verify_local && !verify_trace && !port && !verify_openrouter
                                  && !verify_local_provider);
#ifdef OPENUIWX_WORKBENCH_VERIFY
            if (verify) verify_workbench(*frame);
            if (verify_local) verify_local_workbench(*frame);
            if (verify_trace) frame->verify_trace(trace_path);
#endif
#if defined(OPENUIWX_WORKBENCH_VERIFY) && defined(OPENUIWX_WORKBENCH_RESPONSES)
            if (port) verify_live_workbench(*frame);
            if (verify_openrouter) verify_openrouter_workbench(*frame);
            if (verify_local_provider) verify_local_provider_workbench(*frame);
#endif
        });
        return true;
    }

    int OnRun() override {
        const auto result = wxApp::OnRun();
        return verification_result.value_or(result);
    }
};

wxIMPLEMENT_APP(WorkbenchApp);

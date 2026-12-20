// Workbench entry point: command-line modes for interactive use, trace checks and verification.
#include "workbench_frame.hpp"

#include <wx/app.h>

#include <optional>

namespace {
std::optional<int> verification_result;
} // namespace

void finish_workbench_verification(wxFrame& frame, int code) {
    verification_result = code;
    frame.Close();
}

using openui::workbench::Workbench;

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
        if (verify || verify_local || verify_trace || port || verify_openrouter || verify_local_provider || check_trace
            || verify_form_capture || verify_form_trace || verify_difference)
            verification_result = 1;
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

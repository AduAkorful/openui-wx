#include "openui/wx/renderer_panel.hpp"
#ifdef OPENUIWX_WORKBENCH_RESPONSES
#include "responses_provider.hpp"
#endif

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/frame.h>
#include <wx/notebook.h>
#include <wx/spinctrl.h>
#include <wx/statusbr.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <wx/treectrl.h>
#include <wx/uiaction.h>
#include <wx/weakref.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

void finish_workbench_verification(wxFrame& frame, int code);

namespace {

template <typename Control>
Control* named(wxFrame& frame, const wxString& name) {
    return dynamic_cast<Control*>(wxWindow::FindWindowByName(name, &frame));
}

wxTreeItemId find_item(wxTreeCtrl& tree, wxTreeItemId root, const wxString& label) {
    if (!root.IsOk() || tree.GetItemText(root) == label) return root;
    wxTreeItemIdValue cookie;
    for (auto item = tree.GetFirstChild(root, cookie); item.IsOk(); item = tree.GetNextChild(root, cookie)) {
        const auto match = find_item(tree, item, label);
        if (match.IsOk()) return match;
    }
    return {};
}

// The toolkit sends real key events to the preview. The synthetic transport
// button events let the test advance replay without changing keyboard focus.
void press(wxButton& button) {
    wxCommandEvent event(wxEVT_BUTTON, button.GetId());
    event.SetEventObject(&button);
    button.GetEventHandler()->ProcessEvent(event);
}

class Verification {
public:
    Verification(wxFrame& frame, std::function<bool()> save_trace)
        : timer(&frame),
          frame_(frame),
          deadline_(std::chrono::steady_clock::now() + std::chrono::seconds(12)),
          save_trace_(std::move(save_trace)) {}

    void tick() {
        if (!expect(std::chrono::steady_clock::now() < deadline_, "timed out waiting for native Workbench behavior"))
            return;
        switch (phase_) {
        case Phase::setup: setup(); break;
        case Phase::first_edit: first_edit(); break;
        case Phase::banner: banner(); break;
        case Phase::second_edit: second_edit(); break;
        case Phase::finish: finish(); break;
        case Phase::submit: submit(); break;
        case Phase::submitted: submitted(); break;
        }
    }

    wxTimer timer;

private:
    enum class Phase { setup, first_edit, banner, second_edit, finish, submit, submitted };

    bool expect(bool condition, const char* message) {
        if (condition) return true;
        complete(1, message);
        return false;
    }

    void complete(int code, const char* message) {
        timer.Stop();
        if (renderer_ && phase_ == Phase::submitted) renderer_->set_action_handler({});
        (code ? std::cerr : std::cout) << message << '\n';
        finish_workbench_verification(frame_, code);
    }

    void setup() {
        input_ = named<wxTextCtrl>(frame_, "openui:nameField");
        source_ = named<wxTextCtrl>(frame_, "received-source");
        state_ = named<wxTextCtrl>(frame_, "runtime-state");
        details_ = named<wxTextCtrl>(frame_, "component-details");
        tree_ = named<wxTreeCtrl>(frame_, "component-tree");
        renderer_ = named<openui::wx::RendererPanel>(frame_, "native-preview");
        step_ = named<wxButton>(frame_, "replay-step");
        play_ = named<wxButton>(frame_, "replay-play");
        restart_ = named<wxButton>(frame_, "replay-restart");
        auto* inspectors = named<wxNotebook>(frame_, "inspectors");
        if (!expect(input_ && source_ && state_ && details_ && tree_ && renderer_ && step_ && play_ && restart_
                        && inspectors,
                    "initial replay or inspector controls are missing"))
            return;
#ifdef OPENUIWX_WORKBENCH_RESPONSES
        const auto* generate = named<wxButton>(frame_, "live-generate");
        if (!expect(generate && !generate->IsEnabled(), "live generation was enabled without credentials")) return;
#endif
        const auto* inspection = renderer_->inspection();
        const auto field = find_item(*tree_, tree_->GetRootItem(), "Input  nameField");
        if (!expect(inspection && !inspection->components.empty() && field.IsOk()
                        && !source_->GetValue().Contains("Summary ready")
                        && frame_.GetStatusBar()->GetStatusText().Contains("1/4"),
                    "initial inspectors do not reflect the first replay chunk"))
            return;
        inspectors->ChangeSelection(1);
        tree_->SelectItem(field);
        instance_details_ = details_->GetValue().BeforeLast('\n');
        if (!expect(instance_details_.Contains("Instance: /") && instance_details_.Contains("nameField"),
                    "component details do not expose the real renderer key"))
            return;
        input_->SetFocus();
        phase_ = Phase::first_edit;
    }

    void first_edit() {
        if (wxWindow::FindFocus() != input_.get()) return;
        if (!typed_) {
            typed_ = true;
            if (!expect(simulator_.Text("Ada"), "could not send the first native text edit")) return;
        }
        if (input_->GetValue() != "Ada" || !state_->GetValue().Contains("\"Ada\"")) return;
        input_->SetInsertionPoint(1);
        if (!expect(simulator_.Char(WXK_F6), "could not step the replay from the keyboard")) return;
        phase_ = Phase::banner;
    }

    void banner() {
        if (!source_->GetValue().Contains("Summary ready")) return;
        if (!expect(preserved("Ada", 1) && source_->GetValue().Contains("Summary ready")
                        && find_item(*tree_, tree_->GetRootItem(), "Callout  banner").IsOk()
                        && details_->GetValue().BeforeLast('\n') == instance_details_,
                    "inserting a sibling above the form changed input or inspector identity"))
            return;
        if (!expect(simulator_.Text("x"), "could not send a native edit between chunks")) return;
        phase_ = Phase::second_edit;
    }

    void second_edit() {
        if (input_->GetValue() != "Axda" || !state_->GetValue().Contains("\"Axda\"")) return;
        if (!expect(preserved("Axda", 2), "the second edit went to the wrong control or caret")) return;
        press(*play_);
        phase_ = Phase::finish;
    }

    void finish() {
        if (!frame_.GetStatusBar()->GetStatusText().Contains("Complete")) return;
        const auto* inspection = renderer_->inspection();
        const auto* diagnostics = named<wxTextCtrl>(frame_, "source-diagnostics");
        if (!expect(inspection && preserved("Axda", 2) && source_->GetValue().Contains("sales = Series")
                        && state_->GetValue().Contains("\"report\"")
                        && state_->GetValue().Contains("\"componentType\": \"input\"")
                        && state_->GetValue().Contains("\"Axda\"")
                        && find_item(*tree_, tree_->GetRootItem(), "BarChart  chart").IsOk()
                        && details_->GetValue().BeforeLast('\n') == instance_details_ && diagnostics
                        && diagnostics->GetValue() == "No diagnostics",
                    "finishing replay changed focus or produced inconsistent inspectors"))
            return;

        if (save_trace_ && !expect(save_trace_(), "Could not record and export the opted-in text and caret.")) return;
        if (!expect(simulator_.Char(WXK_TAB), "could not Tab from the rendered text field")) return;
        phase_ = Phase::submit;
    }

    void submit() {
        auto* send = named<wxButton>(frame_, "openui:send");
        if (!expect(send, "the scoped form action is missing")) return;
        if (wxWindow::FindFocus() != send) return;
        submitted_session_ = renderer_->inspection()->session;
        renderer_->set_action_handler([this](const auto& action) {
            submitted_ = action.session == submitted_session_ && action.form_name == "report"
                && action.form_json.find("Axda") != std::string::npos;
        });
        phase_ = Phase::submitted;
        expect(simulator_.Char(WXK_SPACE), "could not activate the focused form button");
    }

    void submitted() {
        if (!submitted_) return;
        renderer_->set_action_handler({});
        press(*restart_);
        const auto* inspection = renderer_->inspection();
        if (!expect(inspection && inspection->session != submitted_session_ && state_->GetValue() == "{}"
                        && !source_->GetValue().Contains("sales = Series")
                        && !find_item(*tree_, tree_->GetRootItem(), "BarChart  chart").IsOk(),
                    "restarting replay retained the previous session's inspected data"))
            return;
        complete(0, "Workbench replay preserved native focus, caret, widget identity and submitted form edits.");
    }

    bool preserved(const wxString& value, long caret) const {
        return input_ && named<wxTextCtrl>(frame_, "openui:nameField") == input_.get()
            && wxWindow::FindFocus() == input_.get() && input_->GetValue() == value
            && input_->GetInsertionPoint() == caret;
    }

    wxFrame& frame_;
    std::chrono::steady_clock::time_point deadline_;
    Phase phase_ = Phase::setup;
    std::function<bool()> save_trace_;
    wxUIActionSimulator simulator_;
    wxWeakRef<wxTextCtrl> input_;
    wxTextCtrl* source_ = nullptr;
    wxTextCtrl* state_ = nullptr;
    wxTextCtrl* details_ = nullptr;
    wxTreeCtrl* tree_ = nullptr;
    openui::wx::RendererPanel* renderer_ = nullptr;
    wxButton* step_ = nullptr;
    wxButton* play_ = nullptr;
    wxButton* restart_ = nullptr;
    wxString instance_details_;
    openui::wx::SessionId submitted_session_ = 0;
    bool submitted_ = false;
    bool typed_ = false;
};

} // namespace

void verify_workbench(wxFrame& frame, std::function<bool()> save_trace) {
    auto verification = std::make_shared<Verification>(frame, std::move(save_trace));
    frame.Bind(wxEVT_TIMER, [verification](wxTimerEvent&) { verification->tick(); }, verification->timer.GetId());
    verification->timer.Start(20);
}

namespace {

constexpr std::string_view local_prefix = R"(root = Stack([late, localForm])
localForm = Form("local", Buttons([localSubmit]), [FormControl("Name", localInput)])
localInput = Input("name", "Type your name", "text", {required: true})
localSubmit = Button("Submit", @ToAssistant("Saved"))
)";

class LocalVerification {
public:
    explicit LocalVerification(wxFrame& frame)
        : timer(&frame), frame_(frame), deadline_(std::chrono::steady_clock::now() + std::chrono::seconds(15)) {}

    void tick() {
        if (!expect(std::chrono::steady_clock::now() < deadline_, "Timed out in the Local Source test.")) return;
        switch (phase_) {
        case Phase::setup: setup(); break;
        case Phase::typing: verify_partial_utf8(); break;
        case Phase::finishing: verify_stream_completion(); break;
        case Phase::stopped: verify_stopped_stream_and_run(); break;
        }
    }

    wxTimer timer;

private:
    enum class Phase { setup, typing, finishing, stopped };

    bool expect(bool condition, const char* message) {
        if (condition) return true;
        finish(1, message);
        return false;
    }

    void finish(int code, const char* message) {
        timer.Stop();
        (code ? std::cerr : std::cout) << message << '\n';
        finish_workbench_verification(frame_, code);
    }

    bool status(const wxString& text) const { return frame_.GetStatusBar()->GetStatusText().Contains(text); }

    void setup() {
        editor_ = named<wxTextCtrl>(frame_, "local-source-editor");
        chunk_size_ = named<wxSpinCtrl>(frame_, "local-chunk-bytes");
        stream_ = named<wxButton>(frame_, "local-stream");
        run_ = named<wxButton>(frame_, "local-run");
        stop_ = named<wxButton>(frame_, "local-stop");
        pause_ = named<wxButton>(frame_, "replay-play");
        step_ = named<wxButton>(frame_, "replay-step");
        restart_ = named<wxButton>(frame_, "replay-restart");
        source_ = named<wxTextCtrl>(frame_, "received-source");
        state_ = named<wxTextCtrl>(frame_, "runtime-state");
        diagnostics_ = named<wxTextCtrl>(frame_, "source-diagnostics");
        auto* inspectors = named<wxNotebook>(frame_, "inspectors");
        if (!expect(editor_ && chunk_size_ && stream_ && run_ && stop_ && pause_ && step_ && restart_ && source_
                        && state_ && diagnostics_ && inspectors && status("Offline replay"),
                    "The Workbench did not start with offline replay and an editable local source tab."))
            return;

        inspectors->ChangeSelection(3);
        constexpr std::string_view late = "\nlate = InlineHeader(\"Caf";
        // Position the lead byte of é at the end of chunk two.
        std::string draft(local_prefix);
        draft +=
            "//" + std::string(local_prefix.size() - late.size() - 3, 'x') + std::string(late) + "\xC3\xA9 ready\")\n";
        editor_->SetValue(wxString::FromUTF8(draft));
        chunk_size_->SetValue(static_cast<int>(local_prefix.size()));
        press(*stream_);
        press(*pause_);
        if (!expect((input_ = named<wxTextCtrl>(frame_, "openui:localInput")) && status("Local source")
                        && status("1/3 chunks") && stop_->IsEnabled() && step_->IsEnabled()
                        && source_->GetValue().Contains("localSubmit") && !source_->GetValue().Contains("late ="),
                    "The first local chunk did not create the expected native form."))
            return;

        // A local run uses a snapshot of the editor when Stream is pressed.
        editor_->SetValue("root = TextContent(\"Draft for the next run\")");
        input_->SetFocus();
        phase_ = Phase::typing;
    }

    void verify_partial_utf8() {
        if (wxWindow::FindFocus() != input_.get()) return;
        if (!typed_) {
            typed_ = true;
            if (!expect(simulator_.Text("Ada"), "Could not type into the local preview.")) return;
        }
        if (input_->GetValue() != "Ada" || !state_->GetValue().Contains("\"Ada\"")) return;
        input_->SetInsertionPoint(1);
        press(*step_);
        if (!expect(preserved("Ada", 1) && status("2/3 chunks") && source_->GetValue().Contains("Caf")
                        && !source_->GetValue().Contains(wxString::FromUTF8("\xC3\xA9"))
                        && editor_->GetValue().Contains("Draft for the next run"),
                    "A partial UTF-8 chunk changed the field, source prefix, or editor draft."))
            return;
        if (!expect(simulator_.Text("x"), "Could not type between local chunks.")) return;
        phase_ = Phase::finishing;
    }

    void verify_stream_completion() {
        if (!preserved("Axda", 2)) return;
        press(*step_);
        if (!expect(preserved("Axda", 2) && status("Complete") && status("3/3 chunks") && !stop_->IsEnabled()
                        && source_->GetValue().Contains(wxString::FromUTF8("Caf\xC3\xA9 ready"))
                        && state_->GetValue().Contains("\"Axda\"") && diagnostics_->GetValue() == "No diagnostics",
                    "Completing the local stream did not preserve the edited form and resolved Unicode."))
            return;

        constexpr std::string_view first =
            "root = Stack([stopInput, stopLate])\nstopInput = Input(\"stop\", \"Stop test\")\n";
        editor_->SetValue(wxString::FromUTF8(std::string(first) + "stopLate = TextContent(\"Must stay unread\")\n"));
        chunk_size_->SetValue(static_cast<int>(first.size()));
        press(*stream_);
        if (!expect(status("1/2 chunks") && stop_->IsEnabled(), "Could not start the cancellable local stream."))
            return;
        press(*stop_);
        stopped_at_ = std::chrono::steady_clock::now();
        phase_ = Phase::stopped;
    }

    void verify_stopped_stream_and_run() {
        if (std::chrono::steady_clock::now() - stopped_at_ < std::chrono::milliseconds(300)) return;
        const auto* stopped = named<wxTextCtrl>(frame_, "openui:stopInput");
        if (!expect(status("Stopped") && status("1/2 chunks") && stopped && !stopped->IsEnabled()
                        && !source_->GetValue().Contains("Must stay unread") && !stop_->IsEnabled()
                        && !step_->IsEnabled(),
                    "Stopping a local stream allowed late chunks or a live input."))
            return;

        const wxString invalid = "root = UnknownLocalWidget(\"Fix me\")";
        editor_->SetValue(invalid);
        press(*run_);
        if (!expect(status("Complete with diagnostics") && diagnostics_->GetValue().Contains("unknown-component")
                        && editor_->GetValue() == invalid && editor_->IsEditable(),
                    "The batch runner did not preserve invalid source and expose diagnostics."))
            return;
        editor_->SetValue("root = TextContent(\"Fixed locally\")");
        press(*run_);
        if (!expect(status("Local source") && status("Complete") && diagnostics_->GetValue() == "No diagnostics"
                        && source_->GetValue().Contains("Fixed locally"),
                    "The corrected source did not run through the native preview."))
            return;
        press(*restart_);
        if (!expect(status("Offline replay") && editor_->GetValue().Contains("Fixed locally")
                        && source_->GetValue().Contains("Quarterly report"),
                    "Returning to offline replay lost the local draft or source separation."))
            return;
        finish(0, "Local Source preserved native edits and UTF-8, stopped cleanly, and ran a corrected draft.");
    }

    bool preserved(const wxString& value, long caret) const {
        return input_ && named<wxTextCtrl>(frame_, "openui:localInput") == input_.get()
            && wxWindow::FindFocus() == input_.get() && input_->GetValue() == value
            && input_->GetInsertionPoint() == caret;
    }

    wxFrame& frame_;
    std::chrono::steady_clock::time_point deadline_;
    std::chrono::steady_clock::time_point stopped_at_;
    Phase phase_ = Phase::setup;
    wxUIActionSimulator simulator_;
    wxWeakRef<wxTextCtrl> input_;
    wxTextCtrl* editor_ = nullptr;
    wxTextCtrl* source_ = nullptr;
    wxTextCtrl* state_ = nullptr;
    wxTextCtrl* diagnostics_ = nullptr;
    wxSpinCtrl* chunk_size_ = nullptr;
    wxButton* stream_ = nullptr;
    wxButton* run_ = nullptr;
    wxButton* stop_ = nullptr;
    wxButton* pause_ = nullptr;
    wxButton* step_ = nullptr;
    wxButton* restart_ = nullptr;
    bool typed_ = false;
};

} // namespace

void verify_local_workbench(wxFrame& frame) {
    auto verification = std::make_shared<LocalVerification>(frame);
    frame.Bind(wxEVT_TIMER, [verification](wxTimerEvent&) { verification->tick(); }, verification->timer.GetId());
    verification->timer.Start(20);
}

#ifdef OPENUIWX_WORKBENCH_RESPONSES
namespace {

class LiveVerification {
public:
    explicit LiveVerification(wxFrame& frame)
        : timer(&frame), frame_(frame), deadline_(std::chrono::steady_clock::now() + std::chrono::seconds(15)) {}

    void tick() {
        if (std::chrono::steady_clock::now() >= deadline_) {
            std::cerr << "Test phase " << static_cast<int>(phase_)
                      << ", Workbench status: " << frame_.GetStatusBar()->GetStatusText().utf8_string() << '\n';
            finish(1, "Timed out in the live Workbench test");
            return;
        }
        switch (phase_) {
        case Phase::setup: setup(); break;
        case Phase::streaming: cancel_partial(); break;
        case Phase::cancelled: replay(); break;
        case Phase::replaying: retry(); break;
        case Phase::complete: verify_complete(); break;
        case Phase::interrupted: verify_interrupt(); break;
        case Phase::switching: switch_to_local(); break;
        case Phase::local: verify_local_isolated(); break;
        }
    }

    wxTimer timer;

private:
    enum class Phase { setup, streaming, cancelled, replaying, complete, interrupted, switching, local };

    bool expect(bool condition, const char* message) {
        if (!condition) finish(1, message);
        return condition;
    }

    void finish(int code, const char* message) {
        timer.Stop();
        (code ? std::cerr : std::cout) << message << '\n';
        finish_workbench_verification(frame_, code);
    }

    void run(const wxString& prompt, Phase next) {
        phase_ = next;
        prompt_->SetValue(prompt);
        press(*generate_);
    }

    bool status(const wxString& text) const { return frame_.GetStatusBar()->GetStatusText().Contains(text); }

    void setup() {
        prompt_ = named<wxTextCtrl>(frame_, "live-prompt");
        source_ = named<wxTextCtrl>(frame_, "received-source");
        generate_ = named<wxButton>(frame_, "live-generate");
        cancel_ = named<wxButton>(frame_, "live-cancel");
        restart_ = named<wxButton>(frame_, "replay-restart");
        tree_ = named<wxTreeCtrl>(frame_, "component-tree");
        renderer_ = named<openui::wx::RendererPanel>(frame_, "native-preview");
        if (!expect(prompt_ && source_ && generate_ && cancel_ && restart_ && tree_ && renderer_
                        && renderer_->inspection() && generate_->IsEnabled() && status("Offline replay"),
                    "The live-enabled Workbench did not start in offline replay"))
            return;
        session_ = renderer_->inspection()->session;
        run("cancel", Phase::streaming);
    }

    void cancel_partial() {
        const auto* field = named<wxTextCtrl>(frame_, "openui:partial");
        if (!field || !status("Streaming from OpenAI")) return;
        if (!expect(field->IsEnabled() && cancel_->IsEnabled() && !generate_->IsEnabled()
                        && source_->GetValue().Contains("partial = Input")
                        && renderer_->inspection()->session != session_,
                    "A streamed provider delta did not reach the same native preview and source inspector"))
            return;
        session_ = renderer_->inspection()->session;
        press(*cancel_);
        phase_ = Phase::cancelled;
    }

    void replay() {
        const auto* field = named<wxTextCtrl>(frame_, "openui:partial");
        if (!expect(status("Cancelled") && field && !field->IsEnabled() && !cancel_->IsEnabled()
                        && source_->GetValue().Contains("partial = Input"),
                    "Cancellation did not retain and disable the partial preview"))
            return;
        press(*restart_);
        phase_ = Phase::replaying;
    }

    void retry() {
        if (!generate_->IsEnabled()) return;
        if (!expect(status("Offline replay") && source_->GetValue().Contains("Quarterly report")
                        && !source_->GetValue().Contains("partial = Input")
                        && renderer_->inspection()->session != session_,
                    "A cancelled stream affected the subsequent offline replay"))
            return;
        auto* provider = named<wxChoice>(frame_, "live-provider");
        if (!expect(provider && provider->SetStringSelection("OpenRouter"),
                    "OpenRouter is missing from the provider picker"))
            return;
        wxCommandEvent changed(wxEVT_CHOICE, provider->GetId());
        changed.SetEventObject(provider);
        provider->GetEventHandler()->ProcessEvent(changed);
        run(wxString::FromUTF8("complete: \"caf\xC3\xA9\""), Phase::complete);
    }

    void verify_complete() {
        if (!status("Complete")) return;
        const auto* field = named<wxTextCtrl>(frame_, "openui:finishedField");
        const auto* inspection = renderer_->inspection();
        if (!expect(field && field->IsEnabled() && generate_->IsEnabled() && !cancel_->IsEnabled() && inspection
                        && !inspection->components.empty()
                        && find_item(*tree_, tree_->GetRootItem(), "Input  finishedField").IsOk()
                        && source_->GetValue().Contains(wxString::FromUTF8("Caf\xC3\xA9 ready"))
                        && !source_->GetValue().Contains("response.output_text"),
                    "The completed response lost text or did not finish as an interactive native preview"))
            return;
        run("truncated", Phase::interrupted);
    }

    void verify_interrupt() {
        if (!status("Stream interrupted")) return;
        const auto* field = named<wxTextCtrl>(frame_, "openui:unfinished");
        if (!expect(field && !field->IsEnabled() && !cancel_->IsEnabled() && generate_->IsEnabled(),
                    "A disconnected stream was accepted as a complete response"))
            return;
        run("switch", Phase::switching);
    }

    void switch_to_local() {
        if (!status("Streaming from OpenRouter") || !source_->GetValue().Contains("switchField = Input")) return;
        auto* editor = named<wxTextCtrl>(frame_, "local-source-editor");
        auto* local_run = named<wxButton>(frame_, "local-run");
        if (!expect(editor && local_run && cancel_->IsEnabled(), "Local Run was unavailable during live generation."))
            return;
        session_ = renderer_->inspection()->session;
        editor->SetValue("root = TextContent(\"Local after live\")");
        press(*local_run);
        phase_ = Phase::local;
    }

    void verify_local_isolated() {
        if (!generate_->IsEnabled()) return;
        if (!expect(status("Local source") && status("Complete") && !cancel_->IsEnabled()
                        && renderer_->inspection()->session != session_
                        && source_->GetValue().Contains("Local after live")
                        && !source_->GetValue().Contains("switchField"),
                    "Starting a local draft did not cancel and isolate the active provider stream."))
            return;
        finish(0,
               "Live Workbench streamed native controls, cancelled and returned to offline, rejected an interrupted "
               "response, and switched safely to local source.");
    }

    wxFrame& frame_;
    std::chrono::steady_clock::time_point deadline_;
    Phase phase_ = Phase::setup;
    wxTextCtrl* prompt_ = nullptr;
    wxTextCtrl* source_ = nullptr;
    wxButton* generate_ = nullptr;
    wxButton* cancel_ = nullptr;
    wxButton* restart_ = nullptr;
    wxTreeCtrl* tree_ = nullptr;
    openui::wx::RendererPanel* renderer_ = nullptr;
    openui::wx::SessionId session_ = 0;
};

} // namespace

void verify_live_workbench(wxFrame& frame) {
    auto verification = std::make_shared<LiveVerification>(frame);
    frame.Bind(wxEVT_TIMER, [verification](wxTimerEvent&) { verification->tick(); }, verification->timer.GetId());
    verification->timer.Start(20);
}
#endif

#ifdef OPENUIWX_WORKBENCH_RESPONSES
// Run by native.workbench_live_transport with the Local provider configured only through
// OPENUIWX_LOCAL_BASE_URL and OPENUIWX_LOCAL_MODEL, pointing at the loopback fixture.
void verify_local_provider_workbench(wxFrame& frame) {
    using openui::workbench::local_responses_endpoint;
    const auto rejected = [](std::string_view url) { return !local_responses_endpoint(url); };
    if (local_responses_endpoint("http://localhost:11434/v1/") != "http://localhost:11434/v1/responses"
        || local_responses_endpoint("http://127.0.0.1:1234/v1") != "http://127.0.0.1:1234/v1/responses"
        || local_responses_endpoint("http://[::1]:8080/v1") != "http://[::1]:8080/v1/responses"
        || local_responses_endpoint("https://models.example.com/v1") != "https://models.example.com/v1/responses"
        || !rejected("http://example.com/v1") || !rejected("http://192.168.1.4:11434/v1")
        || !rejected("http://127.0.0.1.example.com/v1") || !rejected("http://localhost.example.com/v1")
        || !rejected("ftp://localhost/v1") || !rejected("http://user:secret@localhost/v1")
        || !rejected("https://models.example.com/v1?key=1") || !rejected("localhost:11434")
        || !rejected("http://local host/v1") || !rejected("")) {
        std::cerr << "Local endpoint validation accepted or rejected the wrong URL.\n";
        finish_workbench_verification(frame, 1);
        return;
    }

    using Clock = std::chrono::steady_clock;
    struct State {
        explicit State(wxFrame& frame) : timer(&frame) {}
        wxTimer timer;
        Clock::time_point deadline = Clock::now() + std::chrono::seconds(15);
        bool started = false;
    };
    auto state = std::make_shared<State>(frame);
    frame.Bind(
        wxEVT_TIMER,
        [state, &frame](wxTimerEvent&) {
            const auto finish = [&frame, &state](int code, const char* message) {
                state->timer.Stop();
                (code ? std::cerr : std::cout) << message << '\n';
                finish_workbench_verification(frame, code);
            };
            const auto status = frame.GetStatusBar()->GetStatusText();
            auto* provider = named<wxChoice>(frame, "live-provider");
            auto* prompt = named<wxTextCtrl>(frame, "live-prompt");
            auto* generate = named<wxButton>(frame, "live-generate");
            if (!provider || !prompt || !generate) return finish(1, "The live Workbench controls are missing.");
            if (Clock::now() >= state->deadline) {
                std::cerr << "Workbench status: " << status.utf8_string() << '\n';
                return finish(1, "Timed out waiting for the local provider.");
            }
            if (!state->started) {
                // No OpenAI or OpenRouter key is set, so the picker must open on the configured local server.
                if (provider->GetStringSelection() != "Local" || !generate->IsEnabled()) {
                    return finish(1, "The Workbench did not select the configured local provider.");
                }
                prompt->SetValue("local");
                state->started = true;
                press(*generate);
                return;
            }
            if (!generate->IsEnabled()) return;
            const auto* field = named<wxTextCtrl>(frame, "openui:localField");
            if (!status.EndsWith("Complete") || !field || !field->IsEnabled()) {
                std::cerr << "Workbench status: " << status.utf8_string() << '\n';
                return finish(1, "The local provider did not stream an interactive native preview.");
            }
            finish(0,
                   "Local provider streamed a native preview from an OpenAI-compatible loopback server without a key.");
        },
        state->timer.GetId());
    state->timer.Start(20);
}

// Manual smoke. Uses the selected OpenRouter account and is excluded from CTest.
void verify_openrouter_workbench(wxFrame& frame) {
    using Clock = std::chrono::steady_clock;
    struct State {
        explicit State(wxFrame& frame) : timer(&frame) {}
        wxTimer timer;
        Clock::time_point deadline = Clock::now() + std::chrono::seconds(60);
        enum class Phase { start, complete, cancel, replay } phase = Phase::start;
    };

    auto state = std::make_shared<State>(frame);
    frame.Bind(
        wxEVT_TIMER,
        [state, &frame](wxTimerEvent&) {
            const auto finish = [&frame, &state](int code, const char* message) {
                state->timer.Stop();
                (code ? std::cerr : std::cout) << message << '\n';
                finish_workbench_verification(frame, code);
            };
            const auto status = frame.GetStatusBar()->GetStatusText();
            if (Clock::now() >= state->deadline) {
                std::cerr << "Workbench status: " << status.utf8_string() << '\n';
                finish(1, "Timed out waiting for OpenRouter Workbench verification.");
                return;
            }

            auto* provider = named<wxChoice>(frame, "live-provider");
            auto* prompt = named<wxTextCtrl>(frame, "live-prompt");
            auto* generate = named<wxButton>(frame, "live-generate");
            auto* cancel = named<wxButton>(frame, "live-cancel");
            auto* restart = named<wxButton>(frame, "replay-restart");
            auto* source = named<wxTextCtrl>(frame, "received-source");
            auto* renderer = named<openui::wx::RendererPanel>(frame, "native-preview");
            if (!provider || !prompt || !generate || !cancel || !restart || !source || !renderer) {
                finish(1, "The live Workbench controls are missing.");
                return;
            }

            switch (state->phase) {
            case State::Phase::start: {
                if (!provider->SetStringSelection("OpenRouter")) {
                    finish(1, "OpenRouter is missing from the provider picker.");
                    return;
                }
                wxCommandEvent changed(wxEVT_CHOICE, provider->GetId());
                changed.SetEventObject(provider);
                provider->GetEventHandler()->ProcessEvent(changed);
                if (!generate->IsEnabled()) {
                    finish(1, "OPENROUTER_API_KEY is unavailable to the Workbench.");
                    return;
                }
                prompt->SetValue("Output a two-widget UI: InlineHeader with the title \"OpenRouter connected\" and "
                                 "a text Input with placeholder \"Type your name\". Use a Stack root.");
                state->phase = State::Phase::complete;
                press(*generate);
                break;
            }
            case State::Phase::complete: {
                if (!generate->IsEnabled()) return;
                const auto* snapshot = renderer->inspection();
                const bool has_input = snapshot
                    && std::any_of(snapshot->components.begin(), snapshot->components.end(),
                                   [](const auto& node) { return node.type == "Input"; });
                if (!status.EndsWith("Complete") || !has_input
                    || !source->GetValue().Contains("OpenRouter connected")) {
                    std::cerr << "Workbench status: " << status.utf8_string() << '\n';
                    finish(1, "OpenRouter generation did not complete with a native text input.");
                    return;
                }
                std::cout << "OpenRouter generated and rendered a native text input.\n";
                prompt->SetValue("Generate a dashboard made of a Stack with 28 named Card references. In each card, "
                                 "include a distinct title and a short TextContent description of a fictional project. "
                                 "Output the root first and put each card in its own declaration.");
                state->phase = State::Phase::cancel;
                press(*generate);
                break;
            }
            case State::Phase::cancel:
                if (status.Contains("Streaming from OpenRouter") && cancel->IsEnabled()
                    && !source->GetValue().empty()) {
                    press(*cancel);
                    if (!frame.GetStatusBar()->GetStatusText().EndsWith("Cancelled") || cancel->IsEnabled()) {
                        finish(1, "OpenRouter cancellation did not reach the Workbench.");
                        return;
                    }
                    press(*restart);
                    state->phase = State::Phase::replay;
                } else if (generate->IsEnabled()) {
                    std::cerr << "Workbench status: " << status.utf8_string() << '\n';
                    finish(1, "The second OpenRouter response ended before cancellation.");
                }
                break;
            case State::Phase::replay:
                if (!generate->IsEnabled()) return;
                if (!status.Contains("Offline replay") || !source->GetValue().Contains("Quarterly report")) {
                    finish(1, "Offline replay did not recover after OpenRouter cancellation.");
                    return;
                }
                finish(0, "Cancelled an in-flight OpenRouter stream and returned to offline replay.");
            }
        },
        state->timer.GetId());
    state->timer.Start(20);
}
#endif

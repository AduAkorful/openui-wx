#include "openui/wx/renderer_panel.hpp"

#include <wx/app.h>
#include <wx/button.h>
#include <wx/evtloop.h>
#include <wx/frame.h>
#include <wx/notebook.h>
#include <wx/statusbr.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <wx/treectrl.h>
#include <wx/uiaction.h>
#include <wx/weakref.h>

#include <chrono>
#include <iostream>
#include <memory>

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
    explicit Verification(wxFrame& frame)
        : timer(&frame), frame_(frame), deadline_(std::chrono::steady_clock::now() + std::chrono::seconds(12)) {}

    void tick() {
        if (!expect(std::chrono::steady_clock::now() < deadline_, "timed out waiting for native Workbench behavior")) return;
        switch (phase_) {
        case Phase::setup: setup(); break;
        case Phase::first_edit: first_edit(); break;
        case Phase::second_edit: second_edit(); break;
        case Phase::finish: finish(); break;
        }
    }

    wxTimer timer;

private:
    enum class Phase { setup, first_edit, second_edit, finish };

    bool expect(bool condition, const char* message) {
        if (condition) return true;
        complete(1, message);
        return false;
    }

    void complete(int code, const char* message) {
        timer.Stop();
        (code ? std::cerr : std::cout) << message << '\n';
        wxTheApp->GetMainLoop()->Exit(code);
        frame_.Close();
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
        if (!expect(input_ && source_ && state_ && details_ && tree_ && renderer_ && step_ && play_ && restart_ && inspectors,
                    "initial replay or inspector controls are missing")) return;
#ifdef OPENUIWX_WORKBENCH_OPENAI
        const auto* generate = named<wxButton>(frame_, "live-generate");
        if (!expect(generate && !generate->IsEnabled(), "live generation was enabled without credentials")) return;
#endif
        const auto* inspection = renderer_->inspection();
        const auto field = find_item(*tree_, tree_->GetRootItem(), "Input  nameField");
        if (!expect(inspection && !inspection->components.empty() && field.IsOk()
                        && !source_->GetValue().Contains("Summary ready")
                        && frame_.GetStatusBar()->GetStatusText().Contains("1/4"),
                    "initial inspectors do not reflect the first replay chunk")) return;
        inspectors->ChangeSelection(1);
        tree_->SelectItem(field);
        instance_details_ = details_->GetValue().BeforeLast('\n');
        if (!expect(instance_details_.Contains("Instance: /") && instance_details_.Contains("nameField"),
                    "component details do not expose the real renderer key")) return;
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
        press(*step_);
        if (!expect(preserved("Ada", 1) && source_->GetValue().Contains("Summary ready")
                        && find_item(*tree_, tree_->GetRootItem(), "Callout  banner").IsOk()
                        && details_->GetValue().BeforeLast('\n') == instance_details_,
                    "inserting a sibling above the form changed input or inspector identity")) return;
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
        if (!expect(inspection && preserved("Axda", 2)
                        && source_->GetValue().Contains("sales = Series")
                        && state_->GetValue().Contains("\"report\"")
                        && state_->GetValue().Contains("\"componentType\": \"input\"")
                        && state_->GetValue().Contains("\"Axda\"")
                        && find_item(*tree_, tree_->GetRootItem(), "BarChart  chart").IsOk()
                        && details_->GetValue().BeforeLast('\n') == instance_details_
                        && diagnostics && diagnostics->GetValue() == "No diagnostics",
                    "finishing replay changed focus or produced inconsistent inspectors")) return;

        auto* send = named<wxButton>(frame_, "openui:send");
        if (!expect(send, "the scoped form action is missing")) return;
        bool submitted = false;
        const auto session = inspection->session;
        renderer_->set_action_handler([&submitted, session](const auto& action) {
            submitted = action.session == session && action.form_name == "report"
                && action.form_json.find("Axda") != std::string::npos;
        });
        press(*send);
        renderer_->set_action_handler({});
        if (!expect(submitted, "the form action did not include the native edit")) return;

        press(*restart_);
        inspection = renderer_->inspection();
        if (!expect(inspection && inspection->session != session
                        && state_->GetValue() == "{}" && !source_->GetValue().Contains("sales = Series")
                        && !find_item(*tree_, tree_->GetRootItem(), "BarChart  chart").IsOk(),
                    "restarting replay retained the previous session's inspected data")) return;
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
    bool typed_ = false;
};

} // namespace

void verify_workbench(wxFrame& frame) {
    auto verification = std::make_shared<Verification>(frame);
    frame.Bind(wxEVT_TIMER, [verification](wxTimerEvent&) { verification->tick(); }, verification->timer.GetId());
    verification->timer.Start(20);
}

#ifdef OPENUIWX_WORKBENCH_OPENAI
namespace {

class LiveVerification {
public:
    explicit LiveVerification(wxFrame& frame)
        : timer(&frame), frame_(frame), deadline_(std::chrono::steady_clock::now() + std::chrono::seconds(15)) {}

    void tick() {
        if (std::chrono::steady_clock::now() >= deadline_) {
            std::cerr << "Test phase " << static_cast<int>(phase_) << ", Workbench status: "
                      << frame_.GetStatusBar()->GetStatusText().utf8_string() << '\n';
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
        }
    }

    wxTimer timer;

private:
    enum class Phase { setup, streaming, cancelled, replaying, complete, interrupted };

    bool expect(bool condition, const char* message) {
        if (!condition) finish(1, message);
        return condition;
    }

    void finish(int code, const char* message) {
        timer.Stop();
        (code ? std::cerr : std::cout) << message << '\n';
        wxTheApp->GetMainLoop()->Exit(code);
        frame_.Close();
    }

    void run(const wxString& prompt, Phase next) {
        phase_ = next;
        prompt_->SetValue(prompt);
        press(*generate_);
    }

    bool status(const wxString& text) const {
        return frame_.GetStatusBar()->GetStatusText().Contains(text);
    }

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
                    "The live-enabled Workbench did not start in offline replay")) return;
        session_ = renderer_->inspection()->session;
        run("cancel", Phase::streaming);
    }

    void cancel_partial() {
        const auto* field = named<wxTextCtrl>(frame_, "openui:partial");
        if (!field || !status("Streaming from OpenAI")) return;
        if (!expect(field->IsEnabled() && cancel_->IsEnabled() && !generate_->IsEnabled()
                    && source_->GetValue().Contains("partial = Input") && renderer_->inspection()->session != session_,
                    "A streamed provider delta did not reach the same native preview and source inspector")) return;
        session_ = renderer_->inspection()->session;
        press(*cancel_);
        phase_ = Phase::cancelled;
    }

    void replay() {
        const auto* field = named<wxTextCtrl>(frame_, "openui:partial");
        if (!expect(status("Cancelled") && field && !field->IsEnabled() && !cancel_->IsEnabled()
                    && source_->GetValue().Contains("partial = Input"),
                    "Cancellation did not retain and disable the partial preview")) return;
        press(*restart_);
        phase_ = Phase::replaying;
    }

    void retry() {
        if (!generate_->IsEnabled()) return;
        if (!expect(status("Offline replay") && source_->GetValue().Contains("Quarterly report")
                    && !source_->GetValue().Contains("partial = Input") && renderer_->inspection()->session != session_,
                    "A cancelled stream affected the subsequent offline replay")) return;
        run(wxString::FromUTF8("complete: \"café\""), Phase::complete);
    }

    void verify_complete() {
        if (!status("Complete")) return;
        const auto* field = named<wxTextCtrl>(frame_, "openui:finishedField");
        const auto* inspection = renderer_->inspection();
        if (!expect(field && field->IsEnabled() && generate_->IsEnabled() && !cancel_->IsEnabled()
                    && inspection && !inspection->components.empty()
                    && find_item(*tree_, tree_->GetRootItem(), "Input  finishedField").IsOk()
                    && source_->GetValue().Contains(wxString::FromUTF8("Café ready"))
                    && !source_->GetValue().Contains("response.output_text"),
                    "The completed response lost text or did not finish as an interactive native preview")) return;
        run("truncated", Phase::interrupted);
    }

    void verify_interrupt() {
        if (!status("Stream interrupted")) return;
        const auto* field = named<wxTextCtrl>(frame_, "openui:unfinished");
        if (!expect(field && !field->IsEnabled() && !cancel_->IsEnabled() && generate_->IsEnabled(),
                    "A disconnected stream was accepted as a complete response")) return;
        finish(0, "Live Workbench streamed native controls, cancelled and returned to offline, and rejected an interrupted response.");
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

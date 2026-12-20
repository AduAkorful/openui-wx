#include <openui/wx/renderer_panel.hpp>

#include <wx/app.h>
#include <wx/button.h>
#include <wx/evtloop.h>
#include <wx/frame.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <wx/uiaction.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using openui::wx::ActionEvent;
using openui::wx::ActionKind;
using openui::wx::RendererOptions;
using openui::wx::RendererPanel;
using openui::wx::SessionId;
using openui::wx::ToolKind;
using openui::wx::UpdateResult;
using Clock = std::chrono::steady_clock;

constexpr std::string_view beginning = R"($name = "Ari"
root = Stack([intro, later, name, echo, actions])
intro = TextContent("Offline sample")
name = Input("name", "Your name", "text", null, $name)
echo = TextContent("Current name: " + $name)
actions = Buttons([send])
send = Button("Record name", @ToAssistant("Record name", {name: $name}))
)";
constexpr std::string_view first_tail = "later = TextContent(\"Arrived later: caf\xc3";
constexpr std::string_view last_tail = "\xa9\")\n";
constexpr std::array chunks{beginning, first_tail, last_tail};

template <typename Predicate>
wxWindow* shown_child(wxWindow& parent, Predicate matches) {
    for (auto* child : parent.GetChildren()) {
        if (!child->IsShown()) continue;
        if (matches(*child)) return child;
        if (auto* found = shown_child(*child, matches)) return found;
    }
    return nullptr;
}

template <typename Control>
Control* control(RendererPanel& panel, const wxString& statement) {
    const auto name = "openui:" + statement;
    return wxDynamicCast(shown_child(panel, [&name](wxWindow& window) { return window.GetName() == name; }), Control);
}

void describe(wxWindow& window, std::vector<wxString>& out);

void describe(wxSizer& sizer, std::vector<wxString>& out) {
    for (const auto* item : sizer.GetChildren()) {
        if (auto* window = item->GetWindow(); window && window->IsShown()) {
            describe(*window, out);
        } else if (auto* nested = item->GetSizer()) {
            describe(*nested, out);
        }
    }
}

void describe(wxWindow& window, std::vector<wxString>& out) {
    if (const auto* label = wxDynamicCast(&window, wxStaticText)) {
        out.push_back("label:" + label->GetLabelText());
    } else if (const auto* input = wxDynamicCast(&window, wxTextCtrl)) {
        out.push_back("input:" + input->GetValue());
    } else if (const auto* button = wxDynamicCast(&window, wxButton)) {
        out.push_back("button:" + button->GetLabelText());
    } else if (auto* sizer = window.GetSizer()) {
        out.push_back("[");
        describe(*sizer, out);
        out.push_back("]");
    }
}

std::vector<wxString> describe(RendererPanel& panel) {
    std::vector<wxString> result;
    describe(panel, result);
    return result;
}

class HostFrame final : public wxFrame {
public:
    explicit HostFrame(bool verify)
        : wxFrame(nullptr, wxID_ANY, "OpenUI WX — Offline streaming demo", wxDefaultPosition, wxSize(620, 460)),
          verify_(verify),
          timer_(this) {
        auto* layout = new wxBoxSizer(wxVERTICAL);
        auto* heading = new wxStaticText(this, wxID_ANY, "Offline replay");
        heading->SetFont(heading->GetFont().Bold());
        layout->Add(heading, 0, wxALL, FromDIP(12));
        panel_ = new RendererPanel(this);
        layout->Add(panel_, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));
        status_ = new wxStaticText(this, wxID_ANY, "Loading the first chunk…");
        layout->Add(status_, 0, wxEXPAND | wxALL, FromDIP(12));
        SetSizer(layout);

        panel_->set_action_handler([this](const ActionEvent& event) {
            action_ = event;
            ++action_count_;
            status_->SetLabelText("Host received: " + wxString::FromUTF8(event.message) + " "
                                  + wxString::FromUTF8(event.context_json));
            Layout();
        });
        Bind(wxEVT_TIMER, &HostFrame::tick, this, timer_.GetId());
    }

    void start() {
        session_ = panel_->begin_stream();
        if (!session_) {
            end(false, "could not start the renderer session");
            return;
        }
        deadline_ = Clock::now() + std::chrono::seconds(8);
        timer_.Start(verify_ ? 20 : 850);
    }

private:
    enum class Phase { first, focused, typed, typed_again, clicked };
    Phase phase_ = Phase::first;

    void end(bool passed, const char* detail) {
        timer_.Stop();
        if (verify_) {
            std::ostream& output = passed ? std::cout : std::cerr;
            output << detail << '\n';
            for (const auto& diagnostic : panel_->diagnostics()) {
                output << "  " << diagnostic.code << ' ' << diagnostic.statement << '\n';
            }
            wxTheApp->GetMainLoop()->Exit(passed ? 0 : 1);
            Close();
        } else {
            status_->SetLabelText(wxString::FromUTF8(detail));
        }
    }

    bool expect(bool ok, const char* detail) {
        if (!ok) end(false, detail);
        return ok;
    }

    void advance(Phase phase) {
        phase_ = phase;
        deadline_ = Clock::now() + std::chrono::seconds(8);
    }

    void tick(wxTimerEvent&) {
        if (!verify_) {
            replay();
            return;
        }
        if (!expect(Clock::now() <= deadline_, waiting_for())) return;
        switch (phase_) {
        case Phase::first: verify_first_chunk(); break;
        case Phase::focused:
            if (wxWindow::FindFocus() == input_) {
                input_->SetInsertionPoint(1);
                if (!expect(simulator_.Text("x"), "could not send native key x")) return;
                advance(Phase::typed);
            }
            break;
        case Phase::typed:
            if (input_->GetValue() == "Axri") verify_late_prefix();
            break;
        case Phase::typed_again:
            if (input_->GetValue() == "Axyri") verify_final_chunk();
            break;
        case Phase::clicked:
            if (action_) verify_action_and_batch();
            break;
        }
    }

    const char* waiting_for() const {
        switch (phase_) {
        case Phase::first: return "timed out waiting for the first stream chunk";
        case Phase::focused: return "native input did not receive focus";
        case Phase::typed: return "native key x did not edit the input";
        case Phase::typed_again: return "native key y did not edit the input";
        case Phase::clicked: return "native button did not dispatch a host action";
        }
        return "offline replay timed out";
    }

    void replay() {
        if (next_chunk_ < chunks.size()) {
            if (!expect(panel_->append_chunk(session_, chunks[next_chunk_]) == UpdateResult::applied,
                        "Offline replay could not append a chunk."))
                return;
            ++next_chunk_;
            status_->SetLabelText(wxString::Format("Offline replay · %zu of %zu chunks", next_chunk_, chunks.size()));
            return;
        }
        if (!expect(panel_->finish_stream(session_) == UpdateResult::applied, "Offline replay failed to finish."))
            return;
        end(true, "Offline replay complete. Edit the name and activate Record name.");
    }

    void verify_first_chunk() {
        auto worker_result = UpdateResult::applied;
        std::thread worker(
            [this, &worker_result] { worker_result = panel_->append_chunk(session_, "ignored worker input"); });
        worker.join();
        if (!expect(worker_result == UpdateResult::wrong_thread, "a worker thread was allowed to mutate the panel"))
            return;
        if (!expect(panel_->append_chunk(session_, beginning) == UpdateResult::applied, "first chunk was rejected"))
            return;
        input_ = control<wxTextCtrl>(*panel_, "name");
        auto* intro = control<wxWindow>(*panel_, "intro");
        if (!expect(input_ && input_->IsShownOnScreen() && intro && intro->IsShownOnScreen()
                        && input_->GetValue() == "Ari" && !control<wxWindow>(*panel_, "later"),
                    "first chunk did not render visible controls and leave its forward reference pending"))
            return;
        input_->SetFocus();
        advance(Phase::focused);
    }

    bool same_focused_input(long caret) {
        return control<wxTextCtrl>(*panel_, "name") == input_ && wxWindow::FindFocus() == input_
            && input_->GetInsertionPoint() == caret;
    }

    void verify_late_prefix() {
        auto* echo = control<wxWindow>(*panel_, "echo");
        if (!expect(echo && echo->GetLabel() == "Current name: Axri",
                    "the first native edit did not update reactive content"))
            return;
        if (!expect(panel_->append_chunk(session_, first_tail) == UpdateResult::applied,
                    "split UTF-8 prefix was rejected"))
            return;
        auto* later = control<wxWindow>(*panel_, "later");
        if (!expect(later && later->GetLabel() == "Arrived later: caf"
                        && later->GetPosition().y < input_->GetPosition().y && same_focused_input(2),
                    "resolving the forward reference did not preserve widget identity, focus and caret"))
            return;
        if (!expect(simulator_.Text("y"), "could not send native key y while streaming")) return;
        advance(Phase::typed_again);
    }

    void verify_final_chunk() {
        if (!expect(panel_->append_chunk(session_, last_tail) == UpdateResult::applied
                        && panel_->finish_stream(session_) == UpdateResult::applied,
                    "could not finish the stream"))
            return;
        auto* later = control<wxWindow>(*panel_, "later");
        auto* echo = control<wxWindow>(*panel_, "echo");
        auto* button = control<wxButton>(*panel_, "send");
        if (!expect(later && later->GetLabel() == wxString::FromUTF8("Arrived later: caf\xc3\xa9") && echo
                        && echo->GetLabel() == "Current name: Axyri" && same_focused_input(3) && button
                        && panel_->diagnostics().empty(),
                    "final stream did not retain text, focus, caret or the split UTF-8 scalar"))
            return;
        const auto centre = button->GetClientSize() / 2;
        if (!expect(simulator_.MouseMove(button->ClientToScreen({centre.x, centre.y})) && simulator_.MouseClick(),
                    "could not send a native button click"))
            return;
        advance(Phase::clicked);
    }

    void verify_action_and_batch() {
        const bool action_matches = action_count_ == 1 && action_->kind == ActionKind::continue_conversation
            && action_->session == session_ && action_->statement == "send" && action_->message == "Record name"
            && action_->context_json == R"({"name":"Axyri"})" && action_->form_json == R"({"$name":"Axyri"})";
        if (!action_matches) {
            std::cerr << "Observed " << action_count_ << " action(s) in session " << action_->session << " from "
                      << action_->statement << ": " << action_->message << ", context=" << action_->context_json
                      << ", state=" << action_->form_json << '\n';
            end(false, "host did not receive exactly one typed action with current state and context");
            return;
        }

        auto* batch = new RendererPanel(this);
        batch->Hide();
        const auto batch_session = batch->begin_stream();
        const auto source = std::string(beginning) + std::string(first_tail) + std::string(last_tail);
        if (!expect(batch_session && batch->replace_document(batch_session, source) == UpdateResult::applied
                        && batch->diagnostics().empty(),
                    "independent batch parse failed"))
            return;
        auto* batch_input = control<wxTextCtrl>(*batch, "name");
        if (!expect(batch_input && batch_input->GetValue() == "Ari",
                    "an independent panel inherited state from the first session"))
            return;
        batch_input->SetValue("Axyri");
        if (!expect(describe(*batch) == describe(*panel_), "streamed and batch widget trees differ for the same state"))
            return;

        const auto cancelled = batch->begin_stream();
        if (!expect(batch->append_chunk(cancelled, beginning) == UpdateResult::applied
                        && batch->cancel_stream(cancelled) == UpdateResult::applied,
                    "second stream could not be cancelled"))
            return;
        const auto snapshot = describe(*batch);
        const auto* disabled_input = control<wxTextCtrl>(*batch, "name");
        if (!expect(disabled_input && !disabled_input->IsEnabled()
                        && batch->append_chunk(cancelled, first_tail) == UpdateResult::closed
                        && batch->finish_stream(cancelled) == UpdateResult::closed && snapshot == describe(*batch),
                    "a cancelled stream accepted input or changed its snapshot"))
            return;
        const auto fresh = batch->begin_stream();
        if (!expect(fresh && batch->append_chunk(cancelled, beginning) == UpdateResult::stale_session
                        && batch->append_chunk(fresh, "\xc3") == UpdateResult::applied
                        && batch->finish_stream(fresh) == UpdateResult::truncated_utf8,
                    "stale session or truncated UTF-8 was accepted"))
            return;
        const auto recovered = batch->begin_stream();
        if (!expect(recovered && batch->replace_document(recovered, source) == UpdateResult::applied,
                    "a new session could not recover from a malformed stream"))
            return;

        if (!verify_unicode_splits(*batch)) return;
        if (!verify_button_cleanup(*batch)) return;
        if (!verify_tools_and_edits()) return;

        end(true,
            "Passed offline replay, native input and actions, batch parity, cancellation, tool lifecycle and live "
            "edits.");
    }

    bool verify_unicode_splits(RendererPanel& panel) {
        constexpr std::u8string_view text = u8"café · 漢字 · é · 👩🏽‍💻 · שלום";
        const std::string_view utf8(reinterpret_cast<const char*>(text.data()), text.size());
        const std::string source = "root = Stack([label])\nlabel = TextContent(\"" + std::string(utf8) + "\")\n";
        const auto batch = panel.begin_stream();
        if (!expect(panel.replace_document(batch, source) == UpdateResult::applied && panel.diagnostics().empty(),
                    "the Unicode batch baseline failed"))
            return false;
        const auto expected = describe(panel);
        const wxString label = "label:" + wxString::FromUTF8(utf8.data(), utf8.size());
        if (!expect(std::find(expected.begin(), expected.end(), label) != expected.end(),
                    "the Unicode batch baseline changed the original label"))
            return false;

        for (std::size_t cut = 1; cut < source.size(); ++cut) {
            const std::string_view bytes(source);
            const auto stream = panel.begin_stream();
            if (!expect(panel.append_chunk(stream, bytes.substr(0, cut)) == UpdateResult::applied
                            && panel.append_chunk(stream, bytes.substr(cut)) == UpdateResult::applied
                            && panel.finish_stream(stream) == UpdateResult::applied && panel.diagnostics().empty()
                            && describe(panel) == expected,
                        ("streamed Unicode differed from batch at byte " + std::to_string(cut)).c_str()))
                return false;
        }

        const auto stream = panel.begin_stream();
        for (const char byte : source) {
            if (!expect(panel.append_chunk(stream, std::string_view(&byte, 1)) == UpdateResult::applied,
                        "a one-byte Unicode chunk failed"))
                return false;
        }
        if (!expect(panel.finish_stream(stream) == UpdateResult::applied && panel.diagnostics().empty()
                        && describe(panel) == expected,
                    "the one-byte stream differed from the Unicode batch"))
            return false;
        std::cout << "Passed " << source.size() << " Unicode chunk schedules against batch.\n";
        return true;
    }

    bool verify_button_cleanup(RendererPanel& batch) {
        const auto session = batch.begin_stream();
        constexpr auto source = R"($shown = true
root = Stack([$shown ? dismiss : null])
dismiss = Button("Dismiss", Action([@Set($shown, false), @ToAssistant("Dismissed")]))
)";
        if (!expect(session && batch.replace_document(session, source) == UpdateResult::applied,
                    "could not render the self-removing button"))
            return false;
        const auto dismiss_button = [&batch] {
            return shown_child(batch, [](wxWindow& window) {
                const auto* button = wxDynamicCast(&window, wxButton);
                return button && button->GetLabelText() == "Dismiss";
            });
        };
        auto* button = dismiss_button();
        if (!expect(button, "self-removing button was missing")) return false;

        std::optional<ActionEvent> action;
        batch.set_action_handler([&action](const ActionEvent& event) { action = event; });
        wxCommandEvent click(wxEVT_BUTTON, button->GetId());
        click.SetEventObject(button);
        button->GetEventHandler()->ProcessEvent(click);
        batch.set_action_handler({});
        return expect(action && !action->component.empty() && action->message == "Dismissed" && !dismiss_button(),
                      "a self-removing button lost its action or remained visible");
    }

    bool verify_tools_and_edits() {
        RendererOptions options;
        options.allowed_tools = {{"lookup", ToolKind::query}, {"save", ToolKind::mutation}};
        auto* panel = new RendererPanel(this, options);
        panel->Hide();
        const auto session = panel->begin_stream();
        constexpr auto source = R"($term = "A"
root = Stack([field, label, submit])
field = Input("term", "Term", "text", null, $term)
lookup = Query("lookup", {term: $term}, {name: "Waiting"})
save = Mutation("save", {term: $term})
label = TextContent(lookup.name)
submit = Button("Save", Action([@Run(save), @ToAssistant("Saved")]))
)";
        if (!expect(panel->append_chunk(session, source) == UpdateResult::applied && panel->poll_tools(session).empty()
                        && panel->finish_stream(session) == UpdateResult::applied,
                    "the host received a query while streaming or could not finish"))
            return false;
        auto requests = panel->poll_tools(session);
        if (!expect(requests.size() == 1 && requests[0].kind == ToolKind::query
                        && requests[0].arguments_json == R"({"term":"A"})",
                    "the initial offline query request was incorrect"))
            return false;
        const auto old_query = requests[0].id;
        auto* input = control<wxTextCtrl>(*panel, "field");
        auto* button = control<wxButton>(*panel, "submit");
        if (!expect(input && button, "tool example controls were missing")) return false;
        input->SetValue("B");
        requests = panel->poll_tools(session);
        if (!expect(requests.size() == 1 && requests[0].id != old_query
                        && requests[0].arguments_json == R"({"term":"B"})"
                        && panel->complete_tool(session, old_query, true, R"({"name":"Stale"})")
                            == UpdateResult::tool_rejected
                        && panel->complete_tool(session, requests[0].id, true, R"({"name":"Found B"})")
                            == UpdateResult::applied,
                    "a stale reply was applied or the current reply was rejected"))
            return false;
        auto* label = control<wxWindow>(*panel, "label");
        if (!expect(label && label->GetLabel() == "Found B", "the query result did not update the label")) return false;

        std::optional<ActionEvent> saved;
        panel->set_action_handler([&saved](const ActionEvent& event) { saved = event; });
        wxCommandEvent activation(wxEVT_BUTTON, button->GetId());
        activation.SetEventObject(button);
        button->GetEventHandler()->ProcessEvent(activation);
        requests = panel->poll_tools(session);
        if (!expect(requests.size() == 1 && requests[0].kind == ToolKind::mutation && !requests[0].confirmed,
                    "a button did not produce a pending mutation"))
            return false;
        const auto mutation = requests[0].id;
        if (!expect(panel->complete_tool(session, mutation, true, "{}") == UpdateResult::tool_rejected && !saved
                        && panel->confirm_mutation(session, mutation, true) == UpdateResult::applied
                        && panel->complete_tool(session, mutation, true, "{}") == UpdateResult::applied && saved
                        && saved->message == "Saved" && saved->statement == "submit",
                    "mutation confirmation or suspended-action origin was lost"))
            return false;
        panel->set_action_handler({});

        constexpr auto patch = R"($term = "Changed default"
label = TextContent("Edited: " + lookup.name)
)";
        if (!expect(panel->apply_edit(session, patch) == UpdateResult::applied
                        && control<wxTextCtrl>(*panel, "field") == input && input->GetValue() == "B"
                        && label->GetLabel() == "Edited: Found B",
                    "an edit lost the native input, dirty value, or completed query"))
            return false;
        return expect(panel->cancel_stream(session) == UpdateResult::applied && panel->poll_tools(session).empty(),
                      "finished session did not close its tool lifecycle");
    }

    bool verify_;
    wxTimer timer_;
    wxUIActionSimulator simulator_;
    RendererPanel* panel_ = nullptr;
    wxTextCtrl* input_ = nullptr;
    wxStaticText* status_ = nullptr;
    std::optional<ActionEvent> action_;
    std::size_t action_count_ = 0;
    std::size_t next_chunk_ = 0;
    SessionId session_ = 0;
    Clock::time_point deadline_;
};

} // namespace

class HostApp final : public wxApp {
public:
    bool OnInit() override {
        const bool verify = argc == 2 && wxString(argv[1]) == "--verify";
        auto* frame = new HostFrame(verify);
        frame->Show();
        frame->Raise();
        frame->CallAfter([frame] { frame->start(); });
        return true;
    }
};

wxIMPLEMENT_APP(HostApp);

#include "openui/wx/renderer_panel.hpp"

#ifdef OPENUIWX_WORKBENCH_OPENAI
#include "openai_provider.hpp"
#endif

#include <wx/app.h>
#include <wx/button.h>
#include <wx/frame.h>
#include <wx/notebook.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <wx/treectrl.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#ifdef OPENUIWX_WORKBENCH_VERIFY
void verify_workbench(wxFrame& frame);
#endif
#if defined(OPENUIWX_WORKBENCH_VERIFY) && defined(OPENUIWX_WORKBENCH_OPENAI)
void verify_live_workbench(wxFrame& frame);
#endif

namespace {

using openui::wx::ComponentInspection;
using openui::wx::RendererPanel;
using openui::wx::SessionId;
using openui::wx::UpdateResult;

constexpr std::array<std::string_view, 4> chunks{
    R"(root = Stack([heading, banner, report, chart])
heading = InlineHeader("Quarterly report", "Keep editing the name while the remaining chunks arrive.")
report = Form("report", Buttons([send]), [nameControl])
nameControl = FormControl("Name", nameField)
nameField = Input("name", "Type a name", "text", {required: true})
send = Button("Submit report", @ToAssistant("Report submitted"))
)",
    R"(banner = Callout("info", "Summary ready", "This component arrived above the form.")
)",
    R"(chart = BarChart(["Jan", "Feb", "Mar"], [sales], "grouped", "Month", "Orders", 160)
)",
    R"(sales = Series("Orders", [14, 22, 18])
)",
};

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

#ifdef OPENUIWX_WORKBENCH_OPENAI
using openui::workbench::ProviderResult;
using openui::workbench::ProviderStatus;

std::string provider_model() {
    const auto* model = std::getenv("OPENAI_MODEL");
    return model && *model ? model : "gpt-5.4-mini";
}

std::string provider_key() {
    const auto* key = std::getenv("OPENAI_API_KEY");
    if (!key) return {};
    std::string result(key);
    if (result.size() > 4096 || !std::all_of(result.begin(), result.end(), [](unsigned char byte) {
            return byte > 32 && byte < 127;
        })) return {};
    return result;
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

class Workbench final : public wxFrame {
public:
    explicit Workbench(int chunk_interval, [[maybe_unused]] unsigned test_port)
        : wxFrame(nullptr, wxID_ANY, "OpenUI WX Workbench"), playback_(this), inspector_timer_(this),
          chunk_interval_(chunk_interval) {
        SetSize(FromDIP(wxSize(1050, 740)));
        SetMinClientSize(FromDIP(wxSize(720, 510)));
        CreateStatusBar();

#ifdef OPENUIWX_WORKBENCH_OPENAI
        test_port_ = test_port;
        key_ = test_port_ ? "workbench-test-key" : provider_key();
        model_ = test_port_ ? "workbench-test-model" : provider_model();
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
        controls->Add(restart);
        layout->Add(controls, 0, wxEXPAND | wxALL, FromDIP(10));
#ifdef OPENUIWX_WORKBENCH_OPENAI
        add_generation_controls(*surface, *layout);
#endif

        auto* splitter = new wxSplitterWindow(surface, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
        splitter->SetSashGravity(0.55);
        splitter->SetMinimumPaneSize(FromDIP(250));
        auto* preview = new wxPanel(splitter);
        auto* preview_layout = new wxBoxSizer(wxVERTICAL);
        preview_layout->Add(new wxStaticText(preview, wxID_ANY, "Native preview"), 0, wxALL, FromDIP(8));
        renderer_ = new RendererPanel(preview, {}, openui::wx::InspectionMode::enabled);
        renderer_->SetName("native-preview");
        preview_layout->Add(renderer_, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(8));
        preview->SetSizer(preview_layout);
        renderer_->set_action_handler([this](const openui::wx::ActionEvent& event) {
            // Preview actions stay in this host and do not send provider requests.
            SetStatusText(mode_->GetLabel() + display(" · Preview action · ") + display(event.message));
        });

        auto* tabs = new wxNotebook(splitter, wxID_ANY);
        tabs->SetName("inspectors");
        make_inspectors(*tabs);
        splitter->SplitVertically(preview, tabs, FromDIP(530));
        layout->Add(splitter, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
        surface->SetSizer(layout);
        auto* frame_layout = new wxBoxSizer(wxVERTICAL);
        frame_layout->Add(surface, 1, wxEXPAND);
        SetSizer(frame_layout);

        play_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggle_playback(); });
        step_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { advance(); });
        restart->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { restart_replay(false); });
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { advance(); }, playback_.GetId());
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
#ifdef OPENUIWX_WORKBENCH_OPENAI
            poll_generation();
#endif
            refresh_inspectors();
        }, inspector_timer_.GetId());
    }

    void restart_replay(bool autoplay) {
#ifdef OPENUIWX_WORKBENCH_OPENAI
        cancel_generation();
        live_mode_ = false;
#endif
        mode_->SetLabel("Offline replay");
        playback_.Stop();
        next_chunk_ = 0;
        received_.clear();
        finished_ = false;
        failed_ = false;
        session_ = renderer_->begin_stream();
        if (session_) {
            advance();
            if (autoplay && !failed_ && !finished_) playback_.Start(chunk_interval_);
        } else {
            failed_ = true;
        }
        update_status();
        show_source();
        refresh_inspectors();
        inspector_timer_.Start(125);
    }

private:
#ifdef OPENUIWX_WORKBENCH_OPENAI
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
        row->Add(prompt_, 1, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP(6));
        row->Add(generate_, 0, wxRIGHT, FromDIP(6));
        row->Add(cancel_);
        layout.Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
        const auto provider_hint = key_.empty() ? wxString("Set OPENAI_API_KEY before launching to enable live generation.")
                                                : "Provider: OpenAI / " + display(model_);
        layout.Add(new wxStaticText(&surface, wxID_ANY, provider_hint), 0, wxLEFT | wxBOTTOM, FromDIP(10));
        prompt_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { start_generation(); });
        generate_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { start_generation(); });
        cancel_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { cancel_generation(); });
        update_generation_controls();
    }

    void update_generation_controls() {
        generate_->Enable(!key_.empty() && !provider_.busy());
        cancel_->Enable(live_session_ != 0);
    }

    void set_live_status(const wxString& message) {
        SetStatusText(display("Live generation · ") + message);
        update_generation_controls();
    }

    void start_generation() {
        if (key_.empty() || provider_.busy()) return;
        auto typed = prompt_->GetValue();
        typed.Trim(true).Trim(false);
        const auto prompt = typed.utf8_string();
        if (prompt.empty() || prompt.size() > 16 * 1024) {
            SetStatusText("Enter a prompt of up to 16 KiB.");
            return;
        }
        if (!provider_.start(key_, model_, prompt, test_port_)) {
            SetStatusText("Could not start the OpenAI connection.");
            return;
        }

        playback_.Stop();
        live_mode_ = true;
        mode_->SetLabel("Live generation");
        play_->Enable(false);
        step_->Enable(false);
        received_.clear();
        session_ = renderer_->begin_stream();
        live_session_ = session_;
        show_source();
        refresh_inspectors();
        if (live_session_) {
            set_live_status("Waiting for OpenAI");
        } else {
            provider_.cancel();
            set_live_status("Could not start the renderer");
        }
    }

    void cancel_generation() {
        if (!live_session_) return;
        provider_.cancel();
        static_cast<void>(renderer_->cancel_stream(live_session_));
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
            const bool first_chunk = received_.empty();
            if (!append_source(batch.text)) {
                provider_.cancel();
                live_session_ = 0;
                set_live_status("Renderer rejected the response");
                return;
            }
            if (first_chunk) set_live_status("Streaming from OpenAI");
        }

        if (!batch.result) return;
        live_session_ = 0;
        if (batch.result->status == ProviderStatus::complete) {
            const auto result = renderer_->finish_stream(session_);
            const auto* inspection = renderer_->inspection();
            if (result != UpdateResult::applied) set_live_status("Renderer could not finish the response");
            else if (!inspection || inspection->components.empty()) set_live_status("Response complete. No UI rendered.");
            else if (!renderer_->diagnostics().empty()) set_live_status("Response complete. See source diagnostics.");
            else set_live_status("Complete");
        } else {
            static_cast<void>(renderer_->cancel_stream(session_));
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

    void toggle_playback() {
#ifdef OPENUIWX_WORKBENCH_OPENAI
        if (live_mode_) return;
#endif
        if (finished_ || failed_) return;
        if (playback_.IsRunning()) playback_.Stop();
        else playback_.Start(chunk_interval_);
        update_status();
    }

    void advance() {
#ifdef OPENUIWX_WORKBENCH_OPENAI
        if (live_mode_) return;
#endif
        if (finished_ || failed_ || !session_) return;
        const auto chunk = chunks[next_chunk_];
        if (append_source(chunk)) {
            ++next_chunk_;
            if (next_chunk_ == chunks.size()) {
                finished_ = renderer_->finish_stream(session_) == UpdateResult::applied;
                failed_ = !finished_;
            }
        } else {
            failed_ = true;
        }
        if (finished_ || failed_) playback_.Stop();
        update_status();
        refresh_inspectors();
    }

    bool append_source(std::string_view chunk) {
        if (renderer_->append_chunk(session_, chunk) != UpdateResult::applied) return false;
        received_.append(chunk);
        show_source();
        return true;
    }

    void update_status() {
        const bool playing = playback_.IsRunning();
        play_->SetLabel(playing ? "Pause" : "Play");
        const bool can_advance = session_ && !finished_ && !failed_;
        play_->Enable(can_advance);
        step_->Enable(can_advance && !playing);
        const auto status = failed_ ? "Failed" : finished_ ? "Complete" : playing ? "Playing" : "Paused";
        const auto progress = wxString::Format("%zu/%zu chunks", next_chunk_, chunks.size());
        SetStatusText(display("Offline replay · ") + wxString::FromAscii(status) + display(" · ") + progress);
    }

    void show_source() {
        std::ostringstream numbered;
        std::istringstream source(received_);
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

#ifdef OPENUIWX_WORKBENCH_OPENAI
    openui::workbench::OpenAIProvider provider_;
    wxTextCtrl* prompt_ = nullptr;
    wxButton* generate_ = nullptr;
    wxButton* cancel_ = nullptr;
    std::string key_;
    std::string model_;
    SessionId live_session_ = 0;
    unsigned test_port_ = 0;
    bool live_mode_ = false;
#endif
    RendererPanel* renderer_ = nullptr;
    wxStaticText* mode_ = nullptr;
    wxButton* play_ = nullptr;
    wxButton* step_ = nullptr;
    wxTextCtrl* source_ = nullptr;
    wxTextCtrl* diagnostics_ = nullptr;
    wxTreeCtrl* tree_ = nullptr;
    wxTextCtrl* details_ = nullptr;
    wxTextCtrl* state_ = nullptr;
    wxTimer playback_;
    wxTimer inspector_timer_;
    int chunk_interval_;
    SessionId session_ = 0;
    SessionId inspected_session_ = 0;
    std::uint64_t inspected_revision_ = 0;
    std::size_t next_chunk_ = 0;
    bool finished_ = false;
    bool failed_ = false;
    std::string received_;
    std::vector<ComponentInspection> tree_components_;
    std::vector<wxTreeItemId> tree_items_;
};

} // namespace

class WorkbenchApp final : public wxApp {
public:
    bool OnInit() override {
#ifdef OPENUIWX_WORKBENCH_VERIFY
        const bool verify = argc == 2 && wxString(argv[1]) == "--verify";
#else
        bool verify = false;
#endif
        unsigned port = 0;
#if defined(OPENUIWX_WORKBENCH_VERIFY) && defined(OPENUIWX_WORKBENCH_OPENAI)
        if (argc == 3 && wxString(argv[1]) == "--verify-live") {
            unsigned long parsed = 0;
            if (!wxString(argv[2]).ToULong(&parsed) || parsed == 0 || parsed > 65535) return false;
            port = static_cast<unsigned>(parsed);
        }
#endif
        auto* frame = new Workbench(verify ? 450 : 3000, port);
        frame->Show();
        frame->CallAfter([frame, verify, port] {
            frame->restart_replay(!verify && !port);
#ifdef OPENUIWX_WORKBENCH_VERIFY
            if (verify) verify_workbench(*frame);
#endif
#if defined(OPENUIWX_WORKBENCH_VERIFY) && defined(OPENUIWX_WORKBENCH_OPENAI)
            if (port) verify_live_workbench(*frame);
#endif
        });
        return true;
    }
};

wxIMPLEMENT_APP(WorkbenchApp);

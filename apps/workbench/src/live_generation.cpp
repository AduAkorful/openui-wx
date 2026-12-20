// Live generation controls for OpenAI, OpenRouter and local OpenAI-compatible providers.
#include "workbench_frame.hpp"

namespace openui::workbench {

void Workbench::add_generation_controls(wxPanel& surface, wxBoxSizer& layout) {
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    prompt_ = new wxTextCtrl(&surface, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER,
                             wxDefaultValidator, "live-prompt");
    prompt_->SetHint("Describe the interface to generate");
    prompt_->SetMaxLength(4096);
    generate_ = new wxButton(&surface, wxID_ANY, "Generate live", wxDefaultPosition, wxDefaultSize, 0,
                             wxDefaultValidator, "live-generate");
    cancel_ = new wxButton(&surface, wxID_ANY, "Cancel generation", wxDefaultPosition, wxDefaultSize, 0,
                           wxDefaultValidator, "live-cancel");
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

void Workbench::update_generation_controls() {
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

const ProviderSettings& Workbench::selected_provider() const {
    return provider_settings[provider_choice_->GetSelection()];
}

void Workbench::set_live_status(const wxString& message) {
    SetStatusText(display("Live generation · ") + message);
    update_generation_controls();
}

void Workbench::start_generation() {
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

void Workbench::cancel_generation() {
    if (!live_session_) return;
    provider_.cancel();
    update_stream(TraceKind::cancel);
    live_session_ = 0;
    set_live_status("Cancelled");
}

void Workbench::poll_generation() {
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
        if (result != UpdateResult::applied)
            set_live_status("Renderer could not finish the response");
        else if (!inspection || inspection->components.empty())
            set_live_status("Response complete. No UI rendered.");
        else if (!renderer_->diagnostics().empty())
            set_live_status("Response complete. See source diagnostics.");
        else
            set_live_status("Complete");
    } else {
        update_stream(TraceKind::cancel);
        set_live_status(result_message(*batch.result));
    }
}

} // namespace openui::workbench

// Workbench window construction and switching between replay, local and live preview.
#include "workbench_frame.hpp"

namespace openui::workbench {

Workbench::Workbench(int chunk_interval, [[maybe_unused]] unsigned test_port)
    : wxFrame(nullptr, wxID_ANY, "OpenUI WX Workbench"),
      playback_(this),
      inspector_timer_(this),
      trace_timer_(this),
      replay_interval_(chunk_interval) {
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
    controls->Add(mode_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    play_ =
        new wxButton(surface, wxID_ANY, "Play", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator, "replay-play");
    step_ =
        new wxButton(surface, wxID_ANY, "Step", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator, "replay-step");
    auto* restart = new wxButton(surface, wxID_ANY, "Restart replay", wxDefaultPosition, wxDefaultSize, 0,
                                 wxDefaultValidator, "replay-restart");
    controls->Add(play_, 0, wxRIGHT, FromDIP(6));
    controls->Add(step_, 0, wxRIGHT, FromDIP(6));
    stop_ = new wxButton(surface, wxID_ANY, "Stop local stream", wxDefaultPosition, wxDefaultSize, 0,
                         wxDefaultValidator, "local-stop");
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
    // Links and @OpenUrl reach the handler below, which asks before opening anything.
    options.allowed_actions = {"open_url"};
    renderer_ = new RendererPanel(preview, options, openui::wx::InspectionMode::enabled);
    renderer_->SetName("native-preview");
    preview_layout->Add(renderer_, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(8));
    preview->SetSizer(preview_layout);
    renderer_->set_action_handler([this](const openui::wx::ActionEvent& event) {
        if (current_mode_ == Mode::trace) return;
        if (event.kind == openui::wx::ActionKind::open_url) {
            // The address comes from model output, so the user sees it and decides.
            const auto url = display(event.url);
            wxMessageDialog ask(this, url, display("Open this address in your browser?"),
                                wxOK | wxCANCEL | wxICON_QUESTION);
            ask.SetOKCancelLabels(display("Open in browser"), display("Cancel"));
            const bool open = ask.ShowModal() == wxID_OK;
            SetStatusText(mode_->GetLabel() + display(open ? " · Opened " : " · Did not open ") + url);
            if (open) wxLaunchDefaultBrowser(url);
            return;
        }
        // Preview actions stay in this host and do not send provider requests.
        SetStatusText(mode_->GetLabel() + display(" · Preview action · ") + display(event.message));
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
    layout->Add(splitter, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    surface->SetSizer(layout);
    auto* frame_layout = new wxBoxSizer(wxVERTICAL);
    frame_layout->Add(surface, 1, wxEXPAND);
    SetSizer(frame_layout);
    // Split once the splitter has its real width: split while it is still tiny, the sash is
    // clamped and gravity then hands the growth to the preview, crushing the inspectors.
    Layout();
    splitter->SplitVertically(preview, tabs_, FromDIP(530));

    play_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggle_playback(); });
    step_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { advance(); });
    const wxAcceleratorEntry step_key(wxACCEL_NORMAL, WXK_F6, step_->GetId());
    SetAcceleratorTable(wxAcceleratorTable(1, &step_key));
    Bind(
        wxEVT_MENU,
        [this](wxCommandEvent&) {
            if (step_->IsEnabled()) advance();
        },
        step_->GetId());
    stop_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { stop_local(); });
    restart->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { restart_replay(false); });
    Bind(
        wxEVT_TIMER,
        [this](wxTimerEvent&) {
            if (playback_.IsRunning()) advance();
        },
        playback_.GetId());
    Bind(
        wxEVT_TIMER,
        [this](wxTimerEvent&) {
#ifdef OPENUIWX_WORKBENCH_RESPONSES
            poll_generation();
#endif
            refresh_inspectors();
        },
        inspector_timer_.GetId());
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { advance_trace_seek(); }, trace_timer_.GetId());
}

void Workbench::restart_replay(bool autoplay) {
    begin_preview(Mode::replay);
    if (session_) {
        advance();
        if (autoplay && playback_state_ == Playback::ready) playback_.Start(replay_interval_);
    }
    update_playback_status();
    inspector_timer_.Start(125);
}

void Workbench::begin_preview(Mode mode) {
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

void Workbench::make_local_editor(wxNotebook& tabs) {
    auto* page = new wxPanel(&tabs);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    editor_ = new wxTextCtrl(page, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE | wxTE_DONTWRAP,
                             wxDefaultValidator, "local-source-editor");
    auto font = editor_->GetFont();
    font.SetFamily(wxFONTFAMILY_TELETYPE);
    editor_->SetFont(font);
    wxString example;
    for (const auto part : chunks) example += display(part);
    editor_->ChangeValue(example);
    editor_->SetInsertionPoint(0);
    layout->Add(editor_, 1, wxEXPAND | wxALL, FromDIP(6));

    auto* controls = new wxBoxSizer(wxHORIZONTAL);
    auto* run =
        new wxButton(page, wxID_ANY, "Run", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator, "local-run");
    auto* stream =
        new wxButton(page, wxID_ANY, "Stream", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator, "local-stream");
    chunk_bytes_ = new wxSpinCtrl(page, wxID_ANY, {}, wxDefaultPosition, FromDIP(wxSize(80, -1)), wxSP_ARROW_KEYS, 1,
                                  max_chunk_bytes, 128, "local-chunk-bytes");
    controls->Add(run, 0, wxRIGHT, FromDIP(6));
    controls->Add(stream);
    layout->Add(controls, 0, wxLEFT | wxBOTTOM, FromDIP(6));
    auto* size = new wxBoxSizer(wxHORIZONTAL);
    size->Add(new wxStaticText(page, wxID_ANY, "Bytes per chunk"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
    size->Add(chunk_bytes_, 0, wxALIGN_CENTER_VERTICAL);
    layout->Add(size, 0, wxLEFT | wxBOTTOM, FromDIP(6));
    page->SetSizer(layout);
    tabs.AddPage(page, "Local Source");
    run->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { run_local(false); });
    stream->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { run_local(true); });
}

void Workbench::run_local(bool stream) {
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

void Workbench::stop_local() {
    if (current_mode_ != Mode::local || playback_state_ != Playback::ready || !session_) return;
    playback_.Stop();
    playback_state_ =
        update_stream(TraceKind::cancel) == UpdateResult::applied ? Playback::cancelled : Playback::failed;
    update_playback_status();
    refresh_inspectors();
}

void Workbench::capture_text_position() {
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

UpdateResult Workbench::update_stream(TraceKind kind, std::string_view bytes) {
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

} // namespace openui::workbench

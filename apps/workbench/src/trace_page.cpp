// Source trace page: recording view, replay, seeking and replay differences.
#include "workbench_frame.hpp"

namespace openui::workbench {

void Workbench::check_trace_file(const wxString& path, bool verify_visible_form) {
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

void Workbench::make_trace_page(wxNotebook& tabs) {
    auto* page = new wxPanel(&tabs);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    trace_arm_ = new wxCheckBox(page, wxID_ANY, "Capture the next session");
    trace_arm_->SetName("trace-arm");
    layout->Add(trace_arm_, 0, wxALL, FromDIP(6));
    trace_input_opt_in_ = new wxCheckBox(page, wxID_ANY, "Include text edits, focus, and caret");
    layout->Add(trace_input_opt_in_, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));
    layout->Add(
        new wxStaticText(page, wxID_ANY,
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
        trace_clock_.set_speed(trace_speeds[static_cast<std::size_t>(speed)].factor, TracePlaybackClock::Clock::now());
        if (trace_clock_.running()) advance_trace_seek();
    });
    trace_previous_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (trace_position_ > 1) seek_trace(trace_position_ - 1);
    });
    trace_next_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { next_trace_event(); });
    trace_rows_->Bind(wxEVT_LISTBOX, [this](wxCommandEvent& event) {
        if (event.GetSelection() != wxNOT_FOUND) {
            if (current_mode_ == Mode::trace)
                seek_trace(static_cast<std::size_t>(event.GetSelection()) + 1);
            else
                refresh_renderer_profile();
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

void Workbench::make_trace_differences_page(wxNotebook& tabs) {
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

void Workbench::refresh_trace_difference() {
    const auto* mismatch = current_mode_ != Mode::trace                              ? nullptr
        : last_trace_difference_ && last_trace_difference_->event == trace_position_ ? &*last_trace_difference_
        : first_trace_difference_                                                    ? &*first_trace_difference_
                                                                                     : nullptr;
    trace_export_prefix_->Enable(current_mode_ == Mode::trace && first_trace_difference_.has_value());
    if (!mismatch) {
        trace_difference_event_->SetLabel(current_mode_ == Mode::trace ? "No differences through the current event."
                                                                       : "Replay a trace to inspect differences.");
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
    show_text(*trace_expected_,
              trace_comparison_side(expected.result, expected.structure, expected.details, mismatch->details,
                                    state(expected.state_fingerprint), true));
    show_text(*trace_replayed_,
              trace_comparison_side(mismatch->result, mismatch->structure, mismatch->details, expected.details,
                                    state(mismatch->state_fingerprint), mismatch->clock_set));
}

void Workbench::refresh_trace() {
    const auto& events = trace_.events();
    for (auto i = static_cast<std::size_t>(trace_rows_->GetCount()); i < events.size(); ++i) {
        const auto& event = events[i];
        trace_rows_->Append(
            wxString::Format("%zu  +%llu ms  ", i + 1, static_cast<unsigned long long>(event.elapsed_ms))
            + display(trace_name(event.kind)) + "  " + display(trace_result(event.result)));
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
        status =
            wxString::Format("Event %zu of %zu. %zu differences.", trace_position_, events.size(), trace_differences_);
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

void Workbench::replay_trace() {
    if (capturing_ || trace_.events().empty()) return;
    reset_trace_renderer();
    seek_trace(1);
}

void Workbench::reset_trace_renderer() {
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

void Workbench::next_trace_event() { seek_trace(trace_position_ + 1); }

void Workbench::seek_trace(std::size_t boundary) {
    if (current_mode_ != Mode::trace || !session_ || boundary == 0 || boundary > trace_.events().size()) return;
    trace_clock_.pause(TracePlaybackClock::Clock::now());
    if (boundary < trace_position_) reset_trace_renderer();
    trace_target_ = boundary;
    advance_trace_seek();
}

void Workbench::toggle_trace_playback() {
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

void Workbench::advance_trace_seek() {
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
        const auto remaining =
            trace_clock_.remaining(events[trace_position_].elapsed_ms, TracePlaybackClock::Clock::now());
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
            if (!input || input != wxWindow::FindFocus() || input->GetValue() != "Axda"
                || input->GetInsertionPoint() != 2
                || renderer_->inspection()->state_json.find("Axda") == std::string::npos || input->IsEditable() || !send
                || send->IsEnabled()) {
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

void Workbench::apply_trace_event() {
    const auto& event = trace_.events()[trace_position_];
    const auto clock_set = renderer_->set_replay_time(session_, event.elapsed_ms);
    auto result = UpdateResult::applied;
    switch (event.kind) {
    case TraceKind::begin: break;
    case TraceKind::text_edit: result = renderer_->replay_text_edit(session_, event.input_key, event.bytes); break;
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
    if (result == UpdateResult::applied && (event.kind == TraceKind::append || event.kind == TraceKind::batch)) {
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
        last_trace_difference_ =
            TraceDifference{trace_position_, result, structure, state, clock_set, structure_details_of(*renderer_)};
        if (!first_trace_difference_) first_trace_difference_ = last_trace_difference_;
    }
}

} // namespace openui::workbench

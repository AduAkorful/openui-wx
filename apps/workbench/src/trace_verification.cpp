// Built-in trace verification used by the Workbench test suite.
#include "workbench_frame.hpp"

namespace openui::workbench {

#ifdef OPENUIWX_WORKBENCH_VERIFY

void Workbench::verify_trace_difference(const wxString& path, const wxString& prefix_path) {
    if (!load_replay_file(path) || trace_.events().size() < 2) {
        finish_workbench_verification(*this, 1);
        return;
    }
    while (trace_next_->IsEnabled()) next_trace_event();
    const bool legacy = !trace_.events()[1].details;
    const bool found_first = first_trace_difference_ && first_trace_difference_->event == 2 && last_trace_difference_
        && last_trace_difference_->event == trace_.events().size();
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
    const bool details_match = found_first && trace_position_ == 2 && tabs_->GetCurrentPage() == trace_differences_page_
        && trace_difference_event_->GetLabel().Contains("Source bytes [0, ")
        && (legacy ? trace_expected_->GetValue().Contains("Details unavailable.")
                    && trace_replayed_->GetValue().Contains("0  TextContent")
                   : trace_difference_source_->GetValue().Contains("UnknownTraceWidget")
                    && trace_expected_->GetValue().Contains("* 0  InlineHeader")
                    && trace_replayed_->GetValue().Contains("Components (0)")
                    && trace_replayed_->GetValue().Contains("* unknown-component"));
    if (!details_match) {
        std::cerr << "The difference inspector did not show the first differing event.\n";
        finish_workbench_verification(*this, 1);
        return;
    }
    if (!prefix_path.empty()) {
        if (!trace_export_prefix_->IsEnabled() || !save_failing_prefix(prefix_path, first_trace_difference_->event)
            || !trace_prefix_command_->IsShown() || !trace_prefix_command_->GetValue().Contains(" --check-trace ")) {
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
        if (unmarked.Seek(flags_offset) != flags_offset || unmarked.Write(&clear_flags, 1) != 1 || !unmarked.Close()) {
            finish_workbench_verification(*this, 1);
            return;
        }
    }
    finish_workbench_verification(*this, 0);
}

void Workbench::verify_form_capture(const wxString& path) {
    trace_arm_->SetValue(true);
    trace_input_opt_in_->SetValue(true);
    restart_replay(false);
    verify_workbench(*this, [this, path] {
        const auto& events = trace_.events();
        const bool captured_edit = std::ranges::any_of(
            events, [](const auto& event) { return event.kind == TraceKind::text_edit && event.bytes == "Axda"; });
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
        if (!captured_profile_->GetValue().Contains("Created") || !captured_profile_->GetValue().Contains("banner")
            || replayed_profile_->GetValue() != "Replay this event to measure it again.") {
            std::cerr << "The Renderer tab did not show the selected capture.\n";
            return false;
        }
        const auto summary = trace_.summary_jsonl();
        return captured_edit && captured_caret && summary.find("Axda") == std::string::npos
            && summary.find("nameField") == std::string::npos && trace_.write_replay(path);
    });
}

void Workbench::verify_trace(const wxString& replay_path) {
    const auto check = [](bool condition, const char* message) {
        if (!condition) std::cerr << message << '\n';
        return condition;
    };
    const auto exercise = [&] {
        if (!check(trace_.events().empty(), "Trace capture was active at startup.")) return false;

        constexpr std::string_view source = "$heading = \"trace-source-canary-é\"\n"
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
        const bool rendered_canary =
            snapshot
            && std::any_of(snapshot->components.begin(), snapshot->components.end(), [](const auto& component) {
                   return component.display_text.find("trace-source-canary-é") != std::string::npos;
               });
        if (!check(playback_state_ == Playback::complete && !trace_arm_->GetValue()
                       && trace_.events().size() == source.size() + 2 && rendered_canary
                       && final_structure.diagnostics == 0,
                   "The complete source stream did not produce a native capture."))
            return false;
        const auto summary = trace_.summary_jsonl();
        if (!check(summary.find("trace-source-canary") == std::string::npos
                       && summary.find(R"("version":1)") != std::string::npos
                       && summary.find(R"("replayable":false)") != std::string::npos
                       && summary.find(R"("kind":"stream.end")") != std::string::npos,
                   "The export leaked source or omitted required metadata."))
            return false;
        if (!replay_path.empty()
            && !check(trace_.write_replay(replay_path) && trace_.write_failing_prefix(replay_path + ".begin-prefix", 1),
                      "Could not export the complete trace or its one-event prefix."))
            return false;

        for (int run = 0; run < 2; ++run) {
            replay_trace();
            if (!check(session_ != original_session && trace_position_ == 1 && !renderer_->IsEnabled()
                           && received_->source().empty(),
                       "Replay did not start at a fresh, read-only renderer boundary."))
                return false;
            while (trace_next_->IsEnabled()) next_trace_event();
            if (!check(trace_position_ == trace_.events().size() && trace_differences_ == 0
                           && received_->source() == source && structure_of(*renderer_) == final_structure,
                       "Replay source or native structure diverged."))
                return false;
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
                   "The seek fixture did not exercise a runtime state change."))
            return false;

        const auto before_back = session_;
        wxCommandEvent previous(wxEVT_BUTTON, trace_previous_->GetId());
        trace_previous_->ProcessWindowEvent(previous);
        finish_seek();
        if (!check(session_ != before_back && trace_position_ == end - 1
                       && snapshot_at_boundary() == expected[boundaries.size() - 2],
                   "Previous event did not rebuild the right prefix."))
            return false;

        constexpr std::array<std::size_t, 6> seek_order{0, 5, 2, 4, 1, 3};
        for (const auto index : seek_order) {
            const auto before_seek = session_;
            const bool backwards = boundaries[index] < trace_position_;
            select_row(boundaries[index]);
            finish_seek();
            if (!check(trace_position_ == boundaries[index] && trace_differences_ == 0
                           && snapshot_at_boundary() == expected[index] && (session_ != before_seek) == backwards,
                       "Seeking to a timeline row did not reproduce its source, state, and structure."))
                return false;
        }

        select_row(1);
        select_row(end);
        if (!check(trace_timer_.IsRunning() && trace_position_ < end && !trace_next_->IsEnabled(),
                   "A long seek did not yield to the event loop."))
            return false;
        select_row(1);
        if (!check(!trace_timer_.IsRunning() && trace_position_ == 1 && snapshot_at_boundary() == expected[0],
                   "Retargeting a pending seek replayed the old target."))
            return false;
        select_row(end);
        restart_replay(false);
        advance_trace_seek();
        if (!check(!trace_timer_.IsRunning() && current_mode_ == Mode::replay && renderer_->IsEnabled()
                       && received_->source() == chunks.front(),
                   "Leaving trace during a seek changed the new preview."))
            return false;

        // A live timer capture gives the timed controls a real recorded gap.
        trace_arm_->SetValue(true);
        chunk_bytes_->SetValue(static_cast<int>(source.size() - 1));
        run_local(true);
        wait_until([this] { return !capturing_; }, std::chrono::seconds(2));
        if (!check(trace_.events().size() == 4 && trace_.events()[2].elapsed_ms > trace_.events()[1].elapsed_ms,
                   "The timed fixture did not capture an interval between source chunks."))
            return false;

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
                   "Play advanced during a recorded gap."))
            return false;
        press_play();
        wait_until([] { return false; }, std::chrono::milliseconds(100));
        if (!check(!trace_clock_.running() && !trace_timer_.IsRunning() && trace_position_ == 2,
                   "Pause did not hold the current event."))
            return false;
        press_play();
        select_speed(static_cast<int>(trace_speeds.size() - 1));
        finish_seek();
        if (!check(!trace_clock_.running() && trace_position_ == trace_.events().size() && received_->source() == source
                       && trace_differences_ == 0,
                   "Timed replay diverged after resume and a speed change."))
            return false;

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
                   "The playback clock lost elapsed trace time across pause or speed changes."))
            return false;

        replay_trace();
        press_play();
        restart_replay(false);
        if (!check(!trace_clock_.running() && !trace_timer_.IsRunning() && current_mode_ == Mode::replay
                       && !renderer_->set_replay_time(session_, event_ms),
                   "Switching preview modes left timed replay active."))
            return false;
        replay_trace();
        const auto replay_session = session_;
        if (!check(renderer_->set_replay_time(replay_session, 1000) && !renderer_->set_replay_time(replay_session, 999)
                       && !renderer_->set_replay_time(original_session, 1000),
                   "The renderer accepted a backwards or stale replay clock update."))
            return false;

        select_speed(normal_trace_speed);
        trace_arm_->SetValue(true);
        chunk_bytes_->SetValue(1);
        run_local(true);
        stop_local();
        if (!check(renderer_->IsEnabled() && !capturing_ && trace_.events().size() == 3
                       && trace_.events().back().kind == TraceKind::cancel,
                   "The interrupted stream did not capture cancellation."))
            return false;
        if (!replay_path.empty()
            && !check(trace_.write_replay(replay_path + ".cancel"), "Could not export the cancelled trace."))
            return false;
        replay_trace();
        while (trace_next_->IsEnabled()) next_trace_event();
        if (!check(trace_differences_ == 0 && received_->source() == source.substr(0, 1) && !renderer_->IsEnabled(),
                   "The cancelled stream did not replay."))
            return false;

        trace_arm_->SetValue(true);
        editor_->ChangeValue("root = UnknownTraceWidget()\n");
        run_local(false);
        const auto malformed_structure = structure_of(*renderer_);
        if (!check(malformed_structure.diagnostics > 0 && trace_.events().size() == 2
                       && trace_.events().back().kind == TraceKind::batch,
                   "The malformed batch did not capture a diagnostic."))
            return false;
        if (!replay_path.empty()
            && !check(trace_.write_replay(replay_path + ".malformed"), "Could not export the malformed trace."))
            return false;
        replay_trace();
        next_trace_event();
        if (!check(trace_differences_ == 0 && structure_of(*renderer_) == malformed_structure,
                   "Replay did not reproduce the malformed batch diagnostic."))
            return false;

        trace_arm_->SetValue(true);
        trace_input_opt_in_->SetValue(true);
        editor_->ChangeValue("root = Input(\"secret\", \"Password\", \"password\")\n");
        run_local(false);
        replay_trace();
        next_trace_event();
        const auto* password_snapshot = renderer_->inspection();
        if (!check(password_snapshot && !password_snapshot->components.empty(),
                   "The password fixture did not render a fallback."))
            return false;
        const auto& key = password_snapshot->components.front().key;
        if (!check(!renderer_->text_input(key)
                       && renderer_->replay_text_edit(session_, key, "password-canary") == UpdateResult::closed
                       && trace_.summary_jsonl().find("password-canary") == std::string::npos,
                   "A password field was available to the text trace."))
            return false;

        // Tab reconciliation keys include resolved values, which can come from text input.
        constexpr std::string_view private_value = "typed-profile-canary";
        trace_arm_->SetValue(true);
        begin_preview(Mode::local);
        if (!check(update_stream(TraceKind::append, R"($selected = "initial"
root = Stack([field, tabs])
field = Input("name", "Name", "text", {}, $selected)
tabs = Tabs([tab])
)") == UpdateResult::applied,
                   "Could not start the profile privacy fixture."))
            return false;
        const auto& components = renderer_->inspection()->components;
        const auto field = std::ranges::find(components, "field", &ComponentInspection::statement);
        auto* field_input = field == components.end() ? nullptr : renderer_->text_input(field->key);
        if (!check(field_input != nullptr, "The profile privacy fixture has no editable field.")) return false;
        field_input->SetValue(display(private_value));
        if (!check(update_stream(TraceKind::append, R"(tab = TabItem($selected, "Example", [TextContent("More")])
)") == UpdateResult::applied,
                   "Could not render the tab from the edited value."))
            return false;
        const auto& profiled = trace_.events().back();
        if (!check(!trace_.includes_text_input()
                       && std::ranges::any_of(renderer_->inspection()->components,
                                              [&](const auto& component) {
                                                  return component.key.find(private_value) != std::string::npos;
                                              })
                       && profiled.metrics && profiled.metrics->changes.find("TabItem tab") != std::string::npos
                       && profiled.metrics->changes.find(private_value) == std::string::npos,
                   "A profile retained a typed value from an internal reconciliation key."))
            return false;
        if (!check(update_stream(TraceKind::finish) == UpdateResult::applied,
                   "Could not finish the profile privacy fixture."))
            return false;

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
                       "Could not export the reference trace for the divergence test."))
                return false;
            // V4 header, then two source-only event headers. The begin payload is empty.
            constexpr wxFileOffset chunk_offset = 32 + 2 * (9 + 3 + 4) * 8;
            wxFile altered(path, wxFile::read_write);
            if (!check(altered.Seek(chunk_offset) == chunk_offset
                           && altered.Write(changed.data(), changed.size()) == changed.size() && altered.Close(),
                       "Could not replace the source chunk in the divergence fixture."))
                return false;

            const auto invalid_path = replay_path + ".bad-details";
            if (!check(trace_.write_replay(invalid_path), "Could not export the structural detail fixture."))
                return false;
            wxFile invalid(invalid_path, wxFile::read_write);
            const auto detail_offset = chunk_offset + static_cast<wxFileOffset>(original.size());
            if (!check(invalid.Seek(detail_offset) == detail_offset && invalid.Write("Z", 1) == 1 && invalid.Close(),
                       "Could not corrupt the recorded component detail."))
                return false;

            const auto profile_path = replay_path + ".bad-profile";
            const auto& event = trace_.events()[1];
            if (!check(event.details && event.metrics && event.metrics->changes.starts_with("Created")
                           && trace_.write_replay(profile_path),
                       "Could not export the profile validation fixture.")) {
                return false;
            }
            wxFile invalid_profile(profile_path, wxFile::read_write);
            const auto profile_offset = detail_offset + static_cast<wxFileOffset>(event.details->size());
            if (!check(invalid_profile.Seek(profile_offset) == profile_offset && invalid_profile.Write("Z", 1) == 1
                           && invalid_profile.Close(),
                       "Could not corrupt the recorded lifecycle operation."))
                return false;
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

} // namespace openui::workbench

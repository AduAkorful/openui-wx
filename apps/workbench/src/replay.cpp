// Chunked playback of the bundled report and of local source.
#include "workbench_frame.hpp"

namespace openui::workbench {

bool Workbench::can_advance() const {
    return (current_mode_ == Mode::replay || current_mode_ == Mode::local) && session_
        && playback_state_ == Playback::ready;
}

std::size_t Workbench::chunk_count() const {
    if (current_mode_ == Mode::replay) return chunks.size();
    return (local_source_.size() + local_chunk_bytes_ - 1) / local_chunk_bytes_;
}

std::string_view Workbench::current_chunk() const {
    if (current_mode_ == Mode::replay) return chunks[next_chunk_];
    return std::string_view(local_source_).substr(next_chunk_ * local_chunk_bytes_, local_chunk_bytes_);
}

void Workbench::toggle_playback() {
    if (!can_advance()) return;
    if (playback_.IsRunning())
        playback_.Stop();
    else
        playback_.Start(current_mode_ == Mode::replay ? replay_interval_ : local_chunk_interval);
    update_playback_status();
}

void Workbench::advance() {
    if (!can_advance()) return;
    const auto total = chunk_count();
    if (next_chunk_ < total) {
        if (append_source(current_chunk()))
            ++next_chunk_;
        else
            playback_state_ = Playback::failed;
    }
    if (playback_state_ == Playback::ready && next_chunk_ == total) {
        playback_state_ =
            update_stream(TraceKind::finish) == UpdateResult::applied ? Playback::complete : Playback::failed;
    }
    if (playback_state_ != Playback::ready) playback_.Stop();
    update_playback_status();
    refresh_inspectors();
}

bool Workbench::append_source(std::string_view chunk) {
    if (update_stream(TraceKind::append, chunk) != UpdateResult::applied) return false;
    received_->append(chunk);
    show_source();
    return true;
}

void Workbench::update_playback_controls() {
    const bool playing = playback_.IsRunning();
    play_->SetLabel(playing ? "Pause" : "Play");
    play_->Enable(can_advance());
    step_->Enable(can_advance() && !playing);
    stop_->Enable(can_advance() && current_mode_ == Mode::local);
}

void Workbench::update_playback_status() {
    update_playback_controls();
    wxString status;
    switch (playback_state_) {
    case Playback::ready: status = playback_.IsRunning() ? "Playing" : "Paused"; break;
    case Playback::complete:
        status = current_mode_ == Mode::local && !renderer_->diagnostics().empty() ? "Complete with diagnostics"
                                                                                   : "Complete";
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

void Workbench::show_source() {
    std::ostringstream numbered;
    std::istringstream source(std::string(received_->source()));
    std::string line;
    for (std::size_t index = 1; std::getline(source, line); ++index) {
        numbered << index << "  " << line << '\n';
    }
    show_text(*source_, display(numbered.str()));
}

} // namespace openui::workbench

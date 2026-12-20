// Session lifecycle: starting, feeding, cancelling and finishing a stream.

#include "renderer_panel_impl.hpp"

namespace openui::wx {

bool RendererPanel::Impl::register_image(std::string_view source, const wxBitmap& bitmap) {
    return wxIsMainThread() && !applying_ && generation_ == 0 && images_.add(source, bitmap);
}

SessionId RendererPanel::Impl::begin(bool replay) {
    if (!wxIsMainThread() || applying_) {
        return 0;
    }
    const ApplyGuard guard(applying_);
    replay_ = replay;
    replay_elapsed_ms_ = 0;
    clear_widgets();
    images_.clear_cache();
    diagnostics_.clear();
    inspection_.reset();
    profile_.reset();
    last_instance_ = 0;
    stream_.reset();
    runtime_.reset(create_runtime());
    active_ = false;
    if (!runtime_ || generation_ == std::numeric_limits<SessionId>::max()) {
        diagnostics_.push_back({"runtime-initialization-failed", {}});
        return 0;
    }
    if (!replay_) {
        for (const auto& permission : options_.allowed_tools) {
            if (!detail::ouwx_runtime_allow_tool(runtime_.get(), detail::view(permission.name),
                                                 permission.kind == ToolKind::mutation)) {
                runtime_failure();
                return 0;
            }
        }
        for (const auto& action : options_.allowed_actions) {
            if (!detail::ouwx_runtime_allow_action(runtime_.get(), detail::view(action))) {
                runtime_failure();
                return 0;
            }
        }
    }
    clock_start_ = std::chrono::steady_clock::now();
    stream_ = std::make_unique<Utf8Stream>(options_.source_byte_limit);
    ++generation_;
    revision_ = 0;
    delivered_ = 0;
    active_ = true;
    if (inspection_mode_ == InspectionMode::enabled) {
        inspection_ = InspectionSnapshot{generation_, revision_, {}, "{}"};
    }
    return generation_;
}

bool RendererPanel::Impl::set_replay_time(SessionId session, std::uint64_t elapsed_ms) {
    if (check_session(session) != UpdateResult::applied || !replay_ || elapsed_ms < replay_elapsed_ms_) return false;
    replay_elapsed_ms_ = elapsed_ms;
    return true;
}

void RendererPanel::Impl::set_stream_profiling(bool enabled) {
    if (!wxIsMainThread() || applying_) return;
    profiling_ = enabled;
    profile_.reset();
}

const StreamProfile* RendererPanel::Impl::stream_profile() const noexcept {
    return wxIsMainThread() && profile_ ? &*profile_ : nullptr;
}

UpdateResult RendererPanel::Impl::ingest(SessionId session, std::string_view bytes, IngestMode mode) {
    const auto gate = check_stream(session);
    if (gate == UpdateResult::wrong_thread || gate == UpdateResult::busy) return gate;
    if (profiling_) {
        profile_.emplace();
        profile_->session = session;
    }
    if (gate != UpdateResult::applied) return gate;
    const ApplyGuard guard(applying_);
    if (mode == IngestMode::batch && started_) {
        return UpdateResult::closed;
    }
    const auto status = stream_->append(bytes);
    if (status != StreamStatus::open) {
        return stream_failure(status);
    }
    if (!bytes.empty()) {
        started_ = true;
    }

    const auto source = stream_->source();
    const auto delta = source.substr(delivered_);
    if (mode == IngestMode::append && delta.empty()) {
        return UpdateResult::applied;
    }
    if (mode != IngestMode::append) {
        const auto final_status = stream_->finish();
        if (final_status != StreamStatus::finished) {
            return stream_failure(final_status);
        }
    }

    sync_clock();
    auto* profile = profile_ ? &*profile_ : nullptr;
    const auto start = profile ? ProfileClock::now() : ProfileClock::time_point{};
    const bool succeeded = detail::ouwx_runtime_ingest(runtime_.get(), detail::view(delta), mode);
    if (profile) profile->runtime_ns = elapsed_ns(start);
    if (!succeeded) return runtime_failure();
    delivered_ = source.size();
    refresh(profile);
    return UpdateResult::applied;
}

UpdateResult RendererPanel::Impl::cancel(SessionId session) {
    if (const auto gate = check_session(session); gate != UpdateResult::applied) {
        return gate;
    }
    const ApplyGuard guard(applying_);
    stream_->cancel();
    deactivate();
    return UpdateResult::applied;
}

UpdateResult RendererPanel::Impl::edit_source(SessionId session, std::string_view bytes) {
    if (const auto gate = check_finished(session); gate != UpdateResult::applied) {
        return gate;
    }
    const ApplyGuard guard(applying_);
    Utf8Stream patch(options_.source_byte_limit);
    const auto status = patch.append(bytes);
    if (status != StreamStatus::open) return result_of(status);
    const auto finished = patch.finish();
    if (finished != StreamStatus::finished) return result_of(finished);

    sync_clock();
    const auto result = detail::ouwx_runtime_edit(runtime_.get(), detail::view(patch.source()),
                                                   options_.source_byte_limit);
    if (result == 2) return UpdateResult::byte_limit;
    if (result == 3) return UpdateResult::busy;
    if (result != 1) return runtime_failure();
    refresh();
    return UpdateResult::applied;
}

const InspectionSnapshot* RendererPanel::Impl::inspection() const noexcept {
    return wxIsMainThread() && inspection_ ? &*inspection_ : nullptr;
}

void RendererPanel::Impl::set_handler(std::function<void(const ActionEvent&)> handler) {
    if (wxIsMainThread()) {
        handler_ = std::move(handler);
    }
}

detail::Session* RendererPanel::Impl::create_runtime() {
    if (replay_) return detail::ouwx_runtime_new(nullptr, 0);
    std::vector<std::vector<detail::NativePropertySpec>> properties;
    std::vector<detail::NativeComponentSpec> components;
    properties.reserve(registry_.size());
    components.reserve(registry_.size());
    for (const auto& definition : registry_) {
        if (!definition.create || !definition.update) return nullptr;
        auto& specs = properties.emplace_back();
        specs.reserve(definition.properties.size());
        for (const auto& property : definition.properties) {
            specs.push_back({detail::view(property.name), static_cast<std::uint32_t>(property.type),
                             property.required});
        }
        components.push_back({detail::view(definition.name), specs.data(), specs.size()});
    }
    return detail::ouwx_runtime_new(components.data(), components.size());
}

UpdateResult RendererPanel::Impl::check_session(SessionId session) const {
    if (!wxIsMainThread()) {
        return UpdateResult::wrong_thread;
    }
    if (applying_) {
        return UpdateResult::busy;
    }
    if (!session || session != generation_) {
        return UpdateResult::stale_session;
    }
    return active_ ? UpdateResult::applied : UpdateResult::closed;
}

UpdateResult RendererPanel::Impl::check_stream(SessionId session) const {
    const auto gate = check_session(session);
    if (gate != UpdateResult::applied) return gate;
    return stream_->status() == StreamStatus::open ? gate : UpdateResult::closed;
}

UpdateResult RendererPanel::Impl::check_finished(SessionId session) const {
    const auto gate = check_session(session);
    if (gate != UpdateResult::applied) return gate;
    return stream_->status() == StreamStatus::finished ? gate : UpdateResult::closed;
}

std::uint64_t RendererPanel::Impl::elapsed_millis() const {
    if (replay_) return replay_elapsed_ms_;
    const auto elapsed = std::chrono::steady_clock::now() - clock_start_;
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
}

void RendererPanel::Impl::sync_clock() {
    detail::ouwx_runtime_set_clock(runtime_.get(), elapsed_millis());
}

void RendererPanel::Impl::relayout() {
    panel_.InvalidateBestSize();
    panel_.Layout();
    viewport_->FitInside();
    viewport_->Layout();
    for (const auto& key : order_) {
        auto& widget = widgets_.at(key);
        if (widget.book_owner) {
            // GTK sizes a new tab page only on its next allocation; laid out before then, the page
            // squeezes its controls into its creation size and GTK reports negative allocations.
            const auto overhead = widget.book_owner->CalcSizeFromPage({0, 0});
            const wxSize area = widget.book_owner->GetSize() - overhead;
            if (area.x > 0 && area.y > 0 && widget.window->GetSize() != area) widget.window->SetSize(area);
        }
        if (widget.children) {
            if (widget.child_parent) widget.child_parent->Layout();
            widget.window->Layout();
        }
        if (widget.kind == NodeKind::modal) static_cast<detail::ModalControl*>(widget.window)->fit();
    }
    update_backdrop();
}

bool RendererPanel::Impl::still_arriving(std::string_view value) const {
    if (!stream_ || stream_->status() != StreamStatus::open) return false;
    // A reference whose statement has not arrived resolves to nothing.
    if (value.empty()) return true;
    // The parser closes an unfinished last line early, so a value it ends with may be cut short.
    const auto source = stream_->source();
    const auto line = source.substr(source.find_last_of('\n') + 1);
    return !line.empty() && line.ends_with(value);
}

void RendererPanel::Impl::schedule_relayout() {
    if (relayout_pending_) return;
    relayout_pending_ = true;
    // CallAfter is dropped with the panel, so it never runs on a destroyed document.
    panel_.CallAfter([this] {
        relayout_pending_ = false;
        if (!applying_) relayout();
    });
}

void RendererPanel::Impl::update_backdrop() {
    const bool blocked = std::any_of(widgets_.begin(), widgets_.end(), [](const auto& entry) {
        return entry.second.kind == NodeKind::modal
            && static_cast<detail::ModalControl*>(entry.second.window)->showing();
    });
    if (viewport_->IsThisEnabled() == blocked) viewport_->Enable(!blocked);
}

void RendererPanel::Impl::deactivate() {
    runtime_.reset();
    active_ = false;
    for (auto& entry : widgets_) {
        entry.second.window->Disable();
    }
}

UpdateResult RendererPanel::Impl::stream_failure(StreamStatus status) {
    diagnostics_.push_back({stream_code(status), {}});
    deactivate();
    return result_of(status);
}

UpdateResult RendererPanel::Impl::runtime_failure() {
    diagnostics_.push_back({"runtime-failure", {}});
    deactivate();
    return UpdateResult::runtime_failure;
}

} // namespace openui::wx

// User input, tool requests and action events flowing back to the runtime and host.

#include "renderer_panel_impl.hpp"

namespace openui::wx {

std::vector<ToolRequest> RendererPanel::Impl::poll(SessionId session) {
    if (check_finished(session) != UpdateResult::applied || replay_ || options_.allowed_tools.empty()) {
        return {};
    }
    const ApplyGuard guard(applying_);
    const auto tick = detail::ouwx_runtime_tool_tick(runtime_.get(), elapsed_millis());
    if (tick == 0) {
        runtime_failure();
        return {};
    }
    if (tick == 1) refresh();
    std::vector<ToolRequest> requests;
    const auto count = detail::ouwx_runtime_tool_count(runtime_.get());
    requests.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto tool = detail::ouwx_runtime_tool(runtime_.get(), i);
        requests.push_back({session, tool.id, detail::copy(tool.statement), detail::copy(tool.name),
                            detail::copy(tool.arguments), tool.mutation ? ToolKind::mutation : ToolKind::query,
                            tool.confirmed});
    }
    return requests;
}

UpdateResult RendererPanel::Impl::confirm(SessionId session, std::uint64_t id, bool approved) {
    return operate_tool(session, [this, id, approved] {
        return detail::ouwx_runtime_confirm_tool(runtime_.get(), id, approved);
    });
}

UpdateResult RendererPanel::Impl::complete(SessionId session, std::uint64_t id, bool success, std::string_view result) {
    return operate_tool(session, [this, id, success, result] {
        return detail::ouwx_runtime_complete_tool(runtime_.get(), id, success, detail::view(result));
    });
}

void RendererPanel::Impl::set_text_edit_handler(std::function<void(std::string_view, std::string_view)> handler) {
    if (wxIsMainThread()) text_edit_handler_ = std::move(handler);
}

wxTextCtrl* RendererPanel::Impl::text_input(std::string_view key) const {
    if (!wxIsMainThread()) return nullptr;
    const auto found = widgets_.find(std::string(key));
    if (found == widgets_.end() || found->second.kind != NodeKind::input) return nullptr;
    auto* input = static_cast<wxTextCtrl*>(found->second.window);
    return input->HasFlag(wxTE_PASSWORD) ? nullptr : input;
}

std::string RendererPanel::Impl::focused_text_input_key() const {
    if (!wxIsMainThread()) return {};
    auto* focus = wxWindow::FindFocus();
    if (!focus || !panel_.IsDescendant(focus)) return {};
    for (const auto& [key, widget] : widgets_) {
        if (widget.window == focus && text_input(key)) return key;
    }
    return {};
}

UpdateResult RendererPanel::Impl::replay_text_edit(SessionId session, std::string_view key, std::string_view value) {
    if (const auto gate = check_session(session); gate != UpdateResult::applied) return gate;
    if (!replay_ || !text_input(key)) return UpdateResult::closed;
    if (value.size() > 4 * static_cast<std::size_t>(max_input_length)) return UpdateResult::byte_limit;
    const auto text = display_text(detail::view(value));
    if ((!value.empty() && text.empty()) || value.find('\0') != std::string_view::npos) {
        return UpdateResult::invalid_utf8;
    }
    if (text.size() > static_cast<std::size_t>(max_input_length)) return UpdateResult::byte_limit;
    return edit(std::string(key), value);
}

UpdateResult RendererPanel::Impl::edit(const std::string& key, std::string_view value) {
    const ApplyGuard guard(applying_);
    const auto found = widgets_.find(key);
    if (!active_ || found == widgets_.end()) return UpdateResult::closed;
    sync_clock();
    if (!detail::ouwx_runtime_input(runtime_.get(), found->second.index, detail::view(value))) {
        return runtime_failure();
    }
    refresh();
    return UpdateResult::applied;
}

void RendererPanel::Impl::save_table(const std::string& key, const std::string& json) {
    if (edit(key, json) == UpdateResult::applied) dispatch_events();
}

void RendererPanel::Impl::blur(const std::string& key) {
    const ApplyGuard guard(applying_);
    const auto found = widgets_.find(key);
    if (!active_ || found == widgets_.end()) return;
    sync_clock();
    switch (detail::ouwx_runtime_blur(runtime_.get(), found->second.index)) {
    case 0:
        runtime_failure();
        return;
    case 2:
        refresh();
        return;
    default:
        return;
    }
}

void RendererPanel::Impl::select(const std::string& key, std::size_t selection) {
    const ApplyGuard guard(applying_);
    const auto found = widgets_.find(key);
    if (!active_ || found == widgets_.end()) return;
    sync_clock();
    if (!detail::ouwx_runtime_select(runtime_.get(), found->second.index, selection)) {
        runtime_failure();
        return;
    }
    refresh();
}

void RendererPanel::Impl::select_range(const std::string& key, int low, int high) {
    const ApplyGuard guard(applying_);
    const auto found = widgets_.find(key);
    if (!active_ || found == widgets_.end() || low < 0 || high < 0) return;
    sync_clock();
    if (!detail::ouwx_runtime_select_range(runtime_.get(), found->second.index, static_cast<std::size_t>(low),
                                           static_cast<std::size_t>(high))) {
        runtime_failure();
        return;
    }
    refresh();
}

void RendererPanel::Impl::click(std::string key) {
    const auto found = widgets_.find(key);
    if (!active_ || found == widgets_.end()) {
        return;
    }
    {
        const ApplyGuard guard(applying_);
        sync_clock();
        if (!detail::ouwx_runtime_click(runtime_.get(), found->second.index)) {
            runtime_failure();
            return;
        }
        refresh();
        focus_first_invalid_field();
    }
    dispatch_events();
}

void RendererPanel::Impl::follow_link(std::string key, const std::string& url) {
    const auto found = widgets_.find(key);
    if (!active_ || found == widgets_.end()) {
        return;
    }
    {
        const ApplyGuard guard(applying_);
        sync_clock();
        if (!detail::ouwx_runtime_follow_link(runtime_.get(), found->second.index, detail::view(url))) {
            runtime_failure();
            return;
        }
        refresh();
    }
    dispatch_events();
}

// A blocked submission reports its invalid fields in document order. Moving
// focus to the first visible one lets keyboard users correct it directly, and
// the scrolled viewport brings the focused child into view.
void RendererPanel::Impl::focus_first_invalid_field() {
    for (const auto& diagnostic : diagnostics_) {
        if (diagnostic.code != "invalid-form-field") continue;
        for (const auto& key : order_) {
            const auto& widget = widgets_.at(key);
            if (widget.statement != diagnostic.statement || !widget.window) continue;
            if (!widget.window->IsShownOnScreen() || !widget.window->IsEnabled()) continue;
            widget.window->SetFocus();
            return;
        }
    }
}

void RendererPanel::Impl::dispatch_events() {
    const auto handler = handler_;
    if (!handler) {
        return;
    }
    const auto session = generation_;
    const auto revision = revision_;
    const auto count = detail::ouwx_runtime_counts(runtime_.get()).events;
    std::vector<ActionEvent> events;
    events.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto event = detail::ouwx_runtime_event(runtime_.get(), i);
        auto action = detail::copy(event.action);
        auto kind = ActionKind::custom;
        if (action == "continue_conversation") kind = ActionKind::continue_conversation;
        if (action == "open_url") kind = ActionKind::open_url;
        events.push_back({kind, session, revision,
                          detail::copy(event.component), detail::copy(event.statement), detail::copy(event.message),
                          detail::copy(event.context_json), detail::copy(event.form_json),
                          detail::copy(event.form_name), std::move(action), detail::copy(event.params_json),
                          detail::copy(event.url)});
    }

    const wxWeakRef<RendererPanel> panel(&panel_);
    for (const auto& event : events) {
        try {
            handler(event);
        } catch (...) {
            if (panel && generation_ == session) diagnostics_.push_back({"action-handler-failed", event.statement});
            break;
        }
        if (!panel || !active_ || generation_ != session || revision_ != revision) {
            break;
        }
    }
}

} // namespace openui::wx

// Public RendererPanel API, forwarding to RendererPanel::Impl.

#include "renderer_panel_impl.hpp"

namespace openui::wx {

RendererPanel::RendererPanel(wxWindow* parent, RendererOptions options)
    : RendererPanel(parent, std::move(options), InspectionMode::disabled) {}

RendererPanel::RendererPanel(wxWindow* parent, RendererOptions options, InspectionMode inspection)
    : RendererPanel(parent, std::move(options), inspection, {}) {}

RendererPanel::RendererPanel(wxWindow* parent, RendererOptions options, InspectionMode inspection,
                             NativeComponentRegistry registry)
    : wxPanel(parent), impl_(std::make_unique<Impl>(*this, std::move(options), inspection, std::move(registry))) {}

RendererPanel::~RendererPanel() = default;

bool RendererPanel::register_image(std::string_view source, const wxBitmap& bitmap) {
    return impl_->register_image(source, bitmap);
}

SessionId RendererPanel::begin_stream() { return impl_->begin(); }
SessionId RendererPanel::begin_replay_stream() { return impl_->begin(true); }
bool RendererPanel::set_replay_time(SessionId session, std::uint64_t elapsed_ms) {
    return impl_->set_replay_time(session, elapsed_ms);
}
void RendererPanel::set_text_edit_handler(std::function<void(std::string_view, std::string_view)> handler) {
    impl_->set_text_edit_handler(std::move(handler));
}
wxTextCtrl* RendererPanel::text_input(std::string_view key) const { return impl_->text_input(key); }
std::string RendererPanel::focused_text_input_key() const { return impl_->focused_text_input_key(); }
UpdateResult RendererPanel::replay_text_edit(SessionId session, std::string_view key, std::string_view value) {
    return impl_->replay_text_edit(session, key, value);
}

UpdateResult RendererPanel::append_chunk(SessionId session, std::string_view bytes) {
    return impl_->ingest(session, bytes, IngestMode::append);
}

UpdateResult RendererPanel::finish_stream(SessionId session) {
    return impl_->ingest(session, {}, IngestMode::finish);
}

UpdateResult RendererPanel::cancel_stream(SessionId session) { return impl_->cancel(session); }

UpdateResult RendererPanel::replace_document(SessionId session, std::string_view source) {
    return impl_->ingest(session, source, IngestMode::batch);
}

UpdateResult RendererPanel::apply_edit(SessionId session, std::string_view patch) {
    return impl_->edit_source(session, patch);
}

std::vector<ToolRequest> RendererPanel::poll_tools(SessionId session) {
    return impl_->poll(session);
}

UpdateResult RendererPanel::confirm_mutation(SessionId session, std::uint64_t id, bool approved) {
    return impl_->confirm(session, id, approved);
}

UpdateResult RendererPanel::complete_tool(SessionId session, std::uint64_t id, bool success,
                                         std::string_view result) {
    return impl_->complete(session, id, success, result);
}

void RendererPanel::set_action_handler(std::function<void(const ActionEvent&)> handler) {
    impl_->set_handler(std::move(handler));
}

const std::vector<Diagnostic>& RendererPanel::diagnostics() const noexcept { return impl_->diagnostics(); }

void RendererPanel::set_stream_profiling(bool enabled) { impl_->set_stream_profiling(enabled); }

const StreamProfile* RendererPanel::stream_profile() const noexcept { return impl_->stream_profile(); }

const InspectionSnapshot* RendererPanel::inspection() const noexcept { return impl_->inspection(); }

} // namespace openui::wx

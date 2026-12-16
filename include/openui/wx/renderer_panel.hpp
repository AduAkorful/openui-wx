#pragma once

#include "openui/wx/renderer_export.hpp"

#include <wx/panel.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace openui::wx {

using SessionId = std::uint64_t;

enum class UpdateResult {
    applied,
    stale_session,
    closed,
    byte_limit,
    invalid_utf8,
    truncated_utf8,
    runtime_failure,
    wrong_thread,
    busy,
};

struct Diagnostic {
    std::string code;
    std::string statement;
};

enum class ActionKind { continue_conversation };

struct ActionEvent {
    ActionKind kind;
    SessionId session;
    std::uint64_t revision;
    std::string component;
    std::string statement;
    std::string message;
    std::string context_json; // Empty when the action supplies no context.
    std::string form_json;
    std::string form_name; // Empty for a page-level action.
};

struct RendererOptions {
    std::size_t source_byte_limit = 1024 * 1024;
};

// Construct and destroy on the wxWidgets GUI thread. All session operations
// and action callbacks run synchronously there. A parent wxWindow owns the panel.
class OPENUIWX_RENDERER_EXPORT RendererPanel final : public wxPanel {
public:
    explicit RendererPanel(wxWindow* parent, RendererOptions options = {});
    ~RendererPanel() override;

    // Starts a fresh session. Zero indicates initialization failure.
    [[nodiscard]] SessionId begin_stream();
    [[nodiscard]] UpdateResult append_chunk(SessionId session, std::string_view bytes);
    [[nodiscard]] UpdateResult finish_stream(SessionId session);
    // Retains the last snapshot and disables its input and actions.
    [[nodiscard]] UpdateResult cancel_stream(SessionId session);
    // Parses in one batch. Call begin_stream first to establish a fresh session.
    [[nodiscard]] UpdateResult replace_document(SessionId session, std::string_view source);

    void set_action_handler(std::function<void(const ActionEvent&)> handler);
    [[nodiscard]] const std::vector<Diagnostic>& diagnostics() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace openui::wx

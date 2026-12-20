#pragma once

#include "openui/wx/renderer_export.hpp"

#include <wx/panel.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

class wxTextCtrl;
class wxBitmap;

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
    tool_rejected,
};

struct Diagnostic {
    std::string code;
    std::string statement;
};

enum class ActionKind { continue_conversation, open_url, custom };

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
    std::string action;
    std::string parameters_json;
    std::string url; // The address of an open_url action, or empty.
};

enum class ToolKind { query, mutation };

struct ToolPermission {
    std::string name;
    ToolKind kind;
};

struct ToolRequest {
    SessionId session;
    std::uint64_t id;
    std::string statement;
    std::string name;
    std::string arguments_json;
    ToolKind kind;
    bool confirmed;
};

struct ComponentInspection {
    std::optional<std::size_t> parent; // Index into InspectionSnapshot::components.
    std::string type;
    std::string key;
    std::string statement;
    std::string display_text;
};

struct InspectionSnapshot {
    SessionId session;
    std::uint64_t revision;
    std::vector<ComponentInspection> components;
    std::string state_json; // Runtime store, including scoped form edits. May contain user data.
};

enum class WidgetChangeKind { created, updated, moved, removed };

struct WidgetChange {
    WidgetChangeKind kind;
    std::uint64_t instance;
    std::string component;
    std::string statement;
};

struct StreamProfile {
    SessionId session = 0;
    std::optional<std::uint64_t> runtime_ns;
    std::optional<std::uint64_t> reconciliation_ns;
    std::vector<WidgetChange> changes;
    std::size_t omitted_changes = 0;
};

enum class InspectionMode { disabled, enabled };

enum class NativePropertyType : std::uint32_t { string = 1, number, boolean };

struct NativeProperty {
    std::string name;
    NativePropertyType type;
    bool required = true;
};

// Values are in property declaration order. Unset optional values are monostate.
using NativeValue = std::variant<std::monostate, std::string, double, bool>;

struct NativeComponent {
    std::string name;
    std::vector<NativeProperty> properties;
    // Create a single child of parent. wxWidgets owns it. A null result is reported.
    std::function<wxWindow*(wxWindow* parent)> create;
    // Called on the GUI thread when resolved values change. The view is borrowed.
    // Keep the child alive and avoid reentering the renderer from either callback.
    std::function<void(wxWindow& child, std::span<const NativeValue> values)> update;
};

using NativeComponentRegistry = std::vector<NativeComponent>;

struct RendererOptions {
    std::size_t source_byte_limit = 1024 * 1024;
    std::vector<ToolPermission> allowed_tools;
    std::vector<std::string> allowed_actions;
};

// Construct and destroy on the wxWidgets GUI thread. All session operations
// and action callbacks run synchronously there. A parent wxWindow owns the panel.
class OPENUIWX_RENDERER_EXPORT RendererPanel final : public wxPanel {
public:
    explicit RendererPanel(wxWindow* parent, RendererOptions options = {});
    RendererPanel(wxWindow* parent, RendererOptions options, InspectionMode inspection);
    RendererPanel(wxWindow* parent, RendererOptions options, InspectionMode inspection,
                  NativeComponentRegistry registry);
    ~RendererPanel() override;

    // Register a predecoded, host-approved bitmap by exact source identifier.
    // Call on the GUI thread before the first session. Duplicate, invalid,
    // oversized or excess entries are rejected. The renderer never opens a
    // model-provided path or URL.
    [[nodiscard]] bool register_image(std::string_view source, const wxBitmap& bitmap);

    // Starts a fresh session. Zero indicates initialization failure.
    [[nodiscard]] SessionId begin_stream();
    // Starts an isolated renderer for replay. Text controls can receive focus.
    // Replay disables native mutations, host tools, actions, and custom components.
    [[nodiscard]] SessionId begin_replay_stream();
    // Sets the logical clock for subsequent operations in the current replay.
    // Time is relative to session start and may only move forward.
    [[nodiscard]] bool set_replay_time(SessionId session, std::uint64_t elapsed_ms);
    [[nodiscard]] UpdateResult append_chunk(SessionId session, std::string_view bytes);
    [[nodiscard]] UpdateResult finish_stream(SessionId session);
    // Retains the last snapshot and disables its input and actions.
    [[nodiscard]] UpdateResult cancel_stream(SessionId session);
    // Parses in one batch. Call begin_stream first to establish a fresh session.
    [[nodiscard]] UpdateResult replace_document(SessionId session, std::string_view source);
    // Applies a complete OpenUI 1.1 edit patch to a finished session.
    [[nodiscard]] UpdateResult apply_edit(SessionId session, std::string_view patch);

    // Poll on a GUI timer. The list contains all still-pending requests. Key
    // host work by (panel identity, session, id). Deliver only to the original
    // panel and discard work for requests that disappear.
    [[nodiscard]] std::vector<ToolRequest> poll_tools(SessionId session);
    [[nodiscard]] UpdateResult confirm_mutation(SessionId session, std::uint64_t id, bool approved);
    // On success, result holds a JSON value. On failure it is ignored.
    [[nodiscard]] UpdateResult complete_tool(SessionId session, std::uint64_t id, bool success,
                                             std::string_view result);

    void set_action_handler(std::function<void(const ActionEvent&)> handler);

    // Observes applied native text edits. The key and value are borrowed during
    // the callback. Password controls are excluded.
    void set_text_edit_handler(std::function<void(std::string_view key, std::string_view value)> handler);
    // Borrowed native control for a stable renderer key. Its lifetime ends when
    // the next update removes or replaces the control. Passwords are excluded.
    [[nodiscard]] wxTextCtrl* text_input(std::string_view key) const;
    [[nodiscard]] std::string focused_text_input_key() const;
    [[nodiscard]] UpdateResult replay_text_edit(SessionId session, std::string_view key, std::string_view value);
    [[nodiscard]] const std::vector<Diagnostic>& diagnostics() const noexcept;

    // GUI thread only. Profiles append, replace, and finish operations.
    // The borrowed profile lasts until the next stream operation, session start,
    // or profiling toggle. Missing values indicate phases the update did not reach.
    // Widget instance IDs identify native controls within the profiled session.
    void set_stream_profiling(bool enabled);
    [[nodiscard]] const StreamProfile* stream_profile() const noexcept;

    // GUI thread only. The borrowed snapshot lasts until the next update.
    // Available after begin_stream() with inspection enabled. Cancellation
    // and terminal errors retain the last successfully applied snapshot.
    [[nodiscard]] const InspectionSnapshot* inspection() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace openui::wx

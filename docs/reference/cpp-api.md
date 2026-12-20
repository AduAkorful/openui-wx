# C++ API reference

The public API is declared in two headers under `include/openui/wx/`, in the namespace `openui::wx`. Link `OpenUIWX::Renderer` for the renderer, or `OpenUIWX::Core` alone for the UTF-8 stream.

```cmake
find_package(OpenUIWX 0.1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE OpenUIWX::Renderer)
```

For a guided introduction, read [Embedding in C++](../guides/embedding-cpp.md) first.

## `renderer_panel.hpp`

### `class RendererPanel : public wxPanel`

A wxWidgets panel that renders one OpenUI Lang session at a time. Construct and destroy it on the GUI thread. A parent `wxWindow` owns it, as with any wx child window.

#### Construction

```cpp
explicit RendererPanel(wxWindow* parent, RendererOptions options = {});
RendererPanel(wxWindow* parent, RendererOptions options, InspectionMode inspection);
RendererPanel(wxWindow* parent, RendererOptions options, InspectionMode inspection,
              NativeComponentRegistry registry);
```

`options` fixes the source limit and the allowed tools and actions for the panel's lifetime. `inspection` enables `inspection()` snapshots. `registry` adds host-supplied native components.

#### Images

| Member | Description |
| --- | --- |
| `bool register_image(std::string_view source, const wxBitmap& bitmap)` | Approves a decoded bitmap for the exact identifier `source`. Call before the first session. Returns `false` for duplicate, invalid, oversized or excess entries. |

#### Sessions and streaming

All return `UpdateResult` unless noted.

| Member | Description |
| --- | --- |
| `SessionId begin_stream()` | Starts a fresh session, clearing previous widgets, state and diagnostics. Returns 0 on failure. |
| `SessionId begin_replay_stream()` | Starts an isolated session for replay. Tools, actions, mutations and custom components are disabled. |
| `bool set_replay_time(SessionId, std::uint64_t elapsed_ms)` | Sets the replay session's logical clock. Time may only move forward. |
| `append_chunk(SessionId, std::string_view bytes)` | Appends any byte partition of UTF-8 source. |
| `finish_stream(SessionId)` | Marks the end of the source and completes parsing. The UI stays interactive. |
| `cancel_stream(SessionId)` | Ends the session, keeping the last snapshot with its controls disabled. |
| `replace_document(SessionId, std::string_view source)` | Parses a complete document in one batch. Call after `begin_stream`. |
| `apply_edit(SessionId, std::string_view patch)` | Applies an OpenUI 1.1 edit patch to a finished session, keeping compatible widgets and form state. |

#### Host tools

| Member | Description |
| --- | --- |
| `std::vector<ToolRequest> poll_tools(SessionId)` | Returns every pending request. Call from a GUI timer. |
| `confirm_mutation(SessionId, std::uint64_t id, bool approved)` | Approves or declines a pending mutation. Call before running the provider. |
| `complete_tool(SessionId, std::uint64_t id, bool success, std::string_view result)` | Delivers a provider result. On success, `result` is a JSON value. |

#### Events and inputs

| Member | Description |
| --- | --- |
| `void set_action_handler(std::function<void(const ActionEvent&)>)` | Receives actions that leave the renderer. Runs after the widget tree is updated. |
| `void set_text_edit_handler(std::function<void(std::string_view key, std::string_view value)>)` | Observes applied text edits. Password fields are excluded. The views are borrowed for the call. |
| `wxTextCtrl* text_input(std::string_view key) const` | Borrowed control for a stable renderer key, valid until the next update. Excludes password fields. |
| `std::string focused_text_input_key() const` | The key of the focused text input, or empty. |
| `replay_text_edit(SessionId, std::string_view key, std::string_view value)` | Applies a recorded text edit through the native input path. |
| `const std::vector<Diagnostic>& diagnostics() const` | The current session's diagnostics. |

#### Inspection and profiling

| Member | Description |
| --- | --- |
| `const InspectionSnapshot* inspection() const` | The latest snapshot when inspection is enabled, or null. Borrowed until the next update. |
| `void set_stream_profiling(bool enabled)` | Enables per-update timing and widget change records. |
| `const StreamProfile* stream_profile() const` | The last update's profile. Borrowed until the next stream operation. |

### `enum class UpdateResult`

| Value | Code | Meaning |
| --- | --- | --- |
| `applied` | 0 | The operation succeeded. |
| `stale_session` | 1 | The session ID is not the panel's current session. |
| `closed` | 2 | The session has already finished or been cancelled. |
| `byte_limit` | 3 | The source or patch exceeds `source_byte_limit`. |
| `invalid_utf8` | 4 | The bytes are not valid UTF-8. |
| `truncated_utf8` | 5 | The stream finished in the middle of a character. |
| `runtime_failure` | 6 | The runtime adapter failed. The session is closed and its last widgets kept. |
| `wrong_thread` | 7 | The call was made off the GUI thread. |
| `busy` | 8 | The call re-entered the panel during a native layout. |
| `tool_rejected` | 9 | The tool request is unknown, stale, not confirmed or already completed. |

The numeric codes are stable and used in Workbench trace files and the Python binding.

### `struct RendererOptions`

| Field | Default | Description |
| --- | --- | --- |
| `std::size_t source_byte_limit` | 1 MiB | Maximum source bytes per session. |
| `std::vector<ToolPermission> allowed_tools` | empty | Exact query and mutation names the source may call. |
| `std::vector<std::string> allowed_actions` | empty | Action names delivered to the host. Use `"open_url"` for `@OpenUrl` and the action name for library-defined actions. |

### `struct ActionEvent`

| Field | Description |
| --- | --- |
| `ActionKind kind` | `continue_conversation` (from `@ToAssistant`), `open_url` or `custom` |
| `SessionId session`, `std::uint64_t revision` | Where and when the action was raised |
| `std::string component`, `statement` | The originating widget key and statement ID |
| `std::string message` | The message for `continue_conversation`, and empty for other actions, as upstream |
| `std::string context_json` | Context supplied by the action, or empty |
| `std::string form_json`, `form_name` | The form's state as JSON, and its name (empty for a page-level action) |
| `std::string action`, `parameters_json` | The action name and its parameters as JSON |
| `std::string url` | The address for `open_url`, from an `@OpenUrl` action or a clicked Markdown link, and empty otherwise |

### Tools

| Type | Description |
| --- | --- |
| `enum class ToolKind { query, mutation }` | |
| `struct ToolPermission { std::string name; ToolKind kind; }` | One allowed tool |
| `struct ToolRequest` | `session`, `id`, `statement`, `name`, `arguments_json`, `kind`, and `confirmed` (true once a mutation is approved) |

### Inspection

| Type | Description |
| --- | --- |
| `enum class InspectionMode { disabled, enabled }` | |
| `struct InspectionSnapshot` | `session`, `revision`, `components` in parent-first order, and `state_json`, the runtime store (may contain user data) |
| `struct ComponentInspection` | `parent` index, `type`, stable `key`, `statement` and `display_text` |
| `struct StreamProfile` | `session`, optional `runtime_ns` and `reconciliation_ns`, `changes`, and `omitted_changes` |
| `struct WidgetChange` | `kind` (`created`, `updated`, `moved`, `removed`), session-local `instance`, `component`, `statement` |

### Custom components

| Type | Description |
| --- | --- |
| `enum class NativePropertyType { string = 1, number, boolean }` | |
| `struct NativeProperty { std::string name; NativePropertyType type; bool required = true; }` | One positional property |
| `using NativeValue = std::variant<std::monostate, std::string, double, bool>` | A resolved value; `monostate` for an omitted optional property |
| `struct NativeComponent` | `name`, `properties`, `create(wxWindow* parent) -> wxWindow*`, `update(wxWindow&, std::span<const NativeValue>)` |
| `using NativeComponentRegistry = std::vector<NativeComponent>` | |

### `struct Diagnostic`

`code` is a stable machine-readable identifier such as `unsupported-action` or `native-component-failed`. `statement` names the statement it applies to, when there is one.

## `utf8_stream.hpp`

### `class Utf8Stream`

A bounded, incremental UTF-8 validator, used inside the renderer and available on its own through `OpenUIWX::Core`.

| Member | Description |
| --- | --- |
| `explicit Utf8Stream(std::size_t byte_limit = 1 MiB)` | |
| `StreamStatus append(std::string_view bytes)` | Appends bytes. A failed append keeps the previously accepted source. |
| `StreamStatus finish()`, `StreamStatus cancel()` | End the stream. |
| `std::string_view source() const` | The accepted source, without a partial trailing character. Valid until the next non-empty append. |
| `StreamStatus status() const` | `open`, `finished`, `cancelled`, `byte_limit`, `invalid_utf8` or `truncated_utf8`. Terminal statuses are sticky. |

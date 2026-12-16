# Streaming and the native panel

An independent wxWidgets application can link the installed `OpenUIWX::Renderer` target. It owns the application, top-level window and event loop. A wx parent window owns each `openui::wx::RendererPanel`.

Call `begin_stream()` to get a panel-local session ID. Pass the same ID to `append_chunk()` for arbitrary UTF-8 byte partitions and to `finish_stream()` for final parsing. Calls for an old ID return `stale_session`. Cancellation before or after the final chunk, or a fatal stream error, retains the last native snapshot and disables its controls. A new session clears old widgets, errors and runtime state. A finished session remains interactive. Use `replace_document()` with a fresh session for a single batch parse.

Construction, destruction, callbacks and session updates use the GUI thread. The panel runs parsing and evaluation synchronously without a worker. A host receiving data on a worker must post it to the GUI thread and manage the panel's lifetime and session ID. Input, stream updates and actions are ordered by the GUI event loop. Stream updates reentered during a native layout return `busy`. Every successful runtime update advances the action revision. Removed controls are hidden and detached immediately and destroyed after their current event returns. A host action handler runs after the current widget tree is applied, and receives owned data for the duration of the callback.

The source stream has a configurable byte limit, initially 1 MiB. The adapter accepts at most 1,024 materialized widgets and the native single-line input caps user-entered characters at 16,384. The runtime handles incremental parsing, bounded evaluation and state. Its private ABI exposes borrowed views valid until the next operation. Rust panics are caught at the ABI boundary. An adapter failure closes the session and preserves its last applied widgets. Transport errors such as invalid or truncated UTF-8 have distinct codes and return values.

## Widget identity

The panel keys each occurrence by its parent, component slot and component type. When the runtime supplies a statement ID, siblings use that ID and a repeated-reference ordinal. Inline siblings and elements without statement provenance use their position in the evaluated slot. This covers conditional branches where the current runtime drops the statement ID. The same statement can appear under several sizers with separate native instances. Named input controls retain their wxWindow when a compatible sibling arrives above them. Model updates avoid rewriting unchanged text, and explicit replacement text clamps selection and caret to the new length. Anonymous siblings may change identity when their evaluated positions change. IME composition, selection across platform backends and scroll retention need separate verification.

## Supported milestone behavior

The panel implements the initial native mappings for `Stack`, `Card`, `CardHeader`, `TextContent`, `Form`, `FormControl`, `Input`, `Buttons` and `Button`. Coverage is partial. It includes row and column layout, plain text, single-line text entry, reactive string bindings and basic form scope. Variants, Markdown, visual sizing, layout options beyond direction, other input types and broader form validation remain open.

The runtime handles `@Set`, `@Reset`, `@Run` and `@ToAssistant` for the panel's Button. A host event carries its kind, session, revision, widget and statement IDs, action name, parameters, message, form name, form state and optional context. Form state and context are JSON. URL and library-defined action events require explicit host opt-in. The URL path accepts HTTP(S) requests without credentials and leaves consent and opening to the host. The adapter validates supported text fields before generating an action and rejects submission when a field cannot be represented by the native adapter.

## Edits and offline tool providers

Use `apply_edit(session, patch)` with a completed patch after finishing a stream or replacing a document. A compatible edit keeps its widget identity and dirty state. A malformed UTF-8 patch or an oversized result is rejected before changing the active program. Wait for pending mutations to resolve or decline them before editing.

Configure exact query and mutation names with `RendererOptions::allowed_tools`. The default is an empty tool list. Call `poll_tools(session)` from a GUI timer to get the current requests and drive refresh intervals and timeouts. Key asynchronous work by panel identity, session and request ID. Deliver the result back to the originating panel on the GUI thread. Drop work for requests that disappear, and invalidate host callbacks when the panel is destroyed. Use `cancel_stream(session)` to end the whole session and discard further results.

A mutation appears as a pending proposal with its tool and arguments. Confirm it with the user before calling `confirm_mutation(session, id, true)` and before executing the provider. On refusal, call `confirm_mutation(session, id, false)`. The panel accepts a completion for a confirmed mutation once. A failed mutation stops its suspended action sequence. A successful mutation resumes the sequence with the originating widget and statement IDs.

The broker bounds each panel to 32 pending requests, 1 MiB of JSON per tool argument/result, a 30-second deadline and a 250-ms minimum query refresh interval. Mutation requests are serialized per panel. Providers should apply their domain schemas, resource and authorization rules, cancellation and idempotency using the request metadata. The renderer performs no network or filesystem effects on their behalf.

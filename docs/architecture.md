# Architecture

OpenUI WX turns a stream of OpenUI Lang text into a tree of native wxWidgets controls and keeps that tree up to date as more text arrives. This page describes the parts of the system, how data moves through them, and the rules that keep the renderer safe and predictable.

## Overview

```mermaid
flowchart LR
    subgraph Host application
        H[Host code<br/>C++ or wxPython]
    end
    subgraph SDK["OpenUI WX SDK"]
        P["RendererPanel<br/>(public C++ API)"]
        C["Core<br/>Utf8Stream"]
        R["Rust runtime adapter<br/>openui-lang 0.1.1"]
        W["Native widget layer<br/>controls, charts, layout"]
    end
    H -- "bytes, edits, tool results" --> P
    P --> C
    C -- "validated UTF-8" --> R
    R -- "projected node tree,<br/>diagnostics, effects" --> P
    P --> W
    W -- "user input" --> P
    P -- "actions, tool requests" --> H
```

The SDK has three layers, each in its own directory:

| Layer | Directory | Library | Responsibility |
| --- | --- | --- | --- |
| Core | `src/core/` | `OpenUIWX::Core` (static) | Accepts arbitrary byte chunks, validates UTF-8 incrementally and enforces the source size limit. No dependencies. |
| Runtime adapter | `src/runtime/` | Rust static archive, linked privately | Parses and evaluates OpenUI Lang with the pinned `openui-lang` crate, holds reactive state, brokers tool calls and projects the result into a flat node list. |
| Renderer | `src/renderer/` | `OpenUIWX::Renderer` (shared) | Owns the wxWidgets controls, reconciles them against each projection, and turns user input back into runtime operations and host events. |

The installed SDK exposes only the renderer and core headers in `include/openui/wx/`. The Rust runtime is an implementation detail: its symbols are hidden inside the shared library, and hosts never need Cargo or Rust.

On top of the SDK sit the [wxPython binding](guides/python.md) in `bindings/python/` and the [Workbench](workbench.md) developer application in `apps/workbench/`. Both use only the public API.

## The life of a chunk

When the host calls `append_chunk(session, bytes)`, the following happens synchronously on the GUI thread:

1. **Session check.** The panel compares the session ID with the current one. An old ID returns `stale_session` and changes nothing.
2. **UTF-8 boundary.** `Utf8Stream` appends the bytes. A code point split across chunks is held back until it completes, so the runtime only ever sees whole characters. Invalid bytes, a truncated final character or exceeding `source_byte_limit` end the stream with a distinct `UpdateResult`.
3. **Parse and evaluate.** The renderer passes the complete-character prefix to the runtime adapter over a private C ABI (`src/renderer/runtime_ffi.hpp`). The adapter parses incrementally, evaluates expressions and state, and validates the result against the pinned component schema.
4. **Projection.** The adapter flattens the evaluated element tree into a list of nodes in parent-first order. Each node carries its kind, parent index, stable key, statement ID, display text and resolved properties. Diagnostics and pending effects travel alongside.
5. **Reconciliation.** The renderer walks the projection and, for each node, reuses the existing native control with the same key, updates it in place, or creates a new one. Controls whose keys disappeared are hidden and detached at once, and destroyed after the current event returns.
6. **Layout and result.** The panel lays out the changed containers and returns `applied`. The host sees the updated UI immediately.

`finish_stream` runs the same pipeline with the final flag set, which lets the runtime resolve statements that were waiting for more input and start query effects.

## Widget identity and reconciliation

Keeping the user's work intact while the source is still arriving is the renderer's central job. A user typing into a field must not lose focus, caret position or text because a later chunk added a banner above it.

Each node's key is built from its parent's key, its slot in the parent, its component type and, where the runtime provides one, its statement ID plus an ordinal for repeated references. Nodes without a statement ID fall back to their position in the slot. Because the key does not depend on absolute position, inserting a sibling above a control leaves the control's key unchanged, and the same native `wxWindow` is kept.

When a node's properties change, the renderer applies only the difference: unchanged text is not rewritten, selection and caret are clamped rather than reset, and tab and accordion selections survive reordering when their item still exists.

The same machinery serves [edits](guides/embedding-cpp.md#apply-edits): `apply_edit` merges an OpenUI 1.1 patch in the runtime and reconciles the new projection, so compatible changes keep widget identity and dirty form state.

## Threading model

The renderer is single-threaded by design. Construction, destruction, every session call and every host callback happen on the wxWidgets GUI thread. Calls from another thread return `wrong_thread`. There is no internal worker, so a host that receives model output on a network thread posts the bytes to the GUI thread (for example with `CallAfter`) together with the session ID.

Parsing and reconciliation are fast enough to run inline: the Workbench's renderer profile shows per-update runtime and reconciliation times for each chunk. Updates that re-enter the panel during a native layout return `busy` instead of recursing.

## Sessions

A session is one stream of source. `begin_stream()` clears the previous widgets, state and diagnostics and returns a new panel-local ID. A session ends in one of three ways:

- `finish_stream` completes it. The UI stays interactive and can receive edits.
- `cancel_stream` keeps the last snapshot on screen with its controls disabled.
- A fatal error (invalid UTF-8, size limit, runtime failure) behaves like cancellation and records a diagnostic.

`begin_replay_stream()` starts a special session used by the Workbench to replay recorded traces. It disables host tools, actions, mutations and custom components so that replaying a trace can never cause side effects.

## Host interaction

Generated UI talks to the host through three channels, all opt-in:

- **Actions.** Buttons run action plans (`@Set`, `@Reset`, `@Run`, `@ToAssistant`, `@OpenUrl` and library-defined actions). Plans that leave the renderer are delivered to the host's action handler as an `ActionEvent` with the form state and context as JSON. `OpenUrl` and custom actions are delivered only when the host lists them in `RendererOptions::allowed_actions`.
- **Tools.** `Query` and `Mutation` statements become tool requests in a broker inside the runtime. The host polls them, runs its own provider, and completes them. Only names in `RendererOptions::allowed_tools` are allowed, and mutations wait for explicit confirmation. [Host tools](guides/host-tools.md)
- **Custom components.** A host can register its own wxWidgets controls under component names that generated source can call. [Custom components](guides/custom-components.md)

## Inside the renderer

`RendererPanel` is a thin public class that forwards to a private implementation (`RendererPanel::Impl`, declared in `src/renderer/renderer_panel_impl.hpp`). The implementation is split by concern:

| File | Concern |
| --- | --- |
| `renderer_panel.cpp` | Public API forwarding |
| `panel_session.cpp` | Session lifecycle: begin, append, finish, cancel, replace and edit |
| `panel_refresh.cpp` | Reconciling the widget tree with each new projection |
| `panel_widgets.cpp` | Creating and removing the native control for a node |
| `panel_update.cpp` | Applying a node's latest properties to its existing control |
| `panel_events.cpp` | User input, tool requests and action events flowing back |
| `runtime_ffi.hpp` | The private C ABI to the Rust adapter |

Component families live in subdirectories:

| Directory | Contents |
| --- | --- |
| `controls/` | Cards, lists, media, Markdown, modal dialogs, data tables and editable tables, date ranges, and the drawn headers, callouts, tags and steps |
| `charts/` | The chart control, its drawn plot with hover and keyboard parts, d3's curves, ticks and niced scales, and the pure layout functions for bar, point (line, area, scatter) and polar (pie, radial, radar) charts |
| `layout/` | The upstream flex layout used by `Stack` and `Card` |
| `markdown/` | The bounded Markdown parser used by `MarkDownRenderer` and `TextContent` |
| `platform/` | Platform integration, currently GTK accessible names |
| `theme/` | The palette, surfaces, status tones, icons, button and field styling, and the arrival highlight |

### Appearance

Every colour derives from the desktop theme's window, text and selection colours, so the renderer follows light, dark and high-contrast themes and recolours when the theme changes. Pages sit on a slightly darker tone than the window colour; cards are raised surfaces with layered hairline shadows and a 12-pixel radius; sunk cards are recessed panels. Callouts and tags take a status tone (info, success, warning, danger or neutral) blended from the surface. Accent text and strokes are moved toward the text colour until they reach 4.5:1 contrast.

Buttons and inputs stay native controls. On GTK the renderer adds style classes to them (`suggested-action` for primary buttons, `destructive-action` for destructive primary buttons, `flat` for tertiary buttons, and `openui-*` size classes) and installs one screen-wide stylesheet whose rules match only those `openui-*` classes, so the host application's own widgets are unaffected.

While a stream is open, a card or callout that arrives in a chunk shows an accent highlight that fades over 1.3 seconds. Nested blocks that arrive with their parent do not highlight separately. The highlight is skipped when the desktop turns animations off (`gtk-enable-animations`).

Chart and Markdown layout code is written as pure functions over plain data, which is why it can be unit-tested without a display (`tests/unit/`).

## Inside the runtime adapter

The adapter crate (`src/runtime/`) wraps the vendored `openui-lang` 0.1.1 runtime. Its modules are:

| Module | Responsibility |
| --- | --- |
| `lib.rs` | The `Session` type, incremental ingest, edits, action plans, and the exported C functions |
| `catalog.rs` | Projection of the 82 standard components into renderer node kinds, with property validation |
| `tools.rs` | The query and mutation broker: pending requests, deadlines, refresh and confirmation |
| `native.rs` | Schemas for host-registered native components |
| `conformance.rs` | Tests against the pinned upstream fixtures and the TypeScript streaming oracle |

The C ABI exposes borrowed views that stay valid until the next call on the same session. Every exported function runs inside a panic guard, so a Rust panic becomes a failure result rather than unwinding into C++. The vendored crate carries a small, documented patch (`src/runtime/vendor/openui-lang/OPENUIWX.patch`); see [Upstream provenance](upstream.md).

## Safety and resource bounds

Model output is untrusted input. The renderer bounds everything it allocates or draws: source size, widget count, text input length, chart series, Markdown length, image sizes, tool payloads and pending requests. When a bound is reached, the renderer reports a diagnostic and degrades the affected component instead of failing the session. The renderer never opens a file, URL or network connection on behalf of the source. [Limits](reference/limits.md) lists every bound, and [SECURITY.md](../SECURITY.md) describes the security model.

## Design decisions

The reasoning behind the larger choices is recorded as architecture decision records:

- [ADR 0001: Use the Rust openui-lang runtime behind a C ABI](adr/0001-rust-runtime.md)
- [ADR 0002: Embed the installed C++ renderer in wxPython](adr/0002-wxpython-embedding.md)

# Embedding the renderer in a C++ application

This guide shows how to add a `RendererPanel` to a wxWidgets application, stream OpenUI Lang into it, and handle what the generated UI sends back. Everything here uses the installed SDK. See [Building](../building.md) to produce one.

## Link the SDK

```cmake
cmake_minimum_required(VERSION 3.27)
project(my_host LANGUAGES CXX)

find_package(OpenUIWX 0.1 CONFIG REQUIRED)

add_executable(my_host WIN32 main.cpp)
target_link_libraries(my_host PRIVATE OpenUIWX::Renderer)
```

Configure with `-DCMAKE_PREFIX_PATH=/path/to/sdk`. The package finds wxWidgets 3.2 for you. `OpenUIWX::Renderer` brings in the wxWidgets core, base and adv libraries; you do not need Cargo or Rust.

## Create a panel

A `RendererPanel` is an ordinary `wxPanel`. Create it on the GUI thread, put it in a sizer, and let its parent window own it.

```cpp
#include <openui/wx/renderer_panel.hpp>

#include <wx/frame.h>
#include <wx/sizer.h>

using openui::wx::RendererPanel;

class MainFrame final : public wxFrame {
public:
    MainFrame() : wxFrame(nullptr, wxID_ANY, "My host") {
        renderer_ = new RendererPanel(this);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        layout->Add(renderer_, 1, wxEXPAND | wxALL, FromDIP(8));
        SetSizer(layout);
    }

private:
    RendererPanel* renderer_;
};
```

The constructor takes an optional `RendererOptions`, which is fixed for the panel's lifetime:

```cpp
openui::wx::RendererOptions options;
options.source_byte_limit = 512 * 1024;        // default is 1 MiB
options.allowed_actions = {"open_url"};          // deliver @OpenUrl to the host
renderer_ = new RendererPanel(this, options);
```

## Stream source

Each piece of generated UI is a session. Start one, feed it any number of byte chunks, then finish it:

```cpp
const auto session = renderer_->begin_stream();
for (const auto& chunk : chunks) {
    if (renderer_->append_chunk(session, chunk) != openui::wx::UpdateResult::applied) break;
}
renderer_->finish_stream(session);
```

Chunks can be split anywhere, including in the middle of a multi-byte UTF-8 character. The panel renders as much as it can after every chunk, so the user sees the UI grow while the model is still writing.

For a complete document you already have, use the batch form:

```cpp
const auto session = renderer_->begin_stream();
renderer_->replace_document(session, source);
```

Check every `UpdateResult`. `applied` means success; anything else ends the session or rejects the call. The [API reference](../reference/cpp-api.md#enum-class-updateresult) lists every value.

### Receiving data on another thread

All panel calls must happen on the GUI thread. A network client that reads on a worker thread should post each chunk with the session ID it belongs to:

```cpp
// On the worker thread.
frame->CallAfter([frame, session, chunk = std::move(chunk)] {
    frame->deliver(session, chunk);   // calls renderer_->append_chunk(session, chunk)
});
```

Make sure the frame outlives the posted call, or check a weak reference before using it. If the user starts a new session in the meantime, the old ID gets `stale_session` and nothing changes.

### Cancelling

`cancel_stream(session)` stops a session early. The last rendered UI stays visible with its controls disabled, so the user can still read a partial answer. Starting a new session clears it.

## Handle actions

Buttons in generated UI run action plans. Steps that only change local state (`@Set`, `@Reset`, `@Run`) stay inside the renderer. Steps that need the host raise an `ActionEvent`:

```cpp
renderer_->set_action_handler([this](const openui::wx::ActionEvent& event) {
    using openui::wx::ActionKind;
    switch (event.kind) {
    case ActionKind::continue_conversation:
        // @ToAssistant: send event.message, plus event.form_json and
        // event.context_json if present, back to the model.
        send_follow_up(event.message, event.form_json);
        break;
    case ActionKind::open_url:
        // From @OpenUrl or a clicked Markdown link, and only delivered when
        // "open_url" is in allowed_actions. event.url is http or https, has
        // a host and carries no credentials. Ask the user before opening it.
        confirm_and_open(event.url);
        break;
    case ActionKind::custom:
        // A library-defined action listed in allowed_actions.
        handle_custom(event.action, event.parameters_json);
        break;
    }
});
```

The handler runs after the widget tree reflects the action's state changes. The event's strings are owned copies. If the handler throws, the panel records an `action-handler-failed` diagnostic and stops delivering the remaining events from that action.

`form_json` contains the values of the form that owns the button, keyed by field name, or the page-level state when the button is outside a named form. It can contain anything the user typed; treat it like any other user input.

## Apply edits

After `finish_stream`, the model can send an OpenUI 1.1 edit patch instead of a whole new document:

```cpp
const auto result = renderer_->apply_edit(session, patch);
```

The runtime merges the patch with the current program. Controls whose identity survives the merge keep their native window, focus and any unsaved user input. A malformed or oversized patch is rejected without changing anything. Edits are refused while a mutation is waiting for confirmation.

## Register images

Generated source cannot load images by itself. The host decides which images exist by registering decoded bitmaps under exact identifiers before the first session:

```cpp
wxBitmap logo("assets/logo.png", wxBITMAP_TYPE_PNG);
renderer_->register_image("asset:logo", logo);
```

Source that refers to `"asset:logo"` in an `Image`, `ImageBlock`, `ImageGallery` or card background shows that bitmap. Any other identifier, including paths and URLs, shows its alt text and records a diagnostic. While a stream is still delivering an `Image` or `ImageBlock` source, it is left pending instead: the space stays blank, an `ImageBlock` shows a spinner, and no diagnostic is recorded until the source is complete. Registrations survive new sessions. See [Limits](../reference/limits.md#images) for size bounds.

## Read diagnostics

`diagnostics()` returns the current session's problems as `{code, statement}` pairs, for example an unknown component, a rejected action, an unresolved image or a failed custom component. Diagnostics never stop rendering. Show them in a developer view or log them; they are designed to be safe to display.

## Inspect and profile

Construct the panel with `InspectionMode::enabled` to read a structured snapshot after each update:

```cpp
renderer_ = new RendererPanel(this, {}, openui::wx::InspectionMode::enabled);
// ...
if (const auto* snapshot = renderer_->inspection()) {
    for (const auto& component : snapshot->components) {
        // component.type, component.key, component.parent, component.display_text
    }
}
```

`state_json` holds the runtime store, which can include anything the user typed. Handle it as user data.

`set_stream_profiling(true)` makes each update record how long the runtime and native reconciliation took and which widgets were created, updated, moved or removed. Read `stream_profile()` right after the update. The [Workbench](../workbench.md) uses both features in its inspector tabs.

## Next steps

- [Host tools](host-tools.md): let generated UI read and write host data.
- [Custom components](custom-components.md): render your own wxWidgets controls.
- [Examples](../../examples/): `minimal/` is a complete streaming host; `data-inspector/` adds tools and custom components.

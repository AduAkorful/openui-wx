# Getting started

This page gets you from a fresh checkout to generated UI in a native window, and then to your own host application. It assumes Linux; see [Building](building.md) for requirements and other platforms.

## 1. Install the requirements

On Debian 13, Ubuntu 24.04 or Ubuntu 26.04:

```sh
sudo apt install build-essential cmake pkgconf libwxgtk3.2-dev libcurl4-openssl-dev libjson-c-dev
```

Install Rust 1.85 or newer, for example with [rustup](https://rustup.rs). Rust is only needed to build the SDK, not to use it.

## 2. Build and run the Workbench

```sh
cmake --preset dev
cmake --build --preset dev
build/dev/apps/workbench/openuiwx_workbench
```

The Workbench opens with a quarterly report streaming into a native preview. Click into **Name** and start typing while it plays: new chunks add a banner and a chart around the field, and your text, focus and caret stay where they are. Press **Pause**, then **F6** to deliver one chunk at a time.

The tabs on the right show the received source and diagnostics, the component tree, and the live form state.

## 3. Try your own source

Open **Local Source**, replace the draft with:

```
root = Stack([title, name, plan, send])
title = TextContent("Sign up")
name = FormControl("Name", Input("name", "Your name", "text"))
plan = FormControl("Plan", Select("plan", [SelectItem("free", "Free"), SelectItem("pro", "Pro")]))
send = Button("Continue", @ToAssistant("Signed up"))
```

and press **Run**, or **Stream** to watch it arrive in small chunks.

## 4. Generate live (optional)

With an OpenAI or OpenRouter key, or a local model server such as Ollama:

```sh
OPENAI_API_KEY=... build/dev/apps/workbench/openuiwx_workbench
```

Enter a prompt and press **Generate live**. See [Workbench](workbench.md#live-generation) for providers and settings.

## 5. Build your own host

Install the SDK and build the minimal example against it, exactly as an external project would:

```sh
cmake --install build/dev
cmake -S examples/minimal -B build/minimal -DCMAKE_PREFIX_PATH="$PWD/build/dev-sdk"
cmake --build build/minimal --parallel
build/minimal/openuiwx_minimal_host
```

The heart of a host is a few lines:

```cpp
#include <openui/wx/renderer_panel.hpp>

auto* renderer = new openui::wx::RendererPanel(frame);
renderer->set_action_handler([](const openui::wx::ActionEvent& event) {
    // event.message, event.form_json ...
});

const auto session = renderer->begin_stream();
for (const auto& chunk : chunks_from_your_model) renderer->append_chunk(session, chunk);
renderer->finish_stream(session);
```

Continue with [Embedding in C++](guides/embedding-cpp.md), or [Using wxPython](guides/python.md) for Python hosts.

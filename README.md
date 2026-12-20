# OpenUI WX

OpenUI WX is a C++20 SDK that renders streamed [OpenUI Lang](https://github.com/thesysdev/openui) as native wxWidgets controls. Point a model's output at a `RendererPanel` and the UI builds itself as text arrives: forms, tables, charts, cards, tabs and dialogs as real desktop widgets, with reactive state, typed actions and host-approved tools.

<p align="center">
  <img src="docs/images/report-streaming.webp" width="720" alt="A sales report building itself in a native window as OpenUI Lang streams in: the header text fills in, metric cards and a warning callout appear and briefly glow, then a bar chart, form fields and buttons arrive.">
</p>

- **Streams for real.** Each chunk renders right away, even when it splits a UTF-8 character. Controls keep their identity while source is still arriving, so a user can type into a field as the model writes the rest of the page.
- **Native, not a web view.** Every component is a wxWidgets control with platform keyboard handling and accessibility.
- **Faithful to the spec.** It is built on the pinned OpenUI runtime and passes 59/59 conformance cases and 12/12 interaction cases. Its streaming matches the TypeScript reference on 704 of 704 states. It handles all 82 standard components: 71 render as native controls and 11 are data elements that their parent draws, with any remaining gaps listed per component.
- **Safe with untrusted output.** Size limits are fixed and tools need an allow-list. Mutations need confirmation and images need host approval. The renderer opens no file and makes no network request.
- **C++ and Python.** It is one shared library with a CMake package and a wxPython binding.

Linux x86-64 with wxGTK 3.2 is the verified platform.

Colours come from the desktop theme, so the same page follows light and dark themes and the system accent:

<table>
  <tr>
    <td><img src="docs/images/report-light.png" alt="The finished sales report in the Adwaita light theme on a pale grey page: three recessed metric tiles, a tinted warning callout, a bar chart, a form with blue primary, secondary, flat and destructive buttons, status tag pills and numbered steps."></td>
    <td><img src="docs/images/report-dark.png" alt="The same sales report in the Adwaita dark theme, with lighter tiles on a dark page and the callouts, tags and buttons recoloured to match."></td>
  </tr>
</table>

The page is [tools/screenshots/report.oui](tools/screenshots/report.oui), streamed 24 bytes at a time into a `RendererPanel`.

## Install

Each [release](https://github.com/AduAkorful/openui-wx/releases) carries a Linux SDK archive, with the C++ SDK, the offline Workbench and example hosts, and wxPython wheels for Ubuntu 26.04, Debian 13 and Ubuntu 24.04, each with its SHA-256 checksum. To try the Workbench, unpack the archive and run `bin/openuiwx_workbench`; see [Linux SDK archive](docs/packaging/linux-sdk.md) and [OpenUI WX for wxPython](docs/packaging/python-wheel.md).

## Build from source

```sh
sudo apt install build-essential cmake pkgconf libwxgtk3.2-dev libcurl4-openssl-dev libjson-c-dev
cmake --preset dev
cmake --build --preset dev
build/dev/apps/workbench/openuiwx_workbench
```

You also need Rust 1.85 or newer to build. The Workbench opens with a report streaming into a native preview: type into **Name** while it plays. To generate UI live, set `OPENAI_API_KEY` or `OPENROUTER_API_KEY` before launching, or point it at a local model. [Getting started](docs/getting-started.md)

## Use it in your application

```cmake
find_package(OpenUIWX 0.1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE OpenUIWX::Renderer)
```

```cpp
#include <openui/wx/renderer_panel.hpp>

auto* renderer = new openui::wx::RendererPanel(frame);
renderer->set_action_handler([](const openui::wx::ActionEvent& event) {
    send_follow_up(event.message, event.form_json);
});

const auto session = renderer->begin_stream();
for (const auto& chunk : model_output) renderer->append_chunk(session, chunk);
renderer->finish_stream(session);
```

From wxPython:

```python
from openui_wx import RendererPanel

panel = RendererPanel(frame, queries={"station_readings": read_station})
session = panel.begin_stream()
panel.append_chunk(session, chunk)
panel.finish_stream(session)
```

See [Embedding in C++](docs/guides/embedding-cpp.md) and [Using wxPython](docs/guides/python.md).

## What's in the repository

| Path | Contents |
| --- | --- |
| `include/openui/wx/` | The public C++ API |
| `src/core/` | Incremental UTF-8 stream (`OpenUIWX::Core`) |
| `src/renderer/` | The native renderer (`OpenUIWX::Renderer`) |
| `src/runtime/` | Rust adapter around the pinned `openui-lang` runtime |
| `apps/workbench/` | The Workbench developer application |
| `bindings/python/` | The wxPython binding |
| `examples/` | Example hosts in C++ and Python |
| `tests/` | Unit, smoke, conformance and installed-SDK tests |
| `docs/` | Documentation |

## Documentation

- [Getting started](docs/getting-started.md)
- [Architecture](docs/architecture.md)
- Guides: [C++](docs/guides/embedding-cpp.md), [host tools](docs/guides/host-tools.md), [custom components](docs/guides/custom-components.md), [wxPython](docs/guides/python.md), [Workbench](docs/workbench.md)
- Reference: [C++ API](docs/reference/cpp-api.md), [components](docs/components.md), [limits](docs/reference/limits.md)
- [Conformance](docs/conformance.md), [accessibility](docs/accessibility.md), [testing](docs/testing.md)
- [Building](docs/building.md), [Linux SDK archive](docs/packaging/linux-sdk.md), [Python wheel](docs/packaging/python-wheel.md)

## Contributing and security

See [CONTRIBUTING.md](CONTRIBUTING.md) for setting up a development build and the change process. Report vulnerabilities as described in [SECURITY.md](SECURITY.md). Changes are recorded in [CHANGELOG.md](CHANGELOG.md).

## License

OpenUI WX is released under the [MIT License](LICENSE). It builds on OpenUI and the `openui-lang` runtime, both MIT licensed. Third-party components and their licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

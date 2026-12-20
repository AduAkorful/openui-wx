# Building from source

OpenUI WX builds with CMake. The Rust runtime adapter is compiled by Cargo as part of the CMake build, so a single `cmake --build` produces everything.

## Requirements

| Tool | Version | Notes |
| --- | --- | --- |
| CMake | 3.27 or newer | |
| C++ compiler | C++20 | Verified with GCC 13, Clang 18 and Clang 21 |
| Rust and Cargo | 1.85 or newer (edition 2024) | Build time only. Verified with Rust 1.98. |
| wxWidgets | 3.2 | The core, base, adv and richtext libraries. The examples also need the UI action simulator. |
| libcurl and json-c | libcurl 7.85 or newer | Optional, for the Workbench live client |
| Python and wxPython | CPython 3.12 or newer, the distribution's wxPython 4.2 | Optional, for the Python binding |
| Xvfb | | Optional, for running native tests without a desktop |

On Debian 13, Ubuntu 24.04 or Ubuntu 26.04:

```sh
sudo apt install build-essential cmake pkgconf libwxgtk3.2-dev \
    libcurl4-openssl-dev libjson-c-dev python3-dev python3-wxgtk4.0 xvfb
```

Install Rust with [rustup](https://rustup.rs) or your distribution's `cargo` package if it is new enough.

## Build with presets

`CMakePresets.json` defines the common configurations. Each builds into `build/<preset>` and installs into `build/<preset>-sdk`.

| Preset | Purpose |
| --- | --- |
| `dev` | Debug build of the SDK, Workbench and tests, with warnings treated as errors |
| `dev-live` | `dev` plus the Workbench live client; fails if libcurl or json-c is missing |
| `sdk-only` | `dev` without the Workbench |
| `release` | Optimized SDK and Workbench |
| `linux-package` | The relocatable Linux SDK archive (see [Linux SDK archive](packaging/linux-sdk.md)) |

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
cmake --install build/dev
```

`cmake --workflow --preset dev` runs configure, build and test in one step. List all presets with `cmake --list-presets=all`.

## Build without presets

```sh
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug --parallel
cmake --install build/debug --prefix "$PWD/build/sdk"
```

## Options

| Option | Default | Effect |
| --- | --- | --- |
| `OPENUIWX_BUILD_RENDERER` | `ON` | Build the renderer and the Rust runtime. `OFF` builds only the core UTF-8 library. |
| `OPENUIWX_BUILD_WORKBENCH` | `ON` | Build the [Workbench](workbench.md). |
| `OPENUIWX_WORKBENCH_OPENAI` | `AUTO` | Build the Workbench live client. `AUTO` enables it when libcurl and json-c are found; `ON` requires them; `OFF` leaves it out. |
| `OPENUIWX_NATIVE_SMOKE` | `ON` | Build the wxWidgets smoke test (needs a display to run). |
| `OPENUIWX_WARNINGS_AS_ERRORS` | `OFF` | Treat compiler warnings in project targets as errors. The `dev` presets turn it on. |
| `OPENUIWX_CARGO_OFFLINE` | `OFF` | Build the Rust runtime from the local Cargo cache without network access. |
| `OPENUIWX_PACKAGE_LINUX` | `OFF` | Enable the Linux archive packaging rules. |
| `BUILD_TESTING` | `ON` | Build the test suite. |

Cargo always builds the runtime from the locked dependency versions in `src/runtime/Cargo.lock`. The first build downloads them; after that, `-DOPENUIWX_CARGO_OFFLINE=ON` builds without the network. The Rust adapter uses Cargo's development profile in every CMake configuration.

## Workbench live client

The live client needs libcurl 7.85 or newer with asynchronous DNS, and json-c with its CMake package. CMake prints `Workbench live generation enabled`, or names the missing package. On Debian and Ubuntu, install `libcurl4-openssl-dev` and `libjson-c-dev`. The Linux archive always ships the offline Workbench.

## Installed layout

`cmake --install` produces a self-contained SDK:

```
include/openui/wx/          public headers
lib/libopenuiwx_core.a      OpenUIWX::Core
lib/libopenuiwx_renderer.so OpenUIWX::Renderer (the Rust runtime is linked inside)
lib/cmake/OpenUIWX/         CMake package files
share/OpenUIWX/licenses/    the OpenUI WX license and notices for OpenUI, the Rust runtime and its dependencies
bin/openuiwx_workbench      only in the Linux archive build
```

Consumers use `find_package(OpenUIWX 0.1 CONFIG REQUIRED)` with `CMAKE_PREFIX_PATH` pointing at the SDK. If wxWidgets is not installed system-wide, pass the same `wxWidgets_CONFIG_EXECUTABLE` that built the SDK.

## Examples

Each example is a separate CMake project that builds against an installed SDK:

```sh
cmake -S examples/minimal -B build/minimal -DCMAKE_PREFIX_PATH="$PWD/build/dev-sdk"
cmake --build build/minimal --parallel
build/minimal/openuiwx_minimal_host
```

| Example | Shows |
| --- | --- |
| `examples/minimal` | A complete host that streams a program in three chunks, with a form and an action |
| `examples/data-inspector` | Custom native components and a read-only query over a CSV dataset |
| `examples/wxpython` | Python hosts: a streamed report, station queries and a confirmed write |

## Python binding

The binding builds against an installed SDK and the distribution's Python and wxPython:

```sh
cmake -S bindings/python -B build/wxpython -DCMAKE_PREFIX_PATH="$PWD/build/dev-sdk"
cmake --build build/wxpython --parallel
python3 examples/wxpython/report.py --binding-dir build/wxpython
```

To build an installable wheel, see [Python wheel](packaging/python-wheel.md).

## Other platforms

Linux x86-64 with wxGTK is the verified platform. The Rust adapter cross-compiles for `x86_64-pc-windows-msvc` and `aarch64-apple-darwin`, and the CMake build has Windows and macOS paths, but the C++ build and GUI tests have not been verified there.

`tools/verify-desktop.cmake` builds a fresh SDK, installs it to a temporary prefix, and builds and tests the independent hosts and the Workbench against it. Run it on the target machine with a desktop session.

On Windows x64, use an x64 Visual Studio developer shell, the MSVC Rust toolchain and a shared Unicode wxMSW build:

```powershell
$env:WXWIN = 'C:\wxWidgets-3.2.9'
$wxDlls = Join-Path $env:WXWIN 'lib\vc14x_x64_dll'
$env:PATH = "$wxDlls;$env:PATH"
cmake "-DOPENUIWX_VERIFY_CONFIGURE_ARGS=-DwxWidgets_LIB_DIR=$wxDlls" -P tools/verify-desktop.cmake
```

On macOS arm64, with Homebrew's wxWidgets 3.2 (the keyboard tests need Accessibility access for the terminal):

```sh
brew install wxwidgets@3.2
wx_config="$(brew --prefix wxwidgets@3.2)/bin/wx-config-3.2"
cmake "-DOPENUIWX_VERIFY_CONFIGURE_ARGS=-DwxWidgets_CONFIG_EXECUTABLE=$wx_config" \
  -P tools/verify-desktop.cmake
```

On Linux:

```sh
GDK_BACKEND=x11 xvfb-run -a cmake -P tools/verify-desktop.cmake
```

Each run prints its directory under `build/desktop-verification`. Set `OPENUIWX_VERIFY_OUTPUT` to choose another parent directory.

# C++ desktop verification

The verification command builds a fresh SDK and runs its CTest suite, installs it to a temporary prefix under the run directory, then builds and tests the independent C++ host and Workbench against that installed CMake package. The host checks streamed and batch output, Unicode splits, and form state. The Workbench tests keyboard delivery, focus, caret, submission, and offline trace replay. The run uses the bundled fixtures and requires a display that accepts native keyboard and mouse events.

Each run prints its directory under `build/desktop-verification`. The SDK prefix is `sdk`, and each CTest log is in its build directory under `Testing/Temporary/LastTest.log`. Use `OPENUIWX_VERIFY_OUTPUT` to select a different parent directory. Set `CMAKE_BUILD_PARALLEL_LEVEL` to control build concurrency.

| Target | Result |
| --- | --- |
| Linux x86-64 with wxGTK | Clean install and independent host procedure verified. |
| Windows x64 with wxMSW | Rust adapter cross-compiled for `x86_64-pc-windows-msvc`. C++ build and GUI verification pending. |
| macOS arm64 with wxOSX | Rust adapter cross-compiled for `aarch64-apple-darwin`. C++ build and GUI verification pending. |

## Windows x64

Use an interactive x64 Visual Studio developer shell, the x64 MSVC Rust toolchain, CMake 3.27 or newer, and a matching shared Unicode wxMSW build. Set `WXWIN` to the wxWidgets root and place the wxWidgets DLL directory on `PATH`. Extract the wxWidgets headers and Visual C++ x64 development archives into the same root. [wxWidgets release downloads](https://github.com/wxWidgets/wxWidgets/releases/tag/v3.2.9) · [CMake wxWidgets discovery](https://cmake.org/cmake/help/latest/module/FindwxWidgets.html)

```powershell
$env:WXWIN = 'C:\wxWidgets-3.2.9'
$wxDlls = Join-Path $env:WXWIN 'lib\vc14x_x64_dll'
$env:PATH = "$wxDlls;$env:PATH"
cmake "-DOPENUIWX_VERIFY_CONFIGURE_ARGS=-DwxWidgets_LIB_DIR=$wxDlls" -P tools/verify-desktop.cmake
```

## macOS arm64

Use an active desktop session with Apple Clang, a native arm64 Rust toolchain, CMake 3.27 or newer, and wxOSX. The example selects Homebrew's wxWidgets 3.2. The keyboard and mouse checks use simulated input. A macOS prompt for Accessibility access must be resolved in System Settings for the test launcher before those checks can run. [Homebrew wxWidgets 3.2](https://formulae.brew.sh/formula/wxwidgets@3.2) · [Apple Accessibility settings](https://support.apple.com/guide/mac-help/allow-accessibility-apps-to-access-your-mac-mh43185/mac)

```sh
brew install wxwidgets@3.2
wx_config="$(brew --prefix wxwidgets@3.2)/bin/wx-config-3.2"
cmake "-DOPENUIWX_VERIFY_CONFIGURE_ARGS=-DwxWidgets_CONFIG_EXECUTABLE=$wx_config" \
  -P tools/verify-desktop.cmake
```

## Linux x86-64

With wxGTK development libraries and Cargo available, run on X11 or under Xvfb.

```sh
GDK_BACKEND=x11 xvfb-run -a cmake -P tools/verify-desktop.cmake
```

The independent wxPython binding has its own Linux verification suite. See the [wxPython instructions](../README.md#run-the-wxpython-embedding-proof).

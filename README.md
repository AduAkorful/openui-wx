# OpenUI WX

OpenUI WX is an in-development C++20 SDK for rendering streamed OpenUI Lang in native wxWidgets applications. The initial implementation contains the bounded UTF-8 source stream and a wxWidgets display test. The parser and native renderer are upcoming milestones.

## Build and test

Use CMake 3.27+, a C++20 compiler, and wxWidgets 3.2 with the core and base modules. The Linux test was verified with Clang 21, wxGTK 3.2.9 and Xvfb.

```sh
cmake -S . -B build/dev-linux -DCMAKE_BUILD_TYPE=Debug
cmake --build build/dev-linux --parallel
xvfb-run -a ctest --test-dir build/dev-linux --output-on-failure
```

Run the same CTest command without `xvfb-run` when a working display is available. Use `-DOPENUIWX_NATIVE_SMOKE=OFF` to build and test the stream core without wxWidgets or a display.

See [build status](docs/BUILD_STATUS.md) and [upstream provenance](docs/UPSTREAM.md) for test results, version pins and open gates.

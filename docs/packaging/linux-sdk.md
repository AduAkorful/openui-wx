# OpenUI WX Linux SDK archive

This archive contains the OpenUI WX C++ SDK, the offline Workbench, and the source of two example host applications. It is built for Linux x86-64 and uses the distribution's shared wxGTK 3.2 libraries. The verified target is Ubuntu 26.04 with wxGTK 3.2.9.

## Contents

| Path | Contents |
| --- | --- |
| `include/openui/wx/` | Public C++ headers |
| `lib/` | `libopenuiwx_renderer.so` and `libopenuiwx_core.a` |
| `lib/cmake/OpenUIWX/` | CMake package for `find_package(OpenUIWX)` |
| `bin/openuiwx_workbench` | The offline Workbench |
| `share/OpenUIWX/examples/` | Example hosts and Workbench fixtures |
| `LICENSE` | The OpenUI WX MIT license |
| `share/OpenUIWX/licenses/` | The OpenUI WX license and third-party notices |

## Run the Workbench

Verify the checksum in the download directory, then unpack. On Ubuntu 26.04, install the runtime dependency `libwxgtk3.2-1t64`.

```sh
sha256sum -c OpenUIWX-0.1.0-linux-x86_64.tar.gz.sha256
tar -xzf OpenUIWX-0.1.0-linux-x86_64.tar.gz
cd OpenUIWX-0.1.0-linux-x86_64
./bin/openuiwx_workbench
```

The Workbench opens with a bundled report streaming into the native preview. Pause playback, click into **Name**, and press **F6** to deliver the next chunk while you type. It runs without Cargo, Node.js, Python, network access or model credentials.

To replay a saved trace and check every event automatically (needs a display; use Xvfb on a headless machine):

```sh
./bin/openuiwx_workbench --check-trace share/OpenUIWX/examples/workbench/source-v1.ouwxtrace
```

## Build a host against the SDK

Install `libwxgtk3.2-dev`, CMake 3.27 or newer and a C++20 compiler. From the archive root:

```sh
cmake -S share/OpenUIWX/examples/minimal -B build/minimal -DCMAKE_PREFIX_PATH="$PWD"
cmake --build build/minimal --parallel
build/minimal/openuiwx_minimal_host
```

The minimal host streams a program in three chunks; edit the name while it arrives, then press **Record name** to see the action delivered to the host. Run its automated check with:

```sh
GDK_BACKEND=x11 xvfb-run -a ctest --test-dir build/minimal --output-on-failure
```

`share/OpenUIWX/examples/data-inspector` builds the same way and shows custom native components driven by a host query.

In your own project:

```cmake
find_package(OpenUIWX 0.1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE OpenUIWX::Renderer)
```

## Third-party notices

`share/OpenUIWX/licenses` holds the OpenUI WX license, the OpenUI and runtime notices, the Rust standard library notices, the Cargo dependency inventory with each dependency's license, and the wxGTK copyright and license. wxGTK and other system libraries remain distribution dependencies.

## Building the archive

From a source checkout with the SDK build requirements, Rust (including the standard library license files shipped with the toolchain) and Python 3:

```sh
cmake --workflow --preset linux-package
```

or, step by step:

```sh
cmake -S . -B build/linux-package -DCMAKE_BUILD_TYPE=Release \
  -DOPENUIWX_PACKAGE_LINUX=ON -DBUILD_TESTING=OFF
cmake --build build/linux-package --parallel
cpack --config build/linux-package/CPackConfig.cmake -B dist
```

If wxGTK is installed in a development sysroot, pass its copyright file with `-DOPENUIWX_WX_COPYRIGHT=/path/to/copyright`. With a populated Cargo cache, add `-DOPENUIWX_CARGO_OFFLINE=ON`. The packaging step reads the resolved Cargo metadata offline.

# OpenUI WX Linux archive

The archive contains the C++ SDK, the standalone offline Workbench, and source for two independent C++ examples. The verified build targets Ubuntu 26.04.1 x86-64 with wxGTK 3.2.9. It uses the distribution's shared libraries.

## Run the Workbench

Verify the SHA-256 sidecar in the download directory before unpacking. On Ubuntu 26.04, install the runtime dependency `libwxgtk3.2-1t64` and open the Workbench from the unpacked archive in a desktop session.

```sh
sha256sum -c OpenUIWX-0.1.0-linux-x86_64.tar.gz.sha256
tar -xzf OpenUIWX-0.1.0-linux-x86_64.tar.gz
cd OpenUIWX-0.1.0-linux-x86_64
./bin/openuiwx_workbench
```

The Workbench opens the bundled report. Pause playback, then press **F6** to step the stream while editing the **Name** field. The offline archive runs without Cargo, Node.js, Python, or model credentials. For an automated replay of a saved fixture, run the following command from the archive root. It requires a display, including Xvfb on Linux.

```sh
./bin/openuiwx_workbench --check-trace share/OpenUIWX/examples/workbench/source-v1.ouwxtrace
```

## Build an independent host

Install `libwxgtk3.2-dev`, CMake 3.27 or newer, and a C++20 compiler. In a shell at the archive root, configure a separate host build against the unpacked SDK.

```sh
cmake -S share/OpenUIWX/examples/minimal -B build/minimal -DCMAKE_PREFIX_PATH="$PWD"
cmake --build build/minimal --parallel
GDK_BACKEND=x11 xvfb-run -a ctest --test-dir build/minimal --output-on-failure
```

Launch `build/minimal/openuiwx_minimal_host` for the interactive demo. The `share/OpenUIWX/examples/data-inspector` directory builds the offline sensor explorer using the same CMake command with a different source and build directory.

## Dependency notices

`share/OpenUIWX/licenses` contains the OpenUI and runtime notices, Rust standard-library notices, the target-specific Cargo dependency inventory and license files, and the wxGTK package's copyright and license text. The Cargo lock file records registry checksums. wxGTK and the rest of the system libraries remain distribution dependencies.

## Rebuild the archive

From the source checkout, install the SDK build dependencies, Cargo and Rust, and Python 3. Include the Rust standard-library license documentation supplied with the toolchain. Configure the optional CPack target and build it before invoking CPack.

```sh
cmake -S . -B build/linux-package -DCMAKE_BUILD_TYPE=Release \
  -DOPENUIWX_PACKAGE_LINUX=ON -DBUILD_TESTING=OFF
cmake --build build/linux-package --parallel
cpack --config build/linux-package/CPackConfig.cmake -B dist
```

If wxGTK is installed in a development sysroot, pass its copyright file with `-DOPENUIWX_WX_COPYRIGHT=/path/to/copyright`. For an existing offline Cargo cache, set `-DOPENUIWX_CARGO_OFFLINE=ON`. The package step itself reads the resolved Cargo metadata offline.

# OpenUI WX Python wheel

The wheel includes the same C++ renderer as the Linux SDK archive, the wxPython bridge, and three offline examples with their fixtures and verification scripts.

Each wheel is built for one distro's Python and links that distro's shared wxGTK libraries, so it is used with the same distro's wxPython package. Three verified x86-64 wheels are available:

| Distro | Python | wxPython | wxGTK | Wheel |
| --- | --- | --- | --- | --- |
| Ubuntu 26.04 | 3.14 | 4.2.4 | 3.2.9 | `openui_wx-0.1.0-cp314-cp314-linux_x86_64.whl` |
| Debian 13 | 3.13 | 4.2.3 | 3.2.8 | `openui_wx-0.1.0-cp313-cp313-linux_x86_64.whl` |
| Ubuntu 24.04 | 3.12 | 4.2.1 | 3.2.4 | `openui_wx-0.1.0-cp312-cp312-linux_x86_64.whl` |

pip's `linux_x86_64` tag does not name the distro, so pick the wheel by distro rather than by Python version alone. On import, the extension checks that wxPython reports the same wxWidgets release series and that wxPython and the renderer resolve the same loaded wxGTK libraries. Python 3.10 and 3.11 are not covered: Ubuntu 22.04 ships wxWidgets 3.0, and Debian 12's CMake is older than the build requires.

## Install and run

Install the matched distro packages, create a virtual environment with access to the system wxPython installation, and install the wheel from a directory containing the verified archive and checksum.

```sh
sudo apt install python3-venv python3-wxgtk4.0
wheel=openui_wx-0.1.0-cp314-cp314-linux_x86_64.whl  # cp313 on Debian 13, cp312 on Ubuntu 24.04
sha256sum -c "$wheel.sha256"
python3 -m venv --system-site-packages .venv
.venv/bin/python -m pip install --no-index --no-deps "$wheel"
```

The wheel supplies the OpenUI renderer library through a relative loader path. Use the matching distro wxPython installation, which is an external dependency of the wheel. Other distros and Python builds need their own wheel and verification.

Launch any of the three examples in a desktop session. They use bundled fixtures or in-memory data and require no model credentials.

```sh
.venv/bin/python -m openui_wx_examples.report
.venv/bin/python -m openui_wx_examples.stations
.venv/bin/python -m openui_wx_examples.notes
```

The SDK API remains available directly as `from openui_wx import RendererPanel`. See the [embedding guide](STREAMING.md#python-native-components) for custom widget registration and Python providers.

## Verification from the installed wheel

On Linux X11, execute the following commands. Xvfb provides an isolated display for the native tests. The last check exercises the ABI rejection behavior before widget pointers are exchanged.

```sh
GDK_BACKEND=x11 xvfb-run -a .venv/bin/python -m openui_wx_examples.report --verify
GDK_BACKEND=x11 xvfb-run -a .venv/bin/python -m openui_wx_examples.verify_queries
GDK_BACKEND=x11 xvfb-run -a .venv/bin/python -m openui_wx_examples.verify_queries --consume-destroy
GDK_BACKEND=x11 xvfb-run -a .venv/bin/python -m openui_wx_examples.verify_mutations
.venv/bin/python -m openui_wx_examples.verify_abi
```

## Build the wheel from source

Build and unpack the matching [Linux SDK archive](LINUX_PACKAGE.md) first. Use the distro's Python and wxGTK development packages, CPython development headers, C++20 compiler, CMake 3.27 or newer, Make, and the Python `build` and scikit-build-core packaging tools. On Ubuntu 26.04 the packaging tools are available as `python3-build` and `python3-scikit-build-core`. The wheel build resolves the already installed SDK and its complete license directory.

```sh
sdk="$(realpath OpenUIWX-0.1.0-linux-x86_64)"
CMAKE_GENERATOR="Unix Makefiles" python3 -m build --wheel --no-isolation \
  -C"cmake.define.OpenUIWX_DIR=$sdk/lib/cmake/OpenUIWX" \
  -C"cmake.define.OPENUIWX_WHEEL_NOTICES=$sdk/share/OpenUIWX/licenses"
(cd dist && sha256sum openui_wx-0.1.0-cp314-cp314-linux_x86_64.whl \
  > openui_wx-0.1.0-cp314-cp314-linux_x86_64.whl.sha256)
```

### Build for another distro without root or containers

`tools/wheels/build-distro-wheel.sh` builds and verifies a wheel inside another distro's root folder, created without root by `mmdebstrap --mode=unshare`. It runs the build in a `bwrap` sandbox with no network access, using the host's Rust toolchain and Cargo cache. The sandbox builds the SDK and the wheel against that distro's own libraries, installs the wheel into a clean environment, and runs the five installed-wheel checks. The script's header lists the packages the root needs. The `PYWHEELS` folder holds the `build` and `scikit-build-core` 0.11.6 wheels with their dependencies, for example from `pip download build scikit-build-core==0.11.6 --only-binary=:all: -d pywheels`.

```sh
tools/wheels/build-distro-wheel.sh roots/debian13 pywheels dist
```

The dependency inventory and license texts are installed under `openui_wx.libs/licenses`. The wheel's renderer and native extension stay within the Python environment when the virtual environment is removed.

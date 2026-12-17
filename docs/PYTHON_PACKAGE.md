# OpenUI WX Python wheel

The wheel includes the same C++ renderer as the Linux SDK archive, the wxPython bridge, and three offline examples with their fixtures and verification scripts.

The verified wheel targets Ubuntu 26.04.1 x86-64, CPython 3.14.4, wxPython Phoenix 4.2.4, and wxGTK 3.2.9. It uses the distro's shared wxGTK libraries and its corresponding wxPython build. The extension checks that wxPython and the renderer resolve the same wxWidgets dependency tree before mounting a control.

## Install and run

Install the matched distro packages, create a virtual environment with access to the system wxPython installation, and install the wheel from a directory containing the verified archive and checksum.

```sh
sudo apt install python3-venv python3-wxgtk4.0
sha256sum -c openui_wx-0.1.0-cp314-cp314-linux_x86_64.whl.sha256
python3 -m venv --system-site-packages .venv
.venv/bin/python -m pip install --no-index --no-deps \
  openui_wx-0.1.0-cp314-cp314-linux_x86_64.whl
```

The wheel supplies the OpenUI renderer library through a relative loader path. Use the matching distro wxPython installation, which is an external dependency of the wheel. The native binding has a Linux-specific ABI tag. Other CPython versions and distro builds require their own wheel and verification.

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

The dependency inventory and license texts are installed under `openui_wx.libs/licenses`. The wheel's renderer and native extension stay within the Python environment when the virtual environment is removed.

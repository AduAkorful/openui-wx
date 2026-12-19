# OpenUI WX for wxPython

`openui-wx` renders streamed [OpenUI Lang](https://github.com/thesysdev/openui) as native wxWidgets controls inside wxPython applications. The wheel contains the C++ renderer, the wxPython bridge, and three offline examples.

## Choosing a wheel

Each wheel is built for one distribution's Python and links that distribution's shared wxGTK, so it must be used with the same distribution's wxPython package.

| Distribution | Python | wxPython | wxGTK | Wheel |
| --- | --- | --- | --- | --- |
| Ubuntu 26.04 | 3.14 | 4.2.4 | 3.2.9 | `openui_wx-0.1.0-cp314-cp314-linux_x86_64.whl` |
| Debian 13 | 3.13 | 4.2.3 | 3.2.8 | `openui_wx-0.1.0-cp313-cp313-linux_x86_64.whl` |
| Ubuntu 24.04 | 3.12 | 4.2.1 | 3.2.4 | `openui_wx-0.1.0-cp312-cp312-linux_x86_64.whl` |

pip's `linux_x86_64` tag does not name the distribution, so choose by distribution, not only by Python version. On import, the extension checks that wxPython reports the same wxWidgets release and that wxPython and the renderer load the same wxGTK libraries, and refuses to load otherwise. Python 3.10 and 3.11 are not covered: Ubuntu 22.04 ships wxWidgets 3.0, and Debian 12's CMake is too old for the build.

## Install

```sh
sudo apt install python3-venv python3-wxgtk4.0
wheel=openui_wx-0.1.0-cp314-cp314-linux_x86_64.whl   # cp313 on Debian 13, cp312 on Ubuntu 24.04
sha256sum -c "$wheel.sha256"
python3 -m venv --system-site-packages .venv
.venv/bin/python -m pip install --no-index --no-deps "$wheel"
```

The virtual environment needs `--system-site-packages` so it can see the distribution's wxPython. The renderer library ships inside the wheel; wxGTK and wxPython remain distribution dependencies.

## Run the examples

They use bundled data and need no model credentials:

```sh
.venv/bin/python -m openui_wx_examples.report     # streamed report with a custom gauge
.venv/bin/python -m openui_wx_examples.stations   # query provider feeding a table and chart
.venv/bin/python -m openui_wx_examples.notes      # confirmed write
```

## Use it

```python
from openui_wx import RendererPanel

panel = RendererPanel(parent, queries={"station_readings": read_station})
session = panel.begin_stream()
panel.append_chunk(session, source_bytes)
panel.finish_stream(session)
```

See the [Python guide](../guides/python.md) for queries, mutations, custom components and accessibility.

## Verify an installed wheel

On Linux with X11 or Xvfb:

```sh
GDK_BACKEND=x11 xvfb-run -a .venv/bin/python -m openui_wx_examples.report --verify
GDK_BACKEND=x11 xvfb-run -a .venv/bin/python -m openui_wx_examples.verify_queries
GDK_BACKEND=x11 xvfb-run -a .venv/bin/python -m openui_wx_examples.verify_queries --consume-destroy
GDK_BACKEND=x11 xvfb-run -a .venv/bin/python -m openui_wx_examples.verify_mutations
.venv/bin/python -m openui_wx_examples.verify_abi
```

The last check confirms that a mismatched wxWidgets is rejected before any widget pointer is exchanged.

## Build a wheel

Build and unpack the matching [Linux SDK archive](linux-sdk.md) first. Then, with the distribution's Python and wxGTK development packages, a C++20 compiler, CMake 3.27 or newer, Make, and the `build` and `scikit-build-core` packaging tools (`python3-build` and `python3-scikit-build-core` on Ubuntu 26.04):

```sh
sdk="$(realpath OpenUIWX-0.1.0-linux-x86_64)"
CMAKE_GENERATOR="Unix Makefiles" python3 -m build --wheel --no-isolation \
  -C"cmake.define.OpenUIWX_DIR=$sdk/lib/cmake/OpenUIWX" \
  -C"cmake.define.OPENUIWX_WHEEL_NOTICES=$sdk/share/OpenUIWX/licenses"
```

### For another distribution, without root or containers

`tools/wheels/build-distro-wheel.sh` builds and verifies a wheel inside another distribution's root folder, created without root by `mmdebstrap --mode=unshare`. It runs in a `bwrap` sandbox with no network access, using the host's Rust toolchain and Cargo cache. Inside, it builds the SDK and the wheel against that distribution's libraries, installs the wheel into a clean environment and runs the five checks above. The script's header lists the packages the root needs.

```sh
pip download build scikit-build-core==0.11.6 --only-binary=:all: -d pywheels
tools/wheels/build-distro-wheel.sh roots/debian13 pywheels dist
```

## Licenses

The wheel installs the dependency inventory and license texts under `openui_wx.libs/licenses`.

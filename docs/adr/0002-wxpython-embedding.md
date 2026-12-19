# ADR 0002: Embed the installed C++ renderer in wxPython

**Status:** Accepted for Linux

## Context

Python hosts should be able to use the renderer without a second implementation. wxPython (Phoenix) wraps wxWidgets with SIP. Generating SIP bindings for `RendererPanel` would tie the binding to SIP's build and to wxPython's internal headers, and every renderer type would need a Python wrapper.

## Decision

Build a small CPython extension against the installed OpenUI WX CMake package and the distribution's wxPython development headers.

- Use Phoenix's `wxPyConvertWrappedPtr` to get the C++ `wxPanel` behind a live wxPython panel, and mount the SDK's `RendererPanel` inside it as a C++ child. The object the host puts in its sizer is an ordinary `wx.Panel`; no SIP wrapper is created for the renderer.
- The host creates the single `wx.App` and owns the event loop. wxWidgets parent ownership destroys the renderer.
- A child-owned lifetime guard invalidates the native handle when the window is destroyed, independently of destroy-event propagation. Releasing the Python capsule only drops its reference.
- On import, check that wxPython reports the same wxWidgets version as the SDK, and that wxPython, the binding and the renderer all resolve the same wxGTK core and base libraries. Refuse to load otherwise, before any widget pointer is exchanged.
- Run query and mutation providers in a bounded Python worker pool and deliver results on the GUI thread through the same C++ tool broker. Mutations require native confirmation first.
- Implement Python custom components on the C++ native component registry. The mount keeps the exact Python control wrapper alive until the child is destroyed, and registry callbacks hold only a weak reference to the Python panel.

## Consequences

- One renderer serves both C++ and Python hosts, with the same behavior and tests.
- The binding depends on the Linux C++ ABI and a matched, shared distribution build of wxGTK and wxPython. A wxPython wheel from PyPI, which bundles its own wxWidgets, is rejected by the import check.
- Each distribution needs its own wheel. Wheels are built and verified for Ubuntu 26.04 (CPython 3.14), Debian 13 (3.13) and Ubuntu 24.04 (3.12).
- macOS, Windows and other Python and wxWidgets combinations need their own ABI and lifecycle verification.

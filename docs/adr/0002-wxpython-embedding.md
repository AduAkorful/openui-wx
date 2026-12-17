# 0002 Embed the installed renderer in wxPython on Linux

**Status** — Verified as an M6 embedding proof on Ubuntu 26.04.1 x86-64 with CPython 3.14.4, Phoenix 4.2.4, wxGTK 3.2.9, and Clang 21. The test used Xvfb with the X11 backend.

Build the optional extension against the installed OpenUI WX CMake package and the wxPython development headers from the same distribution. Use Phoenix's `wxPyConvertWrappedPtr` to obtain the host panel from a live wxPython wrapper. Mount the existing SDK `RendererPanel` as a C++ child. The Python object the host adds to its sizer is an ordinary `wx.Panel`. The bridge avoids constructing a SIP wrapper for the renderer itself. The host creates the one `wx.App`, owns the event loop, and destroys the preview through wxWidgets parent ownership. [Phoenix extension API](https://github.com/wxWidgets/Phoenix/blob/master/wx/include/wxPython/wxpy_api.h) · [wx.App documentation](https://docs.wxpython.org/wx.App.html)

An import check compares the wxWidgets version and requires wxPython, the bridge, and the installed renderer to resolve the same wxGTK core and wxBase symbols through their respective ELF dependency trees. This depends on the Linux C++ ABI and the matched shared distro build. Use the distribution packages or a deliberately matched source build. A bundled wxPython wheel may load a second wxWidgets copy. The application rejects incompatible imports before exchanging widget pointers.

A child-owned lifetime guard invalidates the native handle independently of destroy-event propagation. Releasing the Python capsule only drops its reference to that handle. All renderer operations require the wx GUI thread, and the bridge uses synchronous calls for this bounded offline stream. The action readout gives Python the last unconsumed event and does not store Python callbacks in the C++ renderer.

The independent host uses the Workbench's quarterly report source. Verification sends native keystrokes, inserts the banner during the stream, confirms widget identity, focus, caret, and edits, submits the form, and checks session isolation, cancellation, stale session IDs, worker-thread rejection, and teardown with a consumed destroy event. Both hosts render through the same native widget layer and Rust runtime.

Python tool providers, Python custom component factories, and wheels remain future work. macOS, Windows, and other Python and wxWidgets combinations require their own ABI and lifecycle verification.

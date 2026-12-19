"""Check that the bridge rejects unsupported ABI conditions before mounting."""

from importlib import import_module
import sys
from unittest.mock import patch

import wx
import wx._core
import wx.siplib

if len(sys.argv) > 1:
    sys.path.insert(0, sys.argv[1])


def expect_import_error(message: str) -> None:
    try:
        import_module("_openui_wx")
    except ImportError as error:
        if message in str(error):
            return
        raise
    raise RuntimeError("The extension accepted an incompatible wxPython setup.")


major, minor = wx.wxWidgets_version.split()[-1].split(".")[:2]
with patch.object(wx, "wxWidgets_version", "wxWidgets 0.0.0"):
    expect_import_error("wxWidgets version")
with patch.object(wx, "wxWidgets_version", f"wxWidgets {major}.{int(minor) + 1}.0"):
    expect_import_error("wxWidgets version")
with patch.object(wx._core, "__file__", wx.siplib.__file__):
    expect_import_error("same shared wxGTK")
# A wxPython built against an earlier patch release of the same series is accepted.
with patch.object(wx, "wxWidgets_version", f"wxWidgets {major}.{minor}.0"):
    import_module("_openui_wx")

"""Native OpenUI streaming panel for an ABI-compatible Linux wxPython host."""

from enum import IntEnum
import json

import wx

import _openui_wx as _native


class UpdateResult(IntEnum):
    APPLIED = 0
    STALE_SESSION = 1
    CLOSED = 2
    BYTE_LIMIT = 3
    INVALID_UTF8 = 4
    TRUNCATED_UTF8 = 5
    RUNTIME_FAILURE = 6
    WRONG_THREAD = 7
    BUSY = 8
    TOOL_REJECTED = 9


class RendererPanel(wx.Panel):
    """wxPython container for the SDK renderer, owned by the wx window tree.

    Call the stream methods on the GUI thread. Worker threads can post bytes
    with wx.CallAfter, passing the session returned by begin_stream.
    """

    def __init__(self, parent: wx.Window):
        if not wx.IsMainThread() or not wx.GetApp():
            raise RuntimeError("An active wx.App and its GUI thread are required.")
        if not isinstance(parent, wx.Window) or not parent:
            raise TypeError("Expected a live wx.Window parent.")
        super().__init__(parent)
        self._mount = _native.attach(self)

    def begin_stream(self) -> int:
        return _native.begin(self._mount)

    def append_chunk(self, session: int, chunk: bytes) -> UpdateResult:
        return UpdateResult(_native.append(self._mount, session, chunk))

    def finish_stream(self, session: int) -> UpdateResult:
        return UpdateResult(_native.finish(self._mount, session))

    def cancel_stream(self, session: int) -> UpdateResult:
        return UpdateResult(_native.cancel(self._mount, session))

    def state(self) -> dict | None:
        """Copy the current store, which can contain user-entered data."""
        snapshot = _native.state_json(self._mount)
        return json.loads(snapshot) if snapshot is not None else None

    def take_action(self) -> dict | None:
        """Consume the latest unhandled native action, if one is available."""
        return _native.take_action(self._mount)

"""Native OpenUI streaming panel for an ABI-compatible Linux wxPython host."""

from collections.abc import Callable, Mapping
from concurrent.futures import Future, ThreadPoolExecutor
from enum import IntEnum
import json
import weakref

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


QueryProvider = Callable[[dict], object]
_QUERY_WORKERS = 4
_TOOL_RESULT_LIMIT = 1024 * 1024


def _run_query(provider: QueryProvider, arguments_json: str) -> bytes | None:
    try:
        result = provider(json.loads(arguments_json))
        encoded = json.dumps(result, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode("utf-8")
        if len(encoded) <= _TOOL_RESULT_LIMIT:
            return encoded
    except Exception:
        # Report a normal broker failure without passing exception details into OpenUI.
        pass
    return None


class _Queries:
    def __init__(self, panel: "RendererPanel", providers: dict[str, QueryProvider]):
        self.owner = weakref.ref(panel)
        self.mount = panel._mount
        self.providers = providers
        self.workers = ThreadPoolExecutor(max_workers=_QUERY_WORKERS, thread_name_prefix="openui-query")
        self.jobs: dict[tuple[int, int], Future[bytes | None]] = {}
        self.session: int | None = None
        self.closed = False
        self.polling = False
        # Own the timer independently so it can detect native teardown even
        # when a host consumes the panel's destroy event.
        self.timer = wx.Timer()
        self.timer.Bind(wx.EVT_TIMER, self.poll)
        panel.Bind(wx.EVT_WINDOW_DESTROY, self.on_destroy)

    def start(self, session: int) -> None:
        self.session = session
        self.timer.Start(50)

    def clear_session(self) -> None:
        self.session = None
        for future in self.jobs.values():
            future.cancel()

    def close(self) -> None:
        if self.closed:
            return
        self.closed = True
        self.timer.Stop()
        self.timer.Unbind(wx.EVT_TIMER)
        self.clear_session()
        self.workers.shutdown(wait=False, cancel_futures=True)
        self.jobs.clear()

    def on_destroy(self, event: wx.WindowDestroyEvent) -> None:
        if event.GetEventObject() is self.owner():
            self.close()
        event.Skip()

    def poll(self, _event: wx.TimerEvent) -> None:
        if self.closed or self.polling:
            return
        self.polling = True
        try:
            if not _native.alive(self.mount):
                self.close()
                return
            self.tick()
        finally:
            self.polling = False

    def tick(self) -> None:
        session = self.session
        for key, future in list(self.jobs.items()):
            if key[0] != session:
                future.cancel()
                # Running obsolete work still occupies a worker slot.
                if future.done():
                    del self.jobs[key]
            elif future.done():
                payload = None if future.cancelled() or future.exception() is not None else future.result()
                # The broker rejects retired IDs. An empty poll can also mean
                # the renderer is busy, so only a completion settles this job.
                status = _native.complete_query(self.mount, *key, payload)
                if self.closed or session != self.session:
                    return
                if status == UpdateResult.TOOL_REJECTED and payload is not None:
                    # Python can encode values that the broker's JSON parser
                    # rejects. Settle a still-current request as a failure.
                    status = _native.complete_query(self.mount, *key, None)
                    if self.closed or session != self.session:
                        return
                if status != UpdateResult.BUSY:
                    del self.jobs[key]

        if session is None:
            if not self.jobs:
                self.timer.Stop()
            return
        pending = _native.poll_queries(self.mount, session)
        if self.closed or session != self.session:
            return
        for request_id, name, args in pending:
            if len(self.jobs) >= _QUERY_WORKERS:
                break
            key = (session, request_id)
            if key not in self.jobs:
                self.jobs[key] = self.workers.submit(_run_query, self.providers[name], args)


class RendererPanel(wx.Panel):
    """wxPython container for the SDK renderer, owned by the wx window tree.

    Call the stream methods on the GUI thread. Worker threads can post bytes
    with wx.CallAfter, passing the session returned by begin_stream. Pass
    named query functions as queries. They receive a dict and return a
    JSON-compatible value on a worker thread without touching wx objects.
    """

    def __init__(self, parent: wx.Window, *, queries: Mapping[str, QueryProvider] | None = None):
        if not wx.IsMainThread() or not wx.GetApp():
            raise RuntimeError("An active wx.App and its GUI thread are required.")
        if not isinstance(parent, wx.Window) or not parent:
            raise TypeError("Expected a live wx.Window parent.")
        providers = dict(queries) if queries is not None else {}
        if any(not isinstance(name, str) or not name or "\0" in name or not callable(provider)
               for name, provider in providers.items()):
            raise ValueError("Queries require nonempty names and callable providers.")
        super().__init__(parent)
        self._mount = _native.attach(self, tuple(providers))
        self._queries = _Queries(self, providers) if providers else None

    def begin_stream(self) -> int:
        session = _native.begin(self._mount)
        if self._queries:
            self._queries.clear_session()
        return session

    def append_chunk(self, session: int, chunk: bytes) -> UpdateResult:
        return UpdateResult(_native.append(self._mount, session, chunk))

    def finish_stream(self, session: int) -> UpdateResult:
        result = UpdateResult(_native.finish(self._mount, session))
        if result == UpdateResult.APPLIED and self._queries:
            self._queries.start(session)
        return result

    def cancel_stream(self, session: int) -> UpdateResult:
        result = UpdateResult(_native.cancel(self._mount, session))
        if result == UpdateResult.APPLIED and self._queries:
            self._queries.clear_session()
        return result

    def diagnostics(self) -> list[tuple[str, str]]:
        """Copy the renderer's current (diagnostic code, statement) pairs."""
        return _native.diagnostics(self._mount)

    def state(self) -> dict | None:
        """Copy the current store, which can contain user-entered data."""
        snapshot = _native.state_json(self._mount)
        return json.loads(snapshot) if snapshot is not None else None

    def take_action(self) -> dict | None:
        """Consume the latest unhandled native action, if one is available."""
        return _native.take_action(self._mount)

"""Native OpenUI streaming panel for an ABI-compatible Linux wxPython host."""

from collections.abc import Callable, Mapping
from concurrent.futures import Future, ThreadPoolExecutor
from dataclasses import dataclass
from enum import IntEnum
import json
import weakref

import wx
import wx.siplib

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


@dataclass(frozen=True)
class MutationProvider:
    """A write function and a host-supplied description of its affected resource."""

    resource: str
    perform: Callable[[dict], object]


class NativePropertyType(IntEnum):
    STRING = 1
    NUMBER = 2
    BOOLEAN = 3


NativeValue = str | float | bool | None


@dataclass(frozen=True)
class NativeProperty:
    name: str
    type: NativePropertyType
    required: bool = True


@dataclass(frozen=True)
class NativeComponent:
    """Schema and GUI-thread callbacks for one host-registered native control."""

    name: str
    properties: tuple[NativeProperty, ...]
    create: Callable[[wx.Panel], wx.Window]
    update: Callable[[wx.Window, tuple[NativeValue, ...]], None]


_TOOL_WORKERS = 4
_REVIEW_LIMIT = 4096
_TOOL_RESULT_LIMIT = 1024 * 1024


def _run_tool(provider: QueryProvider, arguments_json: str) -> bytes | None:
    try:
        result = provider(json.loads(arguments_json))
        encoded = json.dumps(result, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode("utf-8")
        if len(encoded) <= _TOOL_RESULT_LIMIT:
            return encoded
    except Exception:
        # Report a normal broker failure without passing exception details into OpenUI.
        pass
    return None


class _Tools:
    def __init__(self, panel: "RendererPanel", queries: dict[str, QueryProvider],
                 mutations: dict[str, MutationProvider]):
        self.owner = weakref.ref(panel)
        self.mount = panel._mount
        self.queries = queries
        self.mutations = mutations
        self.write_job: Future[bytes | None] | None = None
        self.prompt: wx.Dialog | None = None
        self.decision: tuple[tuple[int, int], bool] | None = None
        self.workers = ThreadPoolExecutor(max_workers=_TOOL_WORKERS, thread_name_prefix="openui-tool")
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
        self.decision = None
        if self.prompt and self.prompt.IsModal():
            self.prompt.EndModal(wx.ID_NO)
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
        self.write_job = None

    def on_destroy(self, event: wx.WindowDestroyEvent) -> None:
        if event.GetEventObject() is self.owner():
            self.close()
        event.Skip()

    def poll(self, _event: wx.TimerEvent) -> None:
        if self.closed:
            return
        if not _native.alive(self.mount):
            self.close()
            return
        if self.polling:
            return
        self.polling = True
        try:
            self.tick()
        finally:
            self.polling = False

    def tick(self) -> None:
        session = self.session
        if self.write_job is not None and self.write_job.done():
            self.write_job = None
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
                status = _native.complete_tool(self.mount, *key, payload)
                if self.closed or session != self.session:
                    return
                if status == UpdateResult.TOOL_REJECTED and payload is not None:
                    # Python can encode values that the broker's JSON parser
                    # rejects. Settle a still-current request as a failure.
                    status = _native.complete_tool(self.mount, *key, None)
                    if self.closed or session != self.session:
                        return
                if status != UpdateResult.BUSY:
                    del self.jobs[key]

        if session is None:
            if not self.jobs:
                self.timer.Stop()
            return
        pending = _native.poll_tools(self.mount, session)
        if self.closed or session != self.session:
            return
        for request_id, name, args, mutation, confirmed in pending:
            if len(self.jobs) >= _TOOL_WORKERS:
                break
            key = (session, request_id)
            if key in self.jobs:
                continue
            if mutation:
                if not confirmed and self.write_job is None:
                    self.offer_write(key, name, args)
                    # Confirmation can run a nested GUI loop. Refresh the snapshot.
                    return
                continue
            self.jobs[key] = self.workers.submit(_run_tool, self.queries[name], args)

    def active(self, session: int) -> bool:
        return not self.closed and self.session == session and _native.alive(self.mount)

    def offer_write(self, key: tuple[int, int], name: str, args: str) -> None:
        session, _ = key
        provider = self.mutations[name]
        if not self.decision or self.decision[0] != key:
            approved = self.review_write(name, provider.resource, args)
            if not self.active(session):
                return
            self.decision = (key, approved)

        approved = self.decision[1]
        status = _native.confirm_mutation(self.mount, *key, approved)
        if not self.active(session) or status == UpdateResult.BUSY:
            return
        self.decision = None
        if approved and status == UpdateResult.APPLIED:
            self.write_job = self.workers.submit(_run_tool, provider.perform, args)
            self.jobs[key] = self.write_job

    def review_write(self, name: str, resource: str, args: str) -> bool:
        # Escape control and directional characters and decline if a complete
        # review would exceed the display budget.
        if len(args) + len(resource) + len(name) > _REVIEW_LIMIT:
            return False
        details = json.dumps(json.loads(args), indent=2, ensure_ascii=True)
        tool = json.dumps(name, ensure_ascii=True)
        target = json.dumps(resource, ensure_ascii=True)
        preview_text = f"Resource {target}\nTool {tool}\n\n{details}"
        if len(preview_text) > _REVIEW_LIMIT:
            return False
        parent = self.owner()
        if not parent:
            return False
        dialog = wx.Dialog(parent, title="Confirm write", name="openui-confirm-write",
                           style=wx.DEFAULT_DIALOG_STYLE | wx.RESIZE_BORDER)
        self.prompt = dialog
        try:
            layout = wx.BoxSizer(wx.VERTICAL)
            summary = wx.StaticText(dialog, label="Allow this write?")
            layout.Add(summary, 0, wx.EXPAND | wx.ALL, 10)
            preview = wx.TextCtrl(dialog, value=preview_text, name="openui-write-details",
                                  style=wx.TE_MULTILINE | wx.TE_READONLY)
            layout.Add(preview, 1, wx.EXPAND | wx.LEFT | wx.RIGHT, 10)
            layout.Add(dialog.CreateStdDialogButtonSizer(wx.YES | wx.NO), 0, wx.EXPAND | wx.ALL, 10)
            dialog.SetSizer(layout)
            dialog.SetSize((480, 340))
            dialog.SetEscapeId(wx.ID_NO)
            decline = dialog.FindWindow(wx.ID_NO)
            decline.SetDefault()
            decline.SetFocus()
            return dialog.ShowModal() == wx.ID_YES
        finally:
            self.prompt = None
            if dialog:
                dialog.Destroy()


def set_accessible_name(widget: wx.Window, name: str) -> bool:
    """Name a native control on the GUI thread, returning whether wxGTK applied it."""
    if not isinstance(widget, wx.Window) or not widget:
        raise TypeError("Expected a live wx.Window.")
    return _native.set_accessible_name(widget, name)


class RendererPanel(wx.Panel):
    """wxPython container for the SDK renderer, owned by the wx window tree.

    Call the stream methods on the GUI thread. Worker threads can post bytes
    with wx.CallAfter, passing the session returned by begin_stream. Pass
    named query functions as queries and MutationProvider entries as mutations.
    Providers receive a dict and return a JSON-compatible value on a worker
    thread without touching wx objects. Writes require native confirmation.
    """

    def __init__(self, parent: wx.Window, *, queries: Mapping[str, QueryProvider] | None = None,
                 mutations: Mapping[str, MutationProvider] | None = None,
                 native_components: tuple[NativeComponent, ...] = ()):
        if not wx.IsMainThread() or not wx.GetApp():
            raise RuntimeError("An active wx.App and its GUI thread are required.")
        if not isinstance(parent, wx.Window) or not parent:
            raise TypeError("Expected a live wx.Window parent.")
        providers = dict(queries) if queries is not None else {}
        if any(not isinstance(name, str) or not name or "\0" in name or not callable(provider)
               for name, provider in providers.items()):
            raise ValueError("Queries require nonempty names and callable providers.")
        writes = dict(mutations) if mutations is not None else {}
        if any(not isinstance(name, str) or not name or "\0" in name or
               not isinstance(provider, MutationProvider) or not callable(provider.perform) or
               not isinstance(provider.resource, str) or not provider.resource.strip()
               for name, provider in writes.items()):
            raise ValueError("Mutations require a name, a resource description, and a callable provider.")
        self._components = tuple(native_components)
        schemas = tuple(
            (item.name, tuple((prop.name, prop.type, prop.required) for prop in item.properties))
            for item in self._components
        )
        super().__init__(parent)
        self._mount = _native.attach(self, tuple(providers), tuple(writes), schemas)
        self._tools = _Tools(self, providers, writes) if providers or writes else None

    def _create_native_widget(self, index: int, parent: wx.Panel) -> wx.Window:
        widget = self._components[index].create(parent)
        if not isinstance(widget, wx.Window) or not widget:
            raise TypeError("A native component factory must return a live wx.Window.")
        if wx.siplib.ispyowned(widget):
            raise ValueError("The native mount must own the factory's wx.Window.")
        return widget

    def _update_native_widget(self, index: int, widget: wx.Window, values: tuple[NativeValue, ...]) -> None:
        self._components[index].update(widget, values)

    def register_image(self, source: str, bitmap: wx.Bitmap) -> bool:
        """Approve a decoded bitmap by exact source before the first stream."""
        if not isinstance(source, str) or not isinstance(bitmap, wx.Bitmap):
            raise TypeError("Expected a source string and wx.Bitmap.")
        return bool(_native.register_image(self._mount, source, bitmap))

    def begin_stream(self) -> int:
        session = _native.begin(self._mount)
        if self._tools:
            self._tools.clear_session()
        return session

    def append_chunk(self, session: int, chunk: bytes) -> UpdateResult:
        return UpdateResult(_native.append(self._mount, session, chunk))

    def finish_stream(self, session: int) -> UpdateResult:
        result = UpdateResult(_native.finish(self._mount, session))
        if result == UpdateResult.APPLIED and self._tools:
            self._tools.start(session)
        return result

    def cancel_stream(self, session: int) -> UpdateResult:
        result = UpdateResult(_native.cancel(self._mount, session))
        if result == UpdateResult.APPLIED and self._tools:
            self._tools.clear_session()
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

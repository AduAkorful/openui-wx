# Using OpenUI WX from wxPython

The `openui_wx` package embeds the C++ renderer in a wxPython application. It exposes the same streaming model as C++, runs query and mutation providers on worker threads for you, and supports custom native components written in Python.

## Requirements

The binding links the distribution's shared wxGTK, and the wxPython it is used with must load the same wxGTK. Use the distribution's own wxPython package (`python3-wxgtk4.0` on Debian and Ubuntu), not a wxPython wheel from PyPI, which bundles its own wxWidgets. On import, the binding checks that both sides use the same wxWidgets release and the same loaded libraries, and refuses to load otherwise.

Verified combinations are listed in [Python wheel](../packaging/python-wheel.md). To build the binding from source, see [Building](../building.md#python-binding).

## A first panel

```python
import wx
from openui_wx import RendererPanel, UpdateResult

SOURCE = b'''root = Stack([title, name, send])
title = TextContent("Hello from OpenUI WX")
name = Input("name", "Your name", "text")
send = Button("Send", @ToAssistant("Hi"))
'''

class Frame(wx.Frame):
    def __init__(self):
        super().__init__(None, title="OpenUI WX")
        self.panel = RendererPanel(self)
        sizer = wx.BoxSizer(wx.VERTICAL)
        sizer.Add(self.panel, 1, wx.EXPAND | wx.ALL, 8)
        self.SetSizer(sizer)

        session = self.panel.begin_stream()
        for start in range(0, len(SOURCE), 16):
            self.panel.append_chunk(session, SOURCE[start:start + 16])
        assert self.panel.finish_stream(session) == UpdateResult.APPLIED

app = wx.App()
Frame().Show()
app.MainLoop()
```

Create the panel after the `wx.App`, on the GUI thread. A worker thread that receives model output should hand chunks to the GUI thread with `wx.CallAfter(panel.append_chunk, session, chunk)`.

## Panel API

| Method | Description |
| --- | --- |
| `RendererPanel(parent, *, queries=None, mutations=None, native_components=())` | Creates the panel. The keyword arguments are described below. |
| `register_image(source, bitmap)` | Approves a `wx.Bitmap` for the exact identifier `source`. Call before the first session. |
| `begin_stream()` | Starts a fresh session and returns its ID. |
| `append_chunk(session, chunk)` | Appends a `bytes` chunk. Returns an `UpdateResult`. |
| `finish_stream(session)` | Completes the session and starts any queries. |
| `cancel_stream(session)` | Ends the session, keeping the last UI disabled. |
| `diagnostics()` | A list of `(code, statement)` pairs. |
| `state()` | The runtime store as a `dict`, or `None`. May contain user input. |
| `take_action()` | The latest unhandled action as a `dict`, or `None`. |

`UpdateResult` has the same values as the C++ enum: `APPLIED`, `STALE_SESSION`, `CLOSED`, `BYTE_LIMIT`, `INVALID_UTF8`, `TRUNCATED_UTF8`, `RUNTIME_FAILURE`, `WRONG_THREAD`, `BUSY` and `TOOL_REJECTED`.

## Actions

The binding records the most recent action that leaves the renderer, such as `@ToAssistant`. Read it after the button event, for example from a `wx.CallAfter` or a timer:

```python
action = panel.take_action()
if action:
    form = json.loads(action["form_json"]) if action["form_json"] else {}
    send_to_model(action["message"], form)
```

The dictionary has the keys `session`, `statement`, `message`, `form_name` and `form_json`. Each action is returned once.

## Queries

Pass a mapping from exact query names to functions. Each function receives the decoded arguments as a `dict` and returns a JSON-compatible value:

```python
def read_station(arguments):
    station = arguments.get("station")
    if station not in READINGS:
        raise ValueError("unknown station")
    return READINGS[station]

panel = RendererPanel(parent, queries={"station_readings": read_station})
```

Only names in the mapping are allowed. After `finish_stream`, the panel polls on the GUI thread and runs providers in a pool of up to four worker threads. Providers must be thread-safe and must not touch wx objects. An exception or a non-JSON result produces a generic `tool-error` diagnostic.

Results are accepted only for the current session and request. Starting a new session or closing the window drops pending work. A provider that is already running finishes on its worker, so use finite timeouts for any I/O it does.

## Mutations

Writes are registered separately, with a description of what they affect:

```python
from openui_wx import MutationProvider

panel = RendererPanel(
    parent,
    queries={"read_note": store.read},
    mutations={"write_note": MutationProvider("the in-memory note", store.write)},
)
```

When generated UI proposes a mutation, the panel shows a native confirmation with the resource description, the tool name and the complete JSON arguments. **No** is the default, and closing the dialog declines. Proposals whose review text exceeds 4 KiB are declined automatically. After **Yes**, the panel checks the session and request again before starting the worker.

At most one approved write runs at a time per panel. Cancellation discards a late result, but a write that has already started can still complete, so providers own validation, authorization and idempotency.

## Custom components

Register Python-built controls with `NativeComponent` and `NativeProperty`:

```python
from openui_wx import NativeComponent, NativeProperty, NativePropertyType, set_accessible_name

def create_gauge(parent):
    gauge = wx.Gauge(parent, range=100)
    set_accessible_name(gauge, "Report data")
    return gauge

def update_gauge(gauge, values):
    (percent,) = values
    gauge.SetValue(int(percent or 0))

gauge = NativeComponent(
    name="WxProgress",
    properties=(NativeProperty("percent", NativePropertyType.NUMBER, required=False),),
    create=create_gauge,
    update=update_gauge,
)
panel = RendererPanel(parent, native_components=(gauge,))
```

The factory receives a borrowed `wx.Panel` and must return one new, parent-owned child window; put any other widgets inside it. The updater receives that control and a tuple of values in declaration order, as `str`, `float`, `bool` or `None`. Both run synchronously on the GUI thread. An exception records `native-component-failed`: a failed factory shows a placeholder and a failed update disables the control.

The rules are the same as for [C++ custom components](custom-components.md).

## Accessibility

`set_accessible_name(widget, name)` names a control for assistive technology on Linux and returns whether wxGTK applied it. Use a stable name when the control already exposes a changing value, as a progress bar does. See [Accessibility](../accessibility.md).

## Examples

The `openui_wx_examples` package (in `examples/wxpython/` in the source tree) contains three runnable programs:

| Module | Shows |
| --- | --- |
| `report` | Streaming a report with a custom gauge, keyboard-driven chunk stepping, and form submission |
| `stations` | A read-only query provider feeding a table and chart |
| `notes` | A confirmed mutation that updates an in-memory note |

From an installed wheel, run `python -m openui_wx_examples.report`. From a source build, run `python3 examples/wxpython/report.py --binding-dir build/wxpython`.

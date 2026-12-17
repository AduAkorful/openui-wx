"""Exercise Python queries through real wxPython controls and the installed SDK."""

from pathlib import Path
import sys
from threading import Event, Lock, current_thread, main_thread
import time
import traceback

import wx
import wx.dataview

if len(sys.argv) > 1 and not sys.argv[1].startswith("--"):
    sys.path.insert(0, str(Path(sys.argv[1]).resolve()))

from openui_wx import RendererPanel
if __package__:
    from .stations import SensorFrame, load_readings, station_readings
else:
    from stations import SensorFrame, load_readings, station_readings


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def dispatch(control: wx.Window, event_type: wx.PyEventBinder) -> None:
    event = wx.CommandEvent(event_type.typeId, control.GetId())
    event.SetEventObject(control)
    control.GetEventHandler().ProcessEvent(event)


def rows(table: wx.dataview.DataViewListCtrl) -> list[tuple[str, ...]]:
    require(isinstance(table, wx.dataview.DataViewListCtrl), "Expected a native table.")
    return [tuple(table.GetTextValue(row, col) for col in range(table.GetColumnCount()))
            for row in range(table.GetItemCount())]


class ControlledProvider:
    def __init__(self):
        self.readings = load_readings()
        self.lock = Lock()
        self.north_calls = 0
        self.old_started = Event()
        self.release_old = Event()
        self.close_started = Event()
        self.release_close = Event()

    def __call__(self, arguments: dict) -> dict:
        require(current_thread() is not main_thread(), "The provider ran on the GUI thread.")
        if arguments == {"station": "North"}:
            with self.lock:
                self.north_calls += 1
                attempt = self.north_calls
            if attempt == 1:
                self.old_started.set()
                require(self.release_old.wait(12), "The obsolete query was never released.")
            elif attempt == 2:
                raise RuntimeError("private provider exception canary")
            elif attempt == 3:
                return {"number": 10**400}
            elif attempt == 4:
                self.close_started.set()
                require(self.release_close.wait(12), "The closing query was never released.")
        return station_readings(self.readings, arguments)


class Verification:
    expected_table = [("South 3", "26", "60"), ("South 4", "30", "76")]
    expected_chart = [("South 3", "60"), ("South 4", "76")]

    def __init__(self, app: wx.App, consume_destroy: bool):
        self.app = app
        self.provider = ControlledProvider()
        self.frame = SensorFrame(RendererPanel, self.provider)
        self.frame.Show()
        self.panel = self.frame.preview
        self.consume_destroy = consume_destroy
        self.destroy_seen = False
        if consume_destroy:
            self.panel.Bind(wx.EVT_WINDOW_DESTROY, self.intercept_destroy)
        self.queries = self.panel._tools
        self.passed = False
        self.failures_seen = 0
        self.deadline = time.monotonic() + 10
        self.phase = self.baseline
        self.timer = wx.Timer()
        self.timer.Bind(wx.EVT_TIMER, self.tick)
        self.timer.Start(20)

    def tick(self, _event: wx.TimerEvent) -> None:
        try:
            require(time.monotonic() < self.deadline, f"Timed out in {self.phase.__name__}.")
            self.phase()
        except Exception:
            traceback.print_exc()
            self.finish()

    def intercept_destroy(self, event: wx.WindowDestroyEvent) -> None:
        if event.GetEventObject() is self.panel:
            self.destroy_seen = True
        else:
            event.Skip()

    def finish(self) -> None:
        self.timer.Stop()
        self.provider.release_old.set()
        self.provider.release_close.set()
        if self.frame:
            self.frame.Close()
        self.app.ExitMainLoop()

    def choose(self, name: str) -> None:
        require(self.station.SetStringSelection(name), f"Station {name} is unavailable.")
        dispatch(self.station, wx.EVT_CHOICE)

    def baseline(self) -> None:
        self.station = wx.Window.FindWindowByName("openui:station", self.panel)
        self.table = wx.Window.FindWindowByName("openui:readings", self.panel)
        chart = wx.Window.FindWindowByName("openui:chart", self.panel)
        require(isinstance(self.station, wx.Choice) and chart, "Station or chart control is missing.")
        if len(rows(self.table)) != 4:
            return
        values_button = wx.Window.FindWindowByLabel("Show chart values", chart)
        require(isinstance(values_button, wx.Button), "The chart has no native values button.")
        dispatch(values_button, wx.EVT_BUTTON)
        self.chart_table = next(child for child in chart.GetChildren()
                                if isinstance(child, wx.dataview.DataViewListCtrl))
        self.choose("North")
        require(rows(self.table) == [] and rows(self.chart_table) == [],
                "The previous station's data was shown under an unresolved selection.")
        self.phase = self.switch_while_pending

    def switch_while_pending(self) -> None:
        if not self.provider.old_started.is_set():
            return
        require(not self.provider.release_old.is_set(), "The first North query should still be blocked.")
        self.old_future, = self.queries.jobs.values()
        self.choose("South")
        self.phase = self.south_arrived

    def south_arrived(self) -> None:
        if rows(self.table) != self.expected_table:
            return
        require(not self.old_future.done(), "South did not complete while the North worker was blocked.")
        require(rows(self.chart_table) == self.expected_chart, "The chart did not receive the South query result.")
        self.provider.release_old.set()
        self.phase = self.discard_obsolete

    def discard_obsolete(self) -> None:
        if not self.old_future.done() or self.old_future in self.queries.jobs.values():
            return
        require(rows(self.table) == self.expected_table and rows(self.chart_table) == self.expected_chart
                and self.station.GetStringSelection() == "South",
                "The obsolete North result changed the South selection or its data.")
        self.choose("North")
        self.phase = self.provider_error

    def provider_error(self) -> None:
        if ("tool-error", "observations") not in self.panel.diagnostics():
            return
        self.failures_seen += 1
        with self.provider.lock:
            require(self.provider.north_calls == self.failures_seen + 1,
                    "A failed result reran the provider for the same request.")
        require(rows(self.table) == [] and rows(self.chart_table) == [],
                "A failed request showed another station's data.")
        self.choose("South")
        self.phase = self.recovered

    def recovered(self) -> None:
        if self.queries.jobs or self.panel.diagnostics() or rows(self.table) != self.expected_table:
            return
        self.choose("North")
        self.phase = self.provider_error if self.failures_seen < 2 else self.close_while_pending

    def close_while_pending(self) -> None:
        if not self.provider.close_started.is_set():
            return
        self.close_future, = self.queries.jobs.values()
        self.frame.Close()
        self.phase = self.release_after_teardown

    def release_after_teardown(self) -> None:
        if self.frame or not self.queries.closed:
            return
        require(not self.consume_destroy or self.destroy_seen, "The host did not intercept the destroy event.")
        require(not self.queries.timer.IsRunning() and not self.queries.jobs,
                "Window teardown left an active polling timer or registered delivery.")
        require(not self.close_future.done(), "Window close waited for the provider.")
        self.provider.release_close.set()
        self.phase = self.discard_after_teardown

    def discard_after_teardown(self) -> None:
        if not self.close_future.done():
            return
        require(self.close_future.result() is not None and not self.queries.jobs,
                "The successful worker result was queued after teardown.")
        self.passed = True
        print("Python station queries kept the GUI responsive and discarded obsolete and post-close results.")
        self.finish()


app = wx.App(False)
app.SetExitOnFrameDelete(False)
verification = Verification(app, "--consume-destroy" in sys.argv[1:])
app.MainLoop()
sys.exit(0 if verification.passed else 1)

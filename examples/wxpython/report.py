"""Run or verify an independent wxPython host using the installed OpenUI SDK."""

import argparse
import json
from pathlib import Path
import sys
from threading import Thread
import time
import traceback

import wx


REPORT = Path(__file__).resolve().parents[2] / "apps/workbench/fixtures/quarterly-report.openui"


def report_chunks() -> tuple[bytes, ...]:
    source = REPORT.read_bytes()
    cuts = [0] + [source.index(b"\n" + name + b" = ") + 1 for name in (b"banner", b"chart", b"sales")]
    return tuple(source[start:end] for start, end in zip(cuts, cuts[1:] + [len(source)]))


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


class ReportFrame(wx.Frame):
    def __init__(self, renderer_class, verify: bool):
        super().__init__(None, title="OpenUI report in wxPython", size=(600, 620))
        self.renderer = renderer_class(self)
        self.chunks = report_chunks()

        controls = wx.Panel(self)
        buttons = wx.BoxSizer(wx.HORIZONTAL)
        self.advance = wx.Button(controls, label="Next chunk")
        self.advance.Bind(wx.EVT_BUTTON, self.next_chunk)
        self.SetAcceleratorTable(wx.AcceleratorTable([(wx.ACCEL_NORMAL, wx.WXK_F6, self.advance.GetId())]))
        self.Bind(wx.EVT_MENU, self.next_chunk, id=self.advance.GetId())
        restart = wx.Button(controls, label="Restart")
        restart.Bind(wx.EVT_BUTTON, self.restart)
        buttons.Add(self.advance, flag=wx.RIGHT, border=8)
        buttons.Add(restart)
        controls.SetSizer(buttons)

        layout = wx.BoxSizer(wx.VERTICAL)
        layout.Add(controls, flag=wx.EXPAND | wx.ALL, border=10)
        layout.Add(self.renderer, proportion=1, flag=wx.EXPAND | wx.LEFT | wx.RIGHT, border=10)
        self.SetSizer(layout)
        self.CreateStatusBar()
        self.restart()

        if not verify:
            self.action_timer = wx.Timer(self)
            self.Bind(wx.EVT_TIMER, self.show_action, self.action_timer)
            self.Bind(wx.EVT_CLOSE, self.stop_timer)
            self.action_timer.Start(120)

    def stop_timer(self, event: wx.CloseEvent) -> None:
        self.action_timer.Stop()
        event.Skip()

    def restart(self, _event=None) -> None:
        self.session = self.renderer.begin_stream()
        self.position = 0
        self.advance.Enable()
        self.next_chunk()

    def next_chunk(self, _event=None) -> None:
        if self.position == len(self.chunks):
            return
        result = self.renderer.append_chunk(self.session, self.chunks[self.position])
        require(result == 0, f"Append returned {result.name}.")
        self.position += 1
        if self.position == len(self.chunks):
            result = self.renderer.finish_stream(self.session)
            require(result == 0, f"Finish returned {result.name}.")
            self.advance.Disable()
            self.SetStatusText("Report complete")
        else:
            self.SetStatusText(f"Chunk {self.position} of {len(self.chunks)}. Press F6 to continue while editing.")

    def show_action(self, _event: wx.TimerEvent) -> None:
        action = self.renderer.take_action()
        if action:
            self.SetStatusText(action["message"])


class Verification:
    def __init__(self, frame: ReportFrame, update_result):
        self.frame = frame
        self.renderer = frame.renderer
        self.result = update_result
        self.phase = self.setup
        self.deadline = time.monotonic() + 12
        self.passed = False
        self.edits = 0
        self.simulator = wx.UIActionSimulator()
        self.timer = wx.Timer(frame)
        frame.Bind(wx.EVT_TIMER, self.tick, self.timer)
        self.timer.Start(25)

    def tick(self, _event: wx.TimerEvent) -> None:
        try:
            require(time.monotonic() < self.deadline, f"Timed out in {self.phase.__name__}.")
            self.phase()
        except Exception:
            traceback.print_exc()
            self.timer.Stop()
            self.frame.Destroy()

    def find(self, name: str) -> wx.Window | None:
        return wx.Window.FindWindowByName(name, self.renderer)

    def setup(self) -> None:
        self.field = self.find("openui:nameField")
        require(isinstance(self.field, wx.TextCtrl), "The first chunk must mount a genuine wx.TextCtrl.")
        require(self.find("openui:banner") is None, "The banner arrived before its source chunk.")
        require(self.renderer.GetChildren()[0].GetParent() is self.renderer,
                "The SDK window is not owned by the wxPython container.")
        thread_errors = []

        def check_worker():
            try:
                self.renderer.begin_stream()
            except RuntimeError as error:
                thread_errors.append(str(error))

        worker = Thread(target=check_worker)
        worker.start()
        worker.join()
        require(thread_errors and "GUI thread" in thread_errors[0], "The bridge accepted a worker-thread operation.")
        self.field.Bind(wx.EVT_TEXT, self.observe_edit)
        self.field.SetFocus()
        self.phase = self.type_name

    def observe_edit(self, event: wx.CommandEvent) -> None:
        self.edits += 1
        event.Skip()

    def type_name(self) -> None:
        if wx.Window.FindFocus() is not self.field:
            return
        require(self.simulator.Text(b"Ada"), "Could not type into the native name field.")
        self.phase = self.insert_banner

    def preserved(self, value: str, caret: int) -> bool:
        return (self.find("openui:nameField") is self.field and wx.Window.FindFocus() is self.field
                and self.field.GetValue() == value and self.field.GetInsertionPoint() == caret)

    def insert_banner(self) -> None:
        if self.field.GetValue() != "Ada" or '"Ada"' not in json.dumps(self.renderer.state()):
            return
        self.field.SetInsertionPoint(1)
        require(self.simulator.Char(wx.WXK_F6), "Could not advance the report with F6.")
        self.phase = self.check_banner

    def check_banner(self) -> None:
        if self.frame.position < 2:
            return
        require(self.find("openui:banner") and self.preserved("Ada", 1),
                "Inserting the banner changed native widget identity, focus, caret, or value.")
        require(self.simulator.Text(b"x"), "Could not type after the banner arrived.")
        self.phase = self.finish_report

    def finish_report(self) -> None:
        if self.field.GetValue() != "Axda" or '"Axda"' not in json.dumps(self.renderer.state()):
            return
        require(self.edits > 0 and self.preserved("Axda", 2), "Native edits did not reach both the host and runtime.")
        self.frame.next_chunk()
        self.frame.next_chunk()
        require(self.find("openui:chart") and self.preserved("Axda", 2),
                "Finishing the report changed the native form or omitted the chart.")
        button = self.find("openui:send")
        require(isinstance(button, wx.Button), "The submit control is missing.")
        press = wx.CommandEvent(wx.EVT_BUTTON.typeId, button.GetId())
        press.SetEventObject(button)
        button.GetEventHandler().ProcessEvent(press)
        action = self.renderer.take_action()
        require(action and action["session"] == self.frame.session and action["form_name"] == "report"
                and '"Axda"' in action["form_json"] and self.renderer.take_action() is None,
                "The native action did not deliver the edited form to Python.")
        self.phase = self.check_teardown

        self.other_frame = wx.Frame(self.frame, title="Second host")
        self.other_panel = type(self.renderer)(self.other_frame)
        session = self.other_panel.begin_stream()
        require(self.other_panel.append_chunk(session, self.frame.chunks[0]) == self.result.APPLIED
                and self.other_panel.state() == {} and '"Axda"' in json.dumps(self.renderer.state()),
                "The second panel did not have independent runtime state.")
        require(self.other_panel.cancel_stream(session) == self.result.APPLIED
                and self.other_panel.append_chunk(session, self.frame.chunks[1]) == self.result.CLOSED,
                "Cancelling the second preview did not close its stream.")
        self.consumed_destroy = False
        self.other_panel.GetChildren()[0].Bind(wx.EVT_WINDOW_DESTROY, self.consume_destroy)
        self.other_frame.Destroy()

    def consume_destroy(self, _event: wx.WindowDestroyEvent) -> None:
        self.consumed_destroy = True
        # Deliberately consume the event to exercise non-event-based teardown.

    def check_teardown(self) -> None:
        if self.other_frame:
            return
        require(self.consumed_destroy, "The host did not intercept the C++ child's destroy event.")
        try:
            self.other_panel.begin_stream()
        except RuntimeError as error:
            require("destroyed" in str(error), "Destroyed panel reported the wrong failure.")
        else:
            raise RuntimeError("A retained stream handle could access a destroyed child.")
        previous = self.frame.session
        self.frame.restart()
        require(self.renderer.append_chunk(previous, self.frame.chunks[1]) == self.result.STALE_SESSION
                and self.renderer.state() == {}, "Restart accepted an old session or retained its form state.")
        self.passed = True
        self.timer.Stop()
        print("wxPython preserved widget identity, focus, caret, and form edits. Native action and teardown passed.")
        self.frame.Destroy()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify", action="store_true", help="exercise the native host and exit")
    parser.add_argument("--binding-dir", type=Path, help="directory containing the built Python module")
    args = parser.parse_args()
    if args.binding_dir:
        sys.path.insert(0, str(args.binding_dir.resolve()))

    from openui_wx import RendererPanel, UpdateResult

    app = wx.App(False)
    frame = ReportFrame(RendererPanel, args.verify)
    frame.Show()
    verification = Verification(frame, UpdateResult) if args.verify else None
    app.MainLoop()
    return int(verification is not None and not verification.passed)


if __name__ == "__main__":
    raise SystemExit(main())

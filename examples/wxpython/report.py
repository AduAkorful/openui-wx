"""Run or verify an independent wxPython host using the installed OpenUI SDK."""

import argparse
from dataclasses import replace
import gc
import json
from pathlib import Path
import sys
from threading import Thread
import time
import traceback
import weakref

import wx


REPORT = Path(__file__).resolve().with_name("quarterly-report.openui")
if not REPORT.is_file():
    REPORT = Path(__file__).resolve().parents[2] / "apps/workbench/fixtures/quarterly-report.openui"


def report_chunks() -> tuple[bytes, ...]:
    source = REPORT.read_bytes()
    cuts = [0] + [source.index(b"\n" + name + b" = ") + 1 for name in (b"banner", b"chart", b"sales")]
    return tuple(source[start:end] for start, end in zip(cuts, cuts[1:] + [len(source)]))


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


class ReportProgress(wx.Panel):
    def __init__(self, parent: wx.Panel):
        super().__init__(parent)
        self.label = wx.StaticText(self)
        self.gauge = wx.Gauge(self, range=100)
        self.updates = 0
        self.progress_label = None
        layout = wx.BoxSizer(wx.VERTICAL)
        layout.Add(self.label, flag=wx.BOTTOM, border=4)
        layout.Add(self.gauge, flag=wx.EXPAND)
        self.SetSizer(layout)

    def apply_values(self, values) -> None:
        label, percent = values
        progress = int(max(0, min(100, percent)))
        self.label.SetLabelText(f"{label} · {progress}%")
        if self.progress_label != label:
            from openui_wx import set_accessible_name

            set_accessible_name(self.gauge, label)
            self.progress_label = label
        self.gauge.SetValue(progress)
        self.updates += 1


def progress_chunks() -> tuple[bytes, ...]:
    first, banner, chart, series = report_chunks()
    first = first.replace(b"[heading, banner, report, chart]", b"[heading, banner, report, progress, chart]", 1)
    progress = b'progress = WxReportProgress("Report data", finalProgress == null ? (partialProgress == null ? 25 : partialProgress) : finalProgress)\n'
    return (first + progress, banner + b"partialProgress = 75\n", chart, series + b"finalProgress = 100\n")


class ReportFrame(wx.Frame):
    def __init__(self, renderer_class, progress_component, verify: bool):
        super().__init__(None, title="OpenUI report in wxPython", size=(600, 620))
        self.renderer = renderer_class(self, native_components=(progress_component,))
        self.chunks = progress_chunks()

        controls = wx.Panel(self)
        buttons = wx.BoxSizer(wx.HORIZONTAL)
        self.advance = wx.Button(controls, label="Next chunk")
        self.advance.Bind(wx.EVT_BUTTON, self.next_chunk)
        self.SetAcceleratorTable(wx.AcceleratorTable([(wx.ACCEL_NORMAL, wx.WXK_F6, self.advance.GetId())]))
        self.Bind(wx.EVT_MENU, self.next_chunk, id=self.advance.GetId())
        restart = self.restart_button = wx.Button(controls, label="Restart")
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


def failing_components():
    from openui_wx import NativeComponent, NativeProperty, NativePropertyType

    failed_children = []
    update_calls = []

    def raise_on_create(parent):
        failed_children.append(wx.Panel(parent))
        raise RuntimeError("Example factory failure")

    def raise_on_update(widget, values):
        update_calls.append((widget, values))
        raise RuntimeError("Example update failure")

    components = (
        NativeComponent("BrokenFactory", (), raise_on_create, raise_on_update),
        NativeComponent("BrokenUpdate", (
            NativeProperty("enabled", NativePropertyType.BOOLEAN),
            NativeProperty("label", NativePropertyType.STRING, required=False),
        ), wx.Panel, raise_on_update),
    )
    return components, failed_children, update_calls


class Verification:
    def __init__(self, frame: ReportFrame, update_result, progress_component):
        self.frame = frame
        self.renderer = frame.renderer
        self.result = update_result
        self.progress_component = progress_component
        self.phase = self.setup
        self.deadline = time.monotonic() + 12
        self.passed = False
        self.edits = 0
        self.progress_destroyed = 0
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
        progress = self.find("openui:progress")
        require(isinstance(progress, ReportProgress) and progress.gauge.GetValue() == 25 and progress.updates == 1,
                "The factory did not mount a wxPython progress control with the initial value.")
        self.progress = weakref.ref(progress)
        progress.Bind(wx.EVT_WINDOW_DESTROY, self.on_progress_destroy)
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
        self.frame.advance.SetFocus()
        self.phase = self.focus_restart

    def focus_restart(self) -> None:
        if wx.Window.FindFocus() is not self.frame.advance:
            return
        require(self.simulator.Char(wx.WXK_TAB), "Could not Tab from Next chunk.")
        self.phase = self.focus_name

    def focus_name(self) -> None:
        if wx.Window.FindFocus() is not self.frame.restart_button:
            return
        require(self.simulator.Char(wx.WXK_TAB), "Could not Tab from Restart to the rendered form.")
        self.phase = self.type_name

    def on_progress_destroy(self, event: wx.WindowDestroyEvent) -> None:
        if event.GetEventObject() is self.progress():
            self.progress_destroyed += 1
        event.Skip()

    def check_progress(self, value: int, updates: int) -> None:
        progress = self.find("openui:progress")
        require(progress is self.progress() and progress.gauge.GetValue() == value and progress.updates == updates,
                "Streaming replaced the custom widget or delivered an incorrect update.")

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
        require(self.simulator.Char(wx.WXK_HOME) and self.simulator.Char(wx.WXK_RIGHT),
                "Could not move the caret with the keyboard.")
        self.phase = self.step_banner

    def step_banner(self) -> None:
        if self.field.GetInsertionPoint() != 1:
            return
        gc.collect()
        require(self.progress() is not None, "The native child lost its Python wrapper between updates.")
        require(self.simulator.Char(wx.WXK_F6), "Could not advance the report with F6.")
        self.phase = self.check_banner

    def check_banner(self) -> None:
        if self.frame.position < 2:
            return
        require(self.find("openui:banner") and self.preserved("Ada", 1),
                "Inserting the banner changed native widget identity, focus, caret, or value.")
        self.check_progress(75, 2)
        require(self.simulator.Text(b"x"), "Could not type after the banner arrived.")
        self.phase = self.finish_report

    def finish_report(self) -> None:
        if self.field.GetValue() != "Axda" or '"Axda"' not in json.dumps(self.renderer.state()):
            return
        require(self.edits > 0 and self.preserved("Axda", 2), "Native edits did not reach both the host and runtime.")
        require(self.simulator.Char(wx.WXK_F6), "Could not advance to the chart.")
        self.phase = self.advance_chart

    def advance_chart(self) -> None:
        if self.frame.position < 3:
            return
        self.check_progress(75, 2)
        require(self.preserved("Axda", 2), "The third chunk changed the native form.")
        require(self.simulator.Char(wx.WXK_F6), "Could not finish the replay from the form.")
        self.phase = self.focus_submit

    def focus_submit(self) -> None:
        if self.frame.position < 4:
            return
        self.check_progress(100, 3)
        require(self.find("openui:chart") and self.preserved("Axda", 2),
                "Finishing the report changed the native form or omitted the chart.")
        button = self.find("openui:send")
        require(isinstance(button, wx.Button), "The submit control is missing.")
        require(self.simulator.Char(wx.WXK_TAB), "Could not Tab from the text field.")
        self.phase = self.submit

    def submit(self) -> None:
        if wx.Window.FindFocus() is not self.find("openui:send"):
            return
        require(self.simulator.Char(wx.WXK_SPACE), "Could not activate the submit button.")
        self.phase = self.verify_action

    def verify_action(self) -> None:
        action = self.renderer.take_action()
        if action is None:
            return
        require(action and action["session"] == self.frame.session and action["form_name"] == "report"
                and '"Axda"' in action["form_json"] and self.renderer.take_action() is None,
                "The native action did not deliver the edited form to Python.")
        self.phase = self.check_teardown

        self.other_frame = wx.Frame(self.frame, title="Second host")
        components, failed_children, update_calls = failing_components()
        progress_controls = []

        def create_progress(parent):
            control = self.progress_component.create(parent)
            progress_controls.append(control)
            return control

        progress_component = replace(self.progress_component, create=create_progress)
        self.other_panel = type(self.renderer)(
            self.other_frame, native_components=(progress_component, *components)
        )

        session = self.other_panel.begin_stream()
        require(self.other_panel.append_chunk(session, self.frame.chunks[0]) == self.result.APPLIED
                and self.other_panel.state() == {} and '"Axda"' in json.dumps(self.renderer.state()),
                "The second panel did not have independent runtime state.")
        require(len(progress_controls) == 1 and progress_controls[0].gauge.GetValue() == 25,
                "The second panel omitted its progress widget.")
        self.cancelled_progress = progress_controls[0]
        require(self.other_panel.cancel_stream(session) == self.result.APPLIED
                and self.other_panel.append_chunk(session, self.frame.chunks[1]) == self.result.CLOSED
                and self.other_panel.finish_stream(session) == self.result.CLOSED
                and self.cancelled_progress.updates == 1,
                "Cancelling did not stop updates to the mounted progress widget.")
        replacement = self.other_panel.begin_stream()
        require(self.other_panel.append_chunk(replacement, self.frame.chunks[0]) == self.result.APPLIED
                and self.other_panel.append_chunk(session, self.frame.chunks[1]) == self.result.STALE_SESSION
                and self.other_panel.state() == {}, "Restart accepted an old session or retained its form state.")
        require(len(progress_controls) == 2 and progress_controls[1] is not self.cancelled_progress
                and progress_controls[1].updates == 1, "Restart did not mount a fresh progress widget.")
        self.restarted_progress = progress_controls[1]
        faults = self.other_panel.begin_stream()
        first = b"""
root = Stack([badFactory, badUpdate, healthy])
badFactory = BrokenFactory()
badUpdate = BrokenUpdate(flag == null ? true : flag)
healthy = InlineHeader("Still rendering", "Healthy sibling")
"""
        require(self.other_panel.append_chunk(faults, first) == self.result.APPLIED,
                "A factory or updater failure interrupted the source stream.")
        require(len(failed_children) == 1 and not failed_children[0],
                "The factory's partially constructed child survived its failure.")
        require(len(update_calls) == 1 and update_calls[0][1][0] is True and update_calls[0][1][1] is None,
                "The updater did not receive the boolean and omitted property.")
        failed = {statement for code, statement in self.other_panel.diagnostics()
                  if code == "native-component-failed"}
        require(failed == {"badFactory", "badUpdate"}, "The renderer omitted a custom component failure.")
        require(self.other_panel.append_chunk(faults, b"flag = false\n") == self.result.APPLIED,
                "A failed updater interrupted a later source chunk.")
        require(len(update_calls) == 1, "The failed updater ran again.")
        require(wx.Window.FindWindowByName("openui:healthy", self.other_panel),
                "A callback failure prevented its sibling from rendering.")
        self.consumed_destroy = False
        self.other_panel.GetChildren()[0].Bind(wx.EVT_WINDOW_DESTROY, self.consume_destroy)
        self.other_frame.Destroy()

    def consume_destroy(self, _event: wx.WindowDestroyEvent) -> None:
        self.consumed_destroy = True
        # Deliberately consume the event to exercise non-event-based teardown.

    def check_teardown(self) -> None:
        if self.other_frame:
            return
        require(not self.cancelled_progress and not self.restarted_progress,
                "Progress widgets survived their retired wxPython sessions.")
        require(self.consumed_destroy, "The host did not intercept the C++ child's destroy event.")
        try:
            self.other_panel.begin_stream()
        except RuntimeError as error:
            require("destroyed" in str(error), "Destroyed panel reported the wrong failure.")
        else:
            raise RuntimeError("A retained stream handle could access a destroyed child.")
        self.retained_progress = self.progress()
        require(self.retained_progress and self.progress_destroyed == 0,
                "The updated widget did not survive until host close.")
        self.passed = True
        self.timer.Stop()
        self.frame.Close()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify", action="store_true", help="exercise the native host and exit")
    parser.add_argument("--binding-dir", type=Path, help="directory containing the built Python module")
    args = parser.parse_args()
    if args.binding_dir:
        sys.path.insert(0, str(args.binding_dir.resolve()))

    from openui_wx import NativeComponent, NativeProperty, NativePropertyType, RendererPanel, UpdateResult

    component = NativeComponent("WxReportProgress", (
        NativeProperty("label", NativePropertyType.STRING),
        NativeProperty("percent", NativePropertyType.NUMBER),
    ), ReportProgress, ReportProgress.apply_values)
    app = wx.App(False)
    frame = ReportFrame(RendererPanel, component, args.verify)
    frame.Show()
    verification = Verification(frame, UpdateResult, component) if args.verify else None
    app.MainLoop()
    if verification is None:
        return 0
    if not verification.passed:
        return 1
    require(not verification.retained_progress and verification.progress_destroyed == 1,
            "Closing the host did not destroy the native widget exactly once.")
    del verification.retained_progress
    gc.collect()
    require(verification.progress() is None, "The native mount retained the destroyed Python wrapper.")
    print("The wxPython widget updated in place and was destroyed when its host closed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

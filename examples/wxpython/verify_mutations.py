"""Check the native confirmation boundary of an installed wxPython renderer."""

from pathlib import Path
import sys
from threading import Event, current_thread, main_thread
import time
import traceback

import wx

if len(sys.argv) > 1:
    sys.path.insert(0, str(Path(sys.argv[1]).resolve()))

if __package__:
    from .notes import NoteFrame, NoteStore
else:
    from notes import NoteFrame, NoteStore
from openui_wx import MutationProvider, RendererPanel


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def press(button: wx.Button) -> None:
    event = wx.CommandEvent(wx.EVT_BUTTON.typeId, button.GetId())
    event.SetEventObject(button)
    button.GetEventHandler().ProcessEvent(event)


class ControlledStore(NoteStore):
    def __init__(self):
        super().__init__()
        self.started = Event()
        self.release = Event()
        self.release_retired = Event()
        self.calls = 0

    def write(self, arguments: dict) -> dict:
        require(current_thread() is not main_thread(), "The write ran on the GUI thread.")
        self.calls += 1
        self.started.set()
        if self.calls == 1:
            require(self.release.wait(12), "The pending write was never released.")
        elif self.calls == 2:
            require(self.release_retired.wait(12), "The previous session's write was never released.")
        return super().write(arguments)


class Verification:
    def __init__(self, app: wx.App):
        self.app = app
        self.store = ControlledStore()
        self.frame = NoteFrame(RendererPanel, MutationProvider, self.store, show_status=False)
        self.frame.Show()
        self.panel = self.frame.preview
        self.deadline = time.monotonic() + 10
        self.phase = self.baseline
        self.passed = False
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

    def finish(self) -> None:
        self.timer.Stop()
        self.store.release.set()
        self.store.release_retired.set()
        if dialog := self.prompt():
            dialog.EndModal(wx.ID_NO)
        if self.frame:
            self.frame.Close()
        self.app.ExitMainLoop()

    def named(self, name: str) -> wx.Window | None:
        pending = list(self.panel.GetChildren())
        while pending:
            child = pending.pop()
            if child.IsShownOnScreen():
                if child.GetName() == f"openui:{name}":
                    return child
                pending.extend(child.GetChildren())
        return None

    def saved_label(self) -> str:
        label = self.named("saved")
        return label.GetLabelText() if label else ""

    def edit(self, text: str) -> None:
        self.named("draft").SetValue(text)
        require(self.panel.state()["$draft"] == text, "The current native field did not receive the draft.")

    def prompt(self) -> wx.Dialog | None:
        return next((window for window in wx.GetTopLevelWindows()
                     if isinstance(window, wx.Dialog) and window.GetName() == "openui-confirm-write"
                     and window.IsModal()), None)

    def baseline(self) -> None:
        if self.saved_label() != "Saved note: Initial note":
            return
        require(self.store.calls == 0 and self.prompt() is None, "A write was proposed on render.")
        self.edit("Updated note")
        press(self.named("saveButton"))
        self.phase = self.decline

    def decline(self) -> None:
        dialog = self.prompt()
        if dialog is None:
            return
        preview = wx.Window.FindWindowByName("openui-write-details", dialog)
        require('"write_note"' in preview.GetValue() and '"text": "Updated note"' in preview.GetValue()
                and '"the in-memory note"' in preview.GetValue(),
                "The confirmation did not identify the resource and arguments.")
        require(dialog.GetDefaultItem().GetId() == wx.ID_NO and self.store.calls == 0,
                "The write started early or Yes was the default.")
        self.phase = self.declined
        press(dialog.FindWindow(wx.ID_NO))

    def declined(self) -> None:
        if ("mutation-declined", "save") not in self.panel.diagnostics():
            return
        require(self.store.calls == 0 and self.store.read({})["text"] == "Initial note"
                and self.panel.take_action() is None, "Declining the write changed data or resumed the action.")
        self.frame.load_note()
        self.phase = self.propose_dismissal

    def propose_dismissal(self) -> None:
        if self.saved_label() == "Saved note: Initial note":
            self.edit("Updated note")
            press(self.named("saveButton"))
            self.phase = self.dismiss

    def dismiss(self) -> None:
        if dialog := self.prompt():
            self.phase = self.dismissed
            dialog.Close()

    def dismissed(self) -> None:
        if ("mutation-declined", "save") not in self.panel.diagnostics():
            return
        require(self.store.calls == 0 and self.store.read({})["text"] == "Initial note",
                "Closing the confirmation applied the proposed write.")
        press(self.named("saveButton"))
        self.phase = self.approve

    def approve(self) -> None:
        dialog = self.prompt()
        if dialog is not None:
            self.phase = self.running
            press(dialog.FindWindow(wx.ID_YES))

    def running(self) -> None:
        if not self.store.started.is_set():
            return
        require(self.store.calls == 1 and self.panel.take_action() is None,
                "The write was dispatched twice or its action resumed before completion.")
        press(self.named("saveButton"))
        self.store.release.set()
        self.phase = self.saved

    def saved(self) -> None:
        if self.saved_label() != "Saved note: Updated note":
            return
        action = self.panel.take_action()
        require(self.store.calls == 1 and action and action["message"] == "Note saved"
                and action["statement"] == "saveButton", "The broker lost the successful write or action origin.")
        press(self.named("saveButton"))
        self.phase = self.supersede

    def supersede(self) -> None:
        dialog = self.prompt()
        if dialog is not None:
            # Deliver Yes and replace the session before the modal loop unwinds.
            press(dialog.FindWindow(wx.ID_YES))
            self.frame.load_note()
            self.phase = self.stale

    def stale(self) -> None:
        if self.saved_label() != "Saved note: Updated note":
            return
        require(self.store.calls == 1 and self.panel.take_action() is None and self.prompt() is None,
                "An approval from the previous session authorized another write.")
        self.edit("Prior session note")
        press(self.named("saveButton"))
        self.phase = self.approve_retiring_write

    def approve_retiring_write(self) -> None:
        if dialog := self.prompt():
            self.phase = self.restart_with_write_running
            press(dialog.FindWindow(wx.ID_YES))

    def restart_with_write_running(self) -> None:
        if self.store.calls != 2:
            return
        self.frame.load_note()
        self.phase = self.propose_current_write

    def propose_current_write(self) -> None:
        if self.saved_label() != "Saved note: Updated note":
            return
        self.edit("Current session note")
        press(self.named("saveButton"))
        self.wait_until = time.monotonic() + 0.2
        self.phase = self.await_retiring_write

    def await_retiring_write(self) -> None:
        require(self.prompt() is None and self.store.calls == 2,
                "The new write was offered before the previous write finished.")
        if time.monotonic() >= self.wait_until:
            self.store.release_retired.set()
            self.phase = self.approve_current_write

    def approve_current_write(self) -> None:
        if dialog := self.prompt():
            self.phase = self.current_saved
            press(dialog.FindWindow(wx.ID_YES))

    def current_saved(self) -> None:
        if self.saved_label() != "Saved note: Current session note":
            return
        require(self.store.calls == 3 and self.store.read({})["text"] == "Current session note",
                "The new write did not follow the retired write.")
        self.passed = True
        print("wxPython confirmed native writes and enforced refusal, stale approval, and write serialization.")
        self.finish()


app = wx.App(False)
verification = Verification(app)
app.MainLoop()
sys.exit(0 if verification.passed else 1)

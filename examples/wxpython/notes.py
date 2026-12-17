"""Run a confirmed Python write against a local in-memory note."""

import argparse
from pathlib import Path
import sys
from threading import Lock

import wx


SOURCE = b"""$draft = "Initial note"
$revision = 0
root = Stack([heading, saved, draft, saveButton])
heading = InlineHeader("Local note", "Review the draft before saving it for this run.")
savedQuery = Query("read_note", {revision: $revision}, {text: "Loading..."})
saved = TextContent("Saved note: " + savedQuery.text)
draft = Input("note", "Edit note", "text", null, $draft)
save = Mutation("write_note", {text: $draft})
saveButton = Button("Save note", Action([@Run(save), @Set($revision, $revision + 1), @ToAssistant("Note saved")]))
"""


class NoteStore:
    def __init__(self):
        self._lock = Lock()
        self._text = "Initial note"

    def read(self, _arguments: dict) -> dict:
        with self._lock:
            return {"text": self._text}

    def write(self, arguments: dict) -> dict:
        text = arguments.get("text")
        if arguments.keys() != {"text"} or not isinstance(text, str) or not text.strip() or len(text) > 1000:
            raise ValueError("Expected a note of 1 to 1,000 characters.")
        with self._lock:
            self._text = text
        return {}


class NoteFrame(wx.Frame):
    def __init__(self, renderer_class, mutation_class, store: NoteStore, *, show_status: bool = True):
        super().__init__(None, title="Local note in wxPython", size=(560, 330))
        self.preview = renderer_class(self, queries={"read_note": store.read},
                                      mutations={"write_note": mutation_class("the in-memory note", store.write)})
        layout = wx.BoxSizer(wx.VERTICAL)
        layout.Add(self.preview, 1, wx.EXPAND | wx.ALL, 10)
        self.SetSizer(layout)
        self.CreateStatusBar()
        self.SetStatusText("Changes last for this run")
        self.load_note()
        if show_status:
            self.status_timer = wx.Timer(self)
            self.Bind(wx.EVT_TIMER, self.show_tool_status, self.status_timer)
            self.Bind(wx.EVT_CLOSE, self.stop_status_timer)
            self.status_timer.Start(120)

    def load_note(self) -> None:
        self.session = self.preview.begin_stream()
        result = self.preview.append_chunk(self.session, SOURCE)
        if result == 0:
            result = self.preview.finish_stream(self.session)
        if result != 0:
            raise RuntimeError(f"Could not start the note preview ({result.name}).")

    def show_tool_status(self, _event: wx.TimerEvent) -> None:
        if ("mutation-declined", "save") in self.preview.diagnostics():
            self.SetStatusText("Write declined")
        elif ("tool-error", "save") in self.preview.diagnostics():
            self.SetStatusText("Could not save the note")
        elif action := self.preview.take_action():
            self.SetStatusText(action["message"])

    def stop_status_timer(self, event: wx.CloseEvent) -> None:
        self.status_timer.Stop()
        event.Skip()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binding-dir", type=Path, help="directory containing the built Python module")
    args = parser.parse_args()
    if args.binding_dir:
        sys.path.insert(0, str(args.binding_dir.resolve()))

    from openui_wx import MutationProvider, RendererPanel

    app = wx.App(False)
    frame = NoteFrame(RendererPanel, MutationProvider, NoteStore())
    frame.Show()
    app.MainLoop()


if __name__ == "__main__":
    main()

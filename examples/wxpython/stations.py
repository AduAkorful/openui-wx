"""Show a local dataset through Python queries in a native OpenUI preview."""

import argparse
import csv
from dataclasses import dataclass
from pathlib import Path
import sys

import wx


HERE = Path(__file__).resolve().parent


@dataclass(frozen=True)
class Reading:
    label: str
    station: str
    temperature: int
    humidity: int


def load_readings() -> tuple[Reading, ...]:
    with (HERE / "stations.csv").open(encoding="utf-8", newline="") as dataset:
        return tuple(Reading(f"{row['Station']} {index}", row["Station"],
                             int(row["Temperature"]), int(row["Humidity"]))
                     for index, row in enumerate(csv.DictReader(dataset), 1))


def station_readings(readings: tuple[Reading, ...], arguments: dict) -> dict:
    station = arguments.get("station")
    if arguments.keys() != {"station"} or station not in ("All", "North", "South"):
        raise ValueError("Expected one known station name.")
    selected = [row for row in readings if station == "All" or row.station == station]
    return {"station": station, "labels": [row.label for row in selected],
            "temperatures": [row.temperature for row in selected],
            "humidity": [row.humidity for row in selected]}


class SensorFrame(wx.Frame):
    def __init__(self, renderer_class, provider):
        super().__init__(None, title="Station readings in wxPython", size=(640, 610))
        self.preview = renderer_class(self, queries={"station_readings": provider})
        layout = wx.BoxSizer(wx.VERTICAL)
        layout.Add(self.preview, 1, wx.EXPAND | wx.ALL, 10)
        self.SetSizer(layout)
        self.CreateStatusBar()

        self.session = self.preview.begin_stream()
        source = (HERE / "station-report.openui").read_bytes()
        result = self.preview.append_chunk(self.session, source)
        if result == 0:
            result = self.preview.finish_stream(self.session)
        if result != 0:
            raise RuntimeError(f"Could not start the station preview ({result.name}).")

        self.status_timer = wx.Timer(self)
        self.Bind(wx.EVT_TIMER, self.show_query_status, self.status_timer)
        self.Bind(wx.EVT_CLOSE, self.stop_status_timer)
        self.status_timer.Start(120)

    def show_query_status(self, _event: wx.TimerEvent) -> None:
        error = any(code == "tool-error" for code, _ in self.preview.diagnostics())
        self.SetStatusText("Could not load readings for this station." if error else "Bundled sensor dataset")

    def stop_status_timer(self, event: wx.CloseEvent) -> None:
        self.status_timer.Stop()
        event.Skip()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binding-dir", type=Path, help="directory containing the built Python module")
    args = parser.parse_args()
    if args.binding_dir:
        sys.path.insert(0, str(args.binding_dir.resolve()))

    from openui_wx import RendererPanel

    readings = load_readings()
    app = wx.App(False)
    frame = SensorFrame(RendererPanel, lambda arguments: station_readings(readings, arguments))
    frame.Show()
    app.MainLoop()


if __name__ == "__main__":
    main()

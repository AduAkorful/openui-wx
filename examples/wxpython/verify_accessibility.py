"""Inspect the offline wxPython report and C++ Workbench over Linux AT-SPI."""

import argparse
from pathlib import Path
import subprocess
import sys
import time

import gi

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, GLib


def descendants(node):
    yield node
    for index in range(node.get_child_count()):
        child = node.get_child_at_index(index)
        if child is not None:
            yield from descendants(child)


def find(node, role, name):
    return next(
        (child for child in descendants(node) if child.get_role() == role and child.get_name() == name),
        None,
    )


def wait_for(read, message):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        try:
            observed = read()
            if observed is not None and observed is not False:
                return observed
        except GLib.Error:
            # GTK may destroy one node while a replay chunk is being delivered.
            pass
        time.sleep(0.05)
    raise RuntimeError(message)


def has_states(node, *states):
    state_set = node.get_state_set()
    return all(state_set.contains(state) for state in states)


def activate(button):
    if not Atspi.Action.do_action(button, 0):
        raise RuntimeError(f"AT-SPI could not activate {button.get_name()}.")


def check_form(app):
    entry = wait_for(lambda: find(app, Atspi.Role.TEXT, "Name"), "AT-SPI could not find the named text field.")
    submit = wait_for(
        lambda: find(app, Atspi.Role.PUSH_BUTTON, "Submit report"), "AT-SPI could not find Submit report."
    )
    if not has_states(entry, Atspi.StateType.EDITABLE, Atspi.StateType.FOCUSABLE, Atspi.StateType.SHOWING):
        raise RuntimeError("AT-SPI did not expose the form field as showing, editable, and focusable.")
    if not has_states(submit, Atspi.StateType.ENABLED, Atspi.StateType.FOCUSABLE, Atspi.StateType.SHOWING):
        raise RuntimeError("AT-SPI did not expose Submit report as showing, enabled, and focusable.")
    return entry


def focus_field(entry):
    if not Atspi.Component.grab_focus(entry):
        raise RuntimeError("AT-SPI could not focus the name field.")
    wait_for(lambda: has_states(entry, Atspi.StateType.FOCUSED), "AT-SPI did not report focus on the name field.")


def check_report(app):
    entry = check_form(app)
    focus_field(entry)
    gauge = wait_for(
        lambda: find(app, Atspi.Role.PROGRESS_BAR, "Report data"), "AT-SPI could not find the named progress bar."
    )
    if not has_states(gauge, Atspi.StateType.SHOWING, Atspi.StateType.ENABLED):
        raise RuntimeError("AT-SPI did not expose the progress bar as showing and enabled.")
    next_chunk = find(app, Atspi.Role.PUSH_BUTTON, "Next chunk")
    if next_chunk is None:
        raise RuntimeError("AT-SPI could not find the replay control.")

    def has_progress(fraction):
        gauge.clear_cache()
        minimum = Atspi.Value.get_minimum_value(gauge)
        maximum = Atspi.Value.get_maximum_value(gauge)
        current = Atspi.Value.get_current_value(gauge)
        return maximum > minimum and abs((current - minimum) / (maximum - minimum) - fraction) < 0.001

    wait_for(lambda: has_progress(0.25), "The progress bar did not expose 25% over AT-SPI.")
    activate(next_chunk)
    wait_for(lambda: has_progress(0.75), "The same AT-SPI progress bar did not update to 75%.")
    if not has_states(entry, Atspi.StateType.FOCUSED):
        raise RuntimeError("The report lost AT-SPI focus after the banner arrived.")
    activate(next_chunk)
    wait_for(lambda: Atspi.Action.do_action(next_chunk, 0), "AT-SPI could not deliver the last replay step.")
    wait_for(lambda: has_progress(1.0), "The same AT-SPI progress bar did not update to 100%.")
    check_form(app)


def check_workbench(app):
    entry = check_form(app)
    focus_field(entry)
    step = wait_for(lambda: find(app, Atspi.Role.PUSH_BUTTON, "Step"), "AT-SPI could not find Workbench Step.")
    activate(step)
    wait_for(
        lambda: any("Summary ready" in node.get_name() for node in descendants(app)
                    if node.get_role() == Atspi.Role.LABEL),
        "AT-SPI could not find the streamed banner.",
    )
    if not has_states(entry, Atspi.StateType.FOCUSED):
        raise RuntimeError("The Workbench lost AT-SPI focus after the banner arrived.")
    check_form(app)


def run_host(argv, check):
    with subprocess.Popen(argv) as host:
        try:
            def application():
                desktop = Atspi.get_desktop(0)
                for index in range(desktop.get_child_count()):
                    candidate = desktop.get_child_at_index(index)
                    if candidate is not None and candidate.get_process_id() == host.pid:
                        return candidate
                return None

            app = wait_for(application, f"AT-SPI could not find process {host.pid}.")
            check(app)
        finally:
            host.terminate()
            try:
                host.wait(timeout=3)
            except subprocess.TimeoutExpired:
                host.kill()
                host.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binding-dir", required=True, type=Path)
    parser.add_argument("--workbench", required=True, type=Path)
    args = parser.parse_args()
    if Atspi.init() != 0:
        raise RuntimeError("Could not initialize AT-SPI on the session bus.")
    report = Path(__file__).with_name("report.py")
    run_host([sys.executable, str(report), "--binding-dir", str(args.binding_dir.resolve())], check_report)
    run_host([str(args.workbench.resolve())], check_workbench)
    print("AT-SPI exposed the report and Workbench form controls and the streaming gauge.")


if __name__ == "__main__":
    main()

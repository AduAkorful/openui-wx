# Linux keyboard and accessibility verification

The offline report was tested in the C++ Workbench and independent wxPython host on Ubuntu 26.04.1 x86-64 with wxGTK 3.2.9 under Xvfb.

| Check | Verified behavior |
| --- | --- |
| Keyboard navigation | The wxPython test tabs from **Next chunk** through **Restart** to **Name**. Both hosts tab from **Name** to **Submit report**, then activate the button with Space. |
| Streaming while editing | F6 delivers the banner while **Name** has focus. The tests verify the same native field, saved edit and caret, then submit the resulting value through the host action. |
| AT-SPI form controls | Both hosts expose a showing, editable, focusable text field named **Name** and a showing, enabled, focusable button named **Submit report**. An AT-SPI client focuses the field and verifies that focus survives insertion of the banner. |
| AT-SPI progress | The wxPython gauge exposes the progress-bar role and the name **Report data**. The same accessible object reports 25%, 75%, and 100% through its value interface. |

The Linux renderer uses the visible `FormControl` label to name a directly wrapped text field, with the field's placeholder as fallback. Python factories can name their native controls with `set_accessible_name`. These names use the widget's GTK accessible object. [GTK accessibility API](https://docs.gtk.org/gtk3/method.Widget.get_accessible.html)

Manual screen reader announcements, high contrast and DPI checks, the rest of the component catalog, and Windows and macOS remain open.

## Reproduce the AT-SPI checks

Build the [Workbench and wxPython binding](../README.md) first. The probe uses the distro Python interpreter with PyGObject, the AT-SPI 2.0 introspection typelib, and the AT-SPI service. On Ubuntu these are provided by `python3-gi`, `gir1.2-atspi-2.0`, and `at-spi2-core`. Run on a private D-Bus session and virtual X11 display.

```sh
env -u NO_AT_BRIDGE GDK_BACKEND=x11 dbus-run-session -- xvfb-run -a \
  python3 -B examples/wxpython/verify_accessibility.py \
  --binding-dir build/wxpython \
  --workbench build/dev-linux/apps/workbench/openuiwx_workbench
```

The regular CTest suites run the keyboard checks as `native.workbench` and `installed_sdk.wxpython_embedding`.

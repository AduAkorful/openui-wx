# Accessibility

Generated UI is made of native wxWidgets controls, so it inherits the platform's keyboard handling and accessibility support. This page describes what is verified, what the renderer adds, and what is still open.

## Keyboard

Every interactive component is a native, focusable control. Tab order follows the component tree. Text, pictures and layout never take focus themselves, so Tab moves only between controls. While source is streaming, new components can appear above the focused control without moving focus or the caret: the renderer keeps the same native window for a control as long as its identity is stable (see [Architecture](architecture.md#widget-identity-and-reconciliation)).

Components with their own keyboard behavior:

- **ListItem** with an action, and the card items of the card blocks: the row or card is one focusable button. Enter or Space runs it, and an accent ring marks focus. Tab reaches a card before the controls inside it, such as a CompositeCardItem's footer button, which keeps its own clicks. A row or card that loses its action lets go of focus.
- **Carousel**: Previous and Next buttons page one slide at a time and are disabled at either end. Paging to an end moves focus to the other button.
- **ImageGallery**: the preview dialog steps through the images with Left and Right, or its Previous and Next buttons, and Escape closes it.
- **Slider** in range mode: one focusable control with two thumbs. Left, Right, Page Up, Page Down, Home and End move the active thumb, which a ring marks. Tab moves from the lower thumb to the upper one, then on to the next control; Shift+Tab goes back. The accessible name gives the label and both values.
- **SwitchItem**: on GTK, the platform's switch, named for the item's label. Space flips it, and so does clicking its label.
- **Chips** and **OptionCards**: each item is a focusable toggle button that Space presses. In single mode, pressing the chosen item again leaves it chosen.
- **IconButton**: shows only its icon. Its name is its tooltip and its accessible name.
- **Charts**: a plot with values is one focusable part. The arrow keys, Home and End move through its categories, slices, rings, segments or points, and show the tooltip at the chosen one. Left or Up starts from the last. Escape clears the choice, and with nothing chosen it goes on to close a dialog around the chart. Tab moves on to the chart's **Show chart values** button, which opens every value in a grid.
- **Modal**: focus moves into the dialog when it opens and returns to the control that opened it when it closes. Escape closes it.
- **Tabs** and **Accordion**: the selected page survives reordering when its item still exists.

## Accessible names

On Linux, the renderer names a text field after the visible label of the `FormControl` that wraps it, falling back to the field's placeholder. Clickable list rows are exposed as buttons named for their action label and title, such as "Read: First report". Clickable cards are buttons named by their title, or, on a background picture, by the picture's alt text, as upstream's aria-label. A chart plot has the chart role and is named for its kind, as upstream's aria-label, such as "Bar chart". Its name grows to read the part the keyboard has chosen, as its tooltip shows it, such as "Bar chart, Q1, Score: 2"; its description says to use the arrow keys. Custom controls should be named by the host: the Python binding provides `set_accessible_name(widget, name)`, which uses the widget's GTK accessible object.

## Verified on Linux

The offline report was checked in both the C++ Workbench and an independent wxPython host on Ubuntu 26.04.1 x86-64 with wxGTK 3.2.9 under Xvfb.

| Check | Result |
| --- | --- |
| Keyboard navigation | The wxPython host tabs from **Next chunk** through **Restart** to **Name**. Both hosts tab from **Name** to **Submit report** and activate it with Space. |
| Streaming while editing | Stepping the stream with F6 while **Name** has focus keeps the same native field, its edit and its caret, and the edited value is submitted. |
| AT-SPI form controls | Both hosts expose a showing, editable, focusable text field named **Name**, and a showing, enabled, focusable button named **Submit report**. An AT-SPI client focuses the field and focus survives the banner's insertion. |
| AT-SPI progress | The wxPython gauge has the progress-bar role and the name **Report data**, and reports 25%, 75% and 100% through its value interface. |

The keyboard checks run in the regular test suite as `native.workbench` and `installed_sdk.wxpython_embedding`.

## Reproducing the checks

The AT-SPI probe uses the system Python with PyGObject, the AT-SPI introspection data and the AT-SPI service (`python3-gi`, `gir1.2-atspi-2.0` and `at-spi2-core` on Ubuntu). Build the Workbench and the Python binding first, then run on a private D-Bus session and display:

```sh
env -u NO_AT_BRIDGE GDK_BACKEND=x11 dbus-run-session -- xvfb-run -a \
  python3 -B examples/wxpython/verify_accessibility.py \
  --binding-dir build/wxpython \
  --workbench build/dev/apps/workbench/openuiwx_workbench
```

## Not yet verified

- Announcements with a real screen reader
- High-contrast themes and high-DPI scaling
- Accessible names for every component in the catalog
- Windows and macOS accessibility APIs

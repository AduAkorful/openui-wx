# Changelog

All notable changes to OpenUI WX are recorded here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## Unreleased

### Added

- Documentation in `docs/`: getting started, architecture, guides for C++ hosts, host tools, custom components, wxPython and the Workbench, a C++ API reference, a limits reference, the trace file format, conformance, accessibility, testing, building and packaging, and architecture decision records.
- `CONTRIBUTING.md`, `SECURITY.md`, `.clang-format` and `.editorconfig`. Every C++ source is formatted with clang-format 21.1, which `tools/format.py` applies and checks.
- A Release workflow: a version tag builds and verifies the Linux SDK archive and the wxPython wheels for Ubuntu 26.04, Debian 13 and Ubuntu 24.04, and attaches them with their checksums to a draft release.
- An MIT `LICENSE`, installed with the SDK in `share/OpenUIWX/licenses/`, at the root of the Linux archive and in the wheel, which now declares its license in its metadata.

- A theme-derived appearance. As upstream, Card is a plain container and a sunk card a recessed, outlined panel casting upstream's shadow-m, on a page tone. Callout and TextCallout panels are tinted for their variant and carry a status icon. Tags and TagBlock tags are tinted pills. Steps have numbered markers joined by a connector. CardHeader titles are larger.
- Button variants, destructive type and sizes, mapped on GTK to the desktop theme's button styles through renderer-scoped style classes.
- An accent highlight that fades on sunk cards and callouts arriving while a stream is open, skipped when the desktop turns animations off.
- DatePicker range mode: start and end pickers that submit upstream's `{from, to}` value with YYYY-MM-DD dates, the earlier date first.
- A blocked form submission moves keyboard focus to the first visible invalid field.
- Table cells can hold components. A column built with `@Each`, such as an action column of Buttons or a status column of Tags, renders as a grid of native controls with a header band and row rules. A grid shows up to 1,024 rows. Its controls are created for the first rows and then as the rest scroll into view or keyboard focus reaches them, and rows sit in bands of sixteen that share column widths, since GTK slows as one parent fills.
- Markdown links to http and https addresses are clickable. A click is delivered as an `open_url` action when the host allows it; other schemes stay inert text.
- `ActionEvent::url` carries the address of an `open_url` action. `message` stays empty for it, as upstream.
- ImageGallery uses upstream's one- to five-tile layouts with rounded, cover-cropped tiles, a "Show All" button past five images, and a modal preview with captions, thumbnails, previous and next, and arrow keys. The grid reflows to the panel width, capped at 376 pixels tall, with upstream's narrow layouts up to 768 pixels wide, and each tile is a button that opens the preview at its image.
- ImageTextLarge shows a full-width, 180-pixel banner with rounded corners above its text.
- Image and ImageBlock take upstream's sizes. Image is cover-cropped to 3:2 across its width, rounded by 8 inside a 1-pixel border. ImageBlock is a 240-pixel band, its picture centred in a 4-pixel border over a blurred, faded copy of itself, or the picture alone at full width below 480 pixels. While a source streams, Image leaves its space blank and ImageBlock turns upstream's spinner, with no unavailable diagnostic until the source is complete.
- Card blocks lay out their grids as upstream: rows of three with pairs placed as upstream's row plans, or two for snippet and composite cards, one or two columns in narrow responsive blocks, and rows that share their tallest card's height. Carousels are fixed-width tracks with upstream's card widths and 4-pixel padding, no scrollbar, a horizontal or Shift wheel, and faded edges where more cards lie beyond. The default gap is upstream's 12 pixels, and smaller gaps hold.
- Shadows and focus outlines fall past the cards over the page, stacks and card tracks around them, as upstream's CSS draws them: upstream's downward shadow-s and shadow-m, blurred, under clickable cards and sunk cards, and a 2-pixel accent outline 2 pixels out on a focused card.
- Charts are see-through, as upstream's, showing the card or page behind them.
- Carousel fades its edges, floats round chevron buttons over them only while there is more to see, and snaps to the nearest slide after a wheel or trackpad scroll.
- Modal is drawn over the panel as upstream's dialog: a dimmed backdrop, a rounded card with a header holding the title and a close X, and a scrolling body. A click on the backdrop dismisses it, as do the X and Escape.
- EditableTable date cells open upstream's calendar popover over the page: month and year dropdowns above Sunday-first days, picked by a click or the keyboard as in react-day-picker, and shown as "Jan 5, 2026" or "Select a date" with a chevron. Column headers carry upstream's type icons.
- Chart tooltips float over the page beside the pointer, as upstream's portal does, flipping and shifting to stay inside it and letting the pointer through to the plot. They take upstream's layout: rules between the heading and each item, and one or two items stacking each name over its value. Past ten series a tooltip offers the rest, as upstream does, and a click, Enter or Space lists them all, in columns when the page is short.
- Slider range mode: a two-number value gives a two-thumb control that keeps its thumbs in order and submits both values.
- Discrete Sliders mark their steps, as upstream dots its track: the toolkit's own scale marks on a single slider, and matching marks on a two-thumb slider, coloured between its thumbs. A slider too narrow to show every step apart marks every second, fifth or tenth step, and so on.
- Icon draws 121 common Lucide names and aliases as outline vector icons in the text colour, the same on every desktop. Other names still fall back to native art.
- TextContent links are clickable on GTK: the label's own native links, delivered as an `open_url` action when the host allows it.
- IconButton is icon-only, with its name as tooltip and accessible name, and upstream's circle shape.
- Tag shows its icon and applies upstream's sm, md and lg sizes, as TagBlock does.
- SwitchItem uses the platform's switch, a GtkSwitch on GTK, beside its label and description. SwitchGroup applies its card and sunk variants.
- Chips are drawn as pills and OptionCards as selectable cards with their icon or image, both native toggle buttons tinted in the accent while chosen, laid out in wrapping rows.
- ListItem rows and the five card items are clickable as a whole, as upstream: each is one focusable button with hover, an accent focus ring, Enter and Space, named for its action. List rows draw their thumbnail or number and a chevron after the action label. Cards drop their Select button for upstream's chevron, or the visual card's badge.
- ContextCardItem and VisualCardItem pictures fill the card under a dark overlay or gradient, with white text and translucent tags. The visual card's body sits on a panel at its foot, and a pictured card is named by its alt text.
- SnippetCardItem shows a side's full heading and content as a tooltip while the side is cut short.
- Carousel slides take upstream's rounded slide frame.
- The Workbench confirms before opening an address in the browser.
- Charts answer the pointer as upstream does. Hovering shows upstream's tooltip, with its layout and number format. Bars tint the hovered category's band. Lines and areas draw a dashed crosshair and active dots. Slices and rings brighten while the rest dim. Scatter points grow while other datasets dim. Radar charts mark the hovered axis.
- Charts are keyboard accessible. A plot with values is one focusable part with the chart role. The arrow keys, Home and End move through its categories, slices, rings, segments or points, and the accessible name reads the chosen one as its tooltip shows it, such as "Bar chart, Q1, Score: 2". Escape clears the choice, and a value that streams in under it is read again.
- LineChart and AreaChart draw upstream's default natural curve, d3's monotone curve, and its step curve as d3 does. Charts are anti-aliased, and areas fade with upstream's gradient.
- The screenshot tool registers generated sample pictures as `asset:sample-1` to `asset:sample-8`.
- TextContent and MarkDownRenderer render Markdown as native blocks laid out as upstream's stylesheet spaces them: wrapping paragraphs and headings, nested bullet and ordered lists, block quotes with a bar and curly quote marks, rules and highlighted fenced code. TextContent also reads GitHub Flavored Markdown as upstream does, with tables that align their columns, task lists and bare web addresses as links, and each newline a line break.
- CodeBlock is highlighted as upstream's Prism highlighter colours it in vscDarkPlus, in 20 languages, and has upstream's Copy code button, which shows Copied to clipboard for a second.
- Accessible roles and links on Linux: headings, callouts as panels or alerts, separators, numbered Steps lists, metrics read as one sentence, and FormControl labels and hints linked to their input with label-for and description-for. A required input's label ends in an asterisk.
- FormControl shows a field's validation message in place of its hint, as upstream does, in the danger colour after an alert icon. A blocked submission sets the messages. Typing clears a text field's message and leaving it checks the field again; other inputs are checked as they change. The hint takes upstream's smaller, secondary text.
- RadioItem and CheckBoxItem show their description under the label, aligned with it, and expose it as the item's accessible description. Clicking a description picks its item.
- Text and BoldText take upstream's type scale: 14-pixel primary lines at xs, 16 at sm and md, 18 at lg, and a 14- or 16-pixel subtext, all with a line height of 1.5. BoldText is set at upstream's 560 weight. The number variant uses tabular figures, and a metric subtext is green when it starts with + and red with -.
- Text, BoldText, IconText, ImageText, ImageTextLarge and EntityList render inline Markdown as upstream does: bold, italics, code and links on one run of lines, each newline a line break. Their links open through `open_url` when the host allows it.
- IconText draws upstream's icon badge: a 16-pixel icon on a 36-pixel rounded square tinted for its variant: neutral, info, success, warning, danger or inverted.
- ImageText draws upstream's avatar, its picture cropped to fill a 40-pixel rounded square.
- Markdown and card text can be selected with the pointer and copied with Ctrl+C or the text's menu, as a browser's can. Tab still passes over the text. Text in clickable rows and cards stays part of the row or card.
- SnippetCardItem keeps each line on one line, ending in an ellipsis, and sets its value side against the card's end, as upstream.
- Every Lucide 0.575.0 icon, the version upstream pins, generated from `lucide-react` by `tools/icons/generate_lucide.py` and drawn from Lucide's own outlines. Icon names resolve as upstream resolves them, and a name no icon answers to shows its category's icon or a dotted circle, as upstream, in place of native art or text. Lucide's license is installed with the SDK.
- A HorizontalBarChart whose rows scroll shows upstream's Scroll up and Scroll down buttons beside them in place of a scroll thumb, each shown while it can scroll.
- A click on an EditableTable date cell selects it, and a click on the selected cell opens its calendar, as upstream. Enter and Space open it at once.
- A discrete two-thumb Slider dots its steps inside a 10-pixel track, as upstream, in place of marks under it.
- A wrapping Stack justifies each wrapped line, as upstream's flex-wrap lines, where it used to pack them at the start.

### Changed

- Reorganized the source tree for maintainability. The renderer lives in `src/renderer/`, split into `charts/`, `controls/`, `layout/`, `markdown/` and `platform/`. The Workbench is split into `apps/workbench/src/` and `apps/workbench/tests/`, and the upstream conformance fixtures moved to `tests/conformance/upstream/`. Public headers, CMake target names and the installed SDK layout are unchanged.
- EditableTable date cells are no longer typed: they are picked from the calendar, as upstream offers no typed dates.
- Image and ImageBlock no longer print their alt text under the picture, as upstream does not; it stays their tooltip and accessible name.
- ListBlock rows are spaced as upstream: 18 pixels apart, or 12 in a small list, with a row that has an action padded 12 over its hairline. A row with a subtitle sets its text at the top beside an indicator 4 pixels down, and small lists put 10 pixels between indicator and text.
- CompositeCardItem compacts its parts as upstream: body Text and BoldText are extra small, condensed charts 180 pixels tall, and lists, entity lists, tag blocks and buttons small, with entity lists losing their header and footer. Its parts are 12 pixels apart inside a 12-pixel inset, and its footer stacks the price over a full-width button at the card's foot.
- The Table coverage no longer lists column sorting or virtualization as gaps, since upstream's Table has neither.
- TextContent is now listed as native in the component coverage: it already rendered Markdown formatting through native label markup.
- MarkDownRenderer draws its card and sunk variants as upstream's rounded panels, and is no longer a rich text control.
- TextContent and MarkDownRenderer are each a panel holding one native control per block, rather than a single `wxStaticText` or `wxRichTextCtrl`. The panel's label is the whole text, one block per line, so a host reads it with `GetLabel()`.
- The SDK no longer needs the wxWidgets richtext library.
- A LineChart or AreaChart without a variant draws upstream's natural curve rather than straight segments.
- Single-choice Chips and OptionCards are toggle buttons rather than a radio box. As before, a choice moves between items and is never cleared.
- The C++ API reference and embedding guide said an `open_url` action's address was in `message`; it is in the new `url` field.
- Neutral tag pills are a wash of the text colour over what is behind them, so they keep their contrast on light pages.
- Chart value axes are niced and ticked on round values, as upstream's d3 scales are: 0, 5, 10, 15, 20 rather than 0, 5.5, 11, 16.5, 22. A vertical axis takes a tick for about every 40 pixels of plot height. A horizontal axis takes as many as its captions fit, and on horizontal bars its end captions line up with the axis ends. Captions carry as many decimals as the step needs and are drawn in the secondary text colour, over a dashed gridline at every tick.
- RadioGroup is a group of native radio buttons rather than a radio box, and has no checked item until a value is chosen, as upstream. It no longer shows a "No selection" item.
- EntityList rows are spaced and divided as upstream's: 12 pixels of padding and gap with a hairline between rows. Each cell takes up to half the row and long values wrap. Values are heavy, number values use tabular figures rather than a monospaced face, a default list's footer total is larger, and the header takes the secondary colour.
- MetricIndicatorInline and MetricIndicatorWithStrikethrough take upstream's type: a heavy value, 14-pixel trend, previous value and subtext, and a trend written as upstream's +5.5% without an arrow.
- An ImageText picture fills a 40-pixel square by default, upstream's avatar size, rather than 48 pixels.
- Modal is no longer a separate native dialog window: its backdrop and card are child windows of the renderer panel, sized to it, so a host finds the modal's content inside the panel.
- Carousel and card-block carousels hide their scrollbar and scroll by pixels; Carousel's paging buttons are hidden, rather than disabled, at either end.
- Added `CMakePresets.json` with `dev`, `dev-live`, `sdk-only`, `release` and `linux-package` presets, and an `OPENUIWX_WARNINGS_AS_ERRORS` option.
- HorizontalBarChart lays out its rows as upstream: each category's name in a band above its bars, which are 16 pixels thick and round their outer ends, at a fixed row height. A long name has the plot's full width before it is cut short. Past 600 pixels the rows scroll under a fixed value axis, by the wheel a row a notch or to the row the keyboard is on, rather than squeezing together and dropping names.
- Modal opens as upstream's does: over 150 ms of ease-out the backdrop and the card's shadow fade in while the card rises into place. It stays still when the desktop turns animation off.

### Fixed
- A card inside an accordion section casts its shadow, as one inside a tab's page or on the page already did.

- Long TextContent paragraphs ran past the right edge of the panel. They now wrap to the panel's width.
- The rounded corners of an ImageTextLarge banner showed the toolkit's default window colour instead of the page behind them.
- Text, pictures and layout panels were invisible Tab stops. They no longer take keyboard focus; the controls inside them still do.
- A row or card that loses its action lets go of keyboard focus instead of keeping it.
- Tab passed over the links in Markdown and card text, because wxGTK's focus handling skips every static text. Tab now stops at each link, and Enter opens it.
- A card's tags take the picture's look when the picture streams in after them.
- Chart axes wrote values from 1,000 up in exponent notation, such as 1e+03. They now shorten them with K, M, B and T, as upstream's axes do.
- Axis captions round an exact half away from zero, as upstream's do, so a tick at 12,500 reads 13K rather than 12K. A tick near the largest number a double holds was captioned with hundreds of digits; it now takes an exponent, as upstream's does.
- Pie and radial chart legends wrote values from 1,000 up in exponent notation. They now group thousands, as the tooltip does.
- Radar chart legend names could run past the chart's edge. The legend now makes room for its widest name and shortens longer names.
- Hairline outlines on cards, sunk cards, callouts, the modal and chart tooltips were drawn half a pixel off, blurring across two pixels on their top and left edges. They are now one crisp pixel.
- The dashed guide through a hovered line or area chart category blurred across two pixels. It is one crisp pixel now.
- Tab pages were laid out before GTK gave them their size, squeezing their tables, charts and buttons into a 12-pixel box for a moment and filling the log with GTK allocation warnings. A new page now takes its notebook's page area first.
- The workbench split its window before it was sized, so the inspector pane was held at its 250-pixel minimum. It now opens at the intended split.

## 0.1.0 - 2026-12-19

First release of the native wxWidgets renderer for streamed OpenUI Lang.

### Added

- `OpenUIWX::Renderer`, a C++20 wxWidgets panel that renders OpenUI Lang as it streams in, keeping native focus, caret, selection and form edits across updates.
- Rendering for all 82 components of the OpenUI standard library (60 fully native, 8 with documented gaps, 14 data elements consumed by their parent): forms and inputs (including masked password input), tabs, accordions, tables and editable tables, area, bar, line, pie, radar, scatter and step charts, Markdown, images, galleries, carousels, modals, lists and card blocks.
- Upstream flex layout for `Stack` and `Card`.
- Reactive state, typed actions, form validation and edit patches through the pinned `openui-lang` 0.1.1 runtime.
- Host tools: allow-listed read-only queries and mutations that require native confirmation.
- A registry for host-supplied native components, in C++ and in wxPython.
- `OpenUIWX::Core`, a dependency-free UTF-8 stream boundary that handles split code points and enforces a source size limit.
- GTK accessible names for rendered controls.
- The Workbench developer application: bundled offline replay, a local source editor with chunked streaming, source, component, state and renderer profile inspectors, trace capture, replay, seeking, divergence reports, failing-prefix export and a `--check-trace` command.
- Live generation in the Workbench through OpenAI, OpenRouter or a local OpenAI-compatible server, using the system prompt generated by the pinned upstream library.
- A wxPython binding with installed-SDK examples for reports, queries and confirmed writes, distributed as Linux wheels for Python 3.12, 3.13 and 3.14.
- A relocatable Linux SDK archive with the offline Workbench and C++ examples.


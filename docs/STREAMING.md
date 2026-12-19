# Streaming and the native panel

An independent wxWidgets application can link the installed `OpenUIWX::Renderer` target. It owns the application, top-level window and event loop. A wx parent window owns each `openui::wx::RendererPanel`.

Call `begin_stream()` to get a panel-local session ID. Pass the same ID to `append_chunk()` for arbitrary UTF-8 byte partitions and to `finish_stream()` for final parsing. Calls for an old ID return `stale_session`. Cancellation before or after the final chunk, or a fatal stream error, retains the last native snapshot and disables its controls. A new session clears old widgets, errors and runtime state. A finished session remains interactive. Use `replace_document()` with a fresh session for a single batch parse.

Construction, destruction, callbacks and session updates use the GUI thread. The panel runs parsing and evaluation synchronously without a worker. A host receiving data on a worker must post it to the GUI thread and manage the panel's lifetime and session ID. Input, stream updates and actions are ordered by the GUI event loop. Stream updates reentered during a native layout return `busy`. Every successful runtime update advances the action revision. Removed controls are hidden and detached immediately and destroyed after their current event returns. A host action handler runs after the current widget tree is applied, and receives owned data for the duration of the callback.

The source stream has a configurable byte limit, initially 1 MiB. The adapter accepts at most 1,024 materialized widgets and the native input adapter caps user-entered text at 16,384 characters. The runtime handles incremental parsing, bounded evaluation and state. Its private ABI exposes borrowed views valid until the next operation. Rust panics are caught at the ABI boundary. An adapter failure closes the session and preserves its last applied widgets. Transport errors such as invalid or truncated UTF-8 have distinct codes and return values.

## Widget identity

The panel keys each occurrence by its parent, component slot and component type. When the runtime supplies a statement ID, siblings use that ID and a repeated-reference ordinal. Inline siblings and elements without statement provenance use their position in the evaluated slot. This covers conditional branches where the current runtime drops the statement ID. The same statement can appear under several sizers with separate native instances. Named input controls retain their wxWindow when a compatible sibling arrives above them. Tab items and accordion items use their canonical values when present. Reordering tabs preserves the selected page when its key still exists. Model updates avoid rewriting unchanged text, and explicit replacement text clamps selection and caret to the new length. Anonymous siblings may change identity when their evaluated positions change. IME composition, selection across platform backends and scroll retention need separate verification.

## Supported milestone behavior

Stack and Card lay out their children with the upstream flex parameters: direction, gap tokens, cross-axis alignment, justification and wrapping rows, and Card draws its card, sunk and clear variants. The panel includes single-line, masked password and multiline text input, single and multiple choice, checkbox and switch groups, single-thumb sliders, and single-date input. It also projects tabs, accordion sections, read-only tables, grouped and signed stacked bars (vertical and horizontal), linear and step line, and linear and step area charts, circular and semicircular pie and donut charts, radial charts, scatter plots, radar charts, and single stacked bars with optional data grids, native Markdown, registered images, native icons, entity lists, list items, metric indicators, snippet, overview, context, composite and visual card blocks, paged carousels, modal dialogs and editable tables. A Slice placed in the tree renders nothing, as upstream, and the pinned validator rejects Slice elements as chart labels. The catalog report lists supported properties, evidence and gaps for all pinned signatures. [Component coverage](COMPONENT_COVERAGE.md)

Polar charts retain source category order. Pie and donut angles represent shares of the positive total, and radial rings scale to the largest positive sample. Zero and missing samples occupy no filled angle. Negative samples remain available in the values grid and raise a diagnostic. Single stacked bars use the same positive-share rules. The projection is limited to 128 categories, and the values grid exposes categories that do not fit the drawing legend. Scatter plots retain finite signed X and Y coordinates and optional Z values, using positive Z to vary the marker area. Incomplete points are deferred, and limits are 12 datasets, 128 points per dataset and 1,024 points total. Radar charts require at least three axes and use a shared signed scale including zero. Missing values leave gaps between adjacent spokes.

Markdown uses a selectable, read-only wxRichTextCtrl for MarkDownRenderer and escaped native static-label markup for TextContent. The subset supports ATX headings, single-line emphasis, strong emphasis, inline code, fenced code blocks, unordered bullets, numbered text and blockquotes. Physical line breaks are preserved. Links display their label and destination as inert text; images and raw HTML are literal text. No URL attribute, HTML loader, or resource fetch is used. Nested and reference links, tables, complex lists and exact styling parity remain open. The adapter caps Markdown display at 32 KiB of UTF-8 and 512 source lines, reporting truncation; inline formatting is limited to 512 tokens with a visible notice and 1 KiB per matched span. Rich text scrolls within a bounded native control, and compatible edits retain selection offsets.

The runtime handles `@Set`, `@Reset`, `@Run` and `@ToAssistant` for the panel's Button and IconButton. A host event carries its kind, session, revision, widget and statement IDs, action name, parameters, message, form name, form state and optional context. Form state and context are JSON. URL and library-defined action events require explicit host opt-in. The URL path accepts HTTP(S) requests without credentials and leaves consent and opening to the host. The adapter validates supported fields and preserves typed form values before generating an action and rejects submission when a field cannot be represented by the native adapter.

EntityList renders native key/value rows, right-aligned numeric cells, and optional header/footer rows in the default size. Compact lists omit the header and footer. ListBlock supports numbered or host-approved thumbnail rows and optional native action buttons. Named items retain identity and updated ordinal across insertions and reordering. List item actions use the title and page scope, and disappear when the action is removed. Replay disables actions. The native projection limits both list bodies to 128 entries. Metric indicators display the provided value, subtext, optional struck-through previous value and signed percentage with arrow and colour. Non-finite or incomplete trends stay hidden, and negative trend magnitudes are diagnosed.

Card blocks use native bordered cards with the existing media, text, metric, chart, list, tag and button children. Grid cards use two columns and can reflow to one column at narrow widths. Every block except SnippetCardBlock also accepts the carousel layout, which uses a horizontally scrollable native track. Context cards show a plain or Tag title and a bold inline Markdown body, with a theme-aware tint for `bgColor: "gray"`. Composite cards stack an optional header, the body components and a footer row holding the price and a footer button with its own action. Visual cards show a Tag and a BoldText body. Context and visual `bgImageSrc` values resolve only against host-registered images and render as a bounded banner above the card text; a context background image replaces the tint, as upstream. Numeric and pixel-string gaps are bounded to 0–32 DIP; unknown gap strings are diagnosed. Blocks project at most 32 items. Nonempty item IDs identify cards within a block across edits and reordering, duplicate IDs are diagnosed and the first retained. Named statements or occurrence positions identify cards without IDs.

Carousel projects each inner children list as a 280-pixel bordered slide on the same horizontally scrollable native track, keyed by position as upstream. The sunk variant tints the slides. Native Previous and Next buttons beside the track page one slide at a time, starting from the first slide whose left edge is in view, and are disabled at either end; paging to an end moves keyboard focus to the other button. Streaming more slides keeps the existing slide windows and the current scroll position. Upstream edge fade masks, scroll snapping and overlay buttons are not reproduced.

Modal is a native modeless dialog owned by a hidden placeholder in the layout, so streaming updates keep flowing while it is shown. It opens while its open value is true: a `$binding` from the store, the form's `open` field, or the literal. Its width follows the upstream sm, md and lg sizes (400, 560 and 720 pixels), capped at 90% of the display, and its height fits the content up to 85% of the display, with a scrolling body. Content is projected only while the modal is open, as upstream unmounts it. Close, Escape and the window close button write false back through the binding or the `open` field. While a modal is shown the generated page behind it is disabled. Focus moves into the dialog when it opens and returns to the control that opened it when it closes. Editing an open modal's title, size or children keeps the same dialog and content windows; removing it destroys the dialog. During replay a modal closes locally without writing state. The upstream backdrop styling, header X button and click-outside dismissal are not reproduced.

EditableTable renders a native data view with editable cells. Text and url columns use text editors; number columns use a text editor whose value parses like `parseFloat`, or 0 when there is no leading number; date columns accept YYYY-MM-DD and restore the previous value when the entry is not a date; select columns use a native choice editor that shows option labels and stores option values. Column headers, widths and positional row values follow upstream, and a saved form field replaces the streamed data. Edits stay local, are kept when more rows stream in, and are counted in a changes bar with Reset and Save Changes that appears only while there are edits. Save Changes writes the whole table as the form field named by the table and sends a Save Changes continue-conversation event with that form's state, as upstream. Saving is disabled during replay. Dates are stored as YYYY-MM-DD rather than upstream's timezone-dependent timestamp, and there is no calendar popup.

Shared card actions use a native Select button with the item title as its accessible context. They are disabled during streaming and replay. Each ToAssistant step receives the upstream Selected item JSON suffix for the card type: the current item index and ID, plus the title, subtitle and snippet value or overview metric value; the context title, body, colour and image; the composite header text and image alt, body count, footer price and footer button label; or the visual tag, body, subtext and image. Existing context is retained and other action steps pass through the renderer's existing authorization and validation path. Full card-surface activation, tooltip styling and platform accessibility remain open.

## Host-approved media

Images resolve only against a panel's host-registered, predecoded bitmaps. Before the first session, on the GUI thread, use `panel.register_image("asset:logo", bitmap)` in C++ or `panel.register_image("asset:logo", wx.Bitmap(...))` in wxPython. The source identifier is an opaque, exact match. A host can load its own approved bundled image with wxWidgets before registration. The renderer never opens a generated path, URL, data URI or network connection. Resources remain available across fresh sessions and offline replay. Unregistered or unresolved sources produce alt-text fallbacks and diagnostics.

Registration accepts at most 64 entries of up to 2,048 pixels per dimension and 16 Mi pixels total, with a bounded scale cache cleared for each session. Keys are at most 2 KiB, cannot contain NUL, and duplicates are rejected. Display images preserve aspect ratio in size-limited native bitmap controls. Image galleries render at most 16 entries in a two-column native layout. The built-in icon map selects only known wxArtProvider identifiers by a small set of names and categories. Unknown icons retain a readable fallback. IconButton uses a native labelled bitmap button and the existing typed action pipeline, with actions disabled during streaming and replay. Modal gallery previews, dynamic resource loading, the complete upstream icon set and per-platform accessibility remain open.

## Host-registered native components

Pass a `NativeComponentRegistry` as the fourth argument to the `RendererPanel` constructor. Each entry names an OpenUI component, declares its positional properties, and supplies a factory and a property update callback. The registry belongs to the panel and is fixed for its lifetime. The runtime rejects duplicate or reserved names and schemas with more than 32 components or 16 properties per component. Properties support strings, finite numbers, and booleans. An omitted optional property arrives as `std::monostate`.

A registered leaf can be the root or appear in a supported container’s content. Required properties must resolve before the widget mounts. The factory creates a new child of the supplied parent on the GUI thread. The renderer owns the child through that parent and reuses it while the component key remains stable. The update callback receives resolved values only when they change. Values are borrowed for the callback. A factory failure displays a fallback and records a `native-component-failed` diagnostic. An update exception disables the instance and records the same diagnostic.

These callbacks are trusted host code. They should keep their widgets alive and avoid reentering the renderer. A registration supplies display properties and a native widget. Writes to runtime bindings and actions from custom widgets are outside this slice.

The Data Inspector shows the contract in use. Its program calls `WxSensorSummary(station, count, temperature)` and `WxHumidityGauge(label, percent?)` with values from an allowlisted local query. The optional humidity percentage is omitted when the selected station has no readings. [Data Inspector](../examples/data-inspector/main.cpp)

## Local Workbench source

The Local Source editor runs offline. A batch run starts a fresh session using the current draft. A streamed run captures the draft and byte chunk size at the start. Later editor changes apply to the next run. The source inspector displays the valid UTF-8 prefix while a code point is split across chunks. The editor remains available to correct language errors reported by the renderer.

Stopping a local stream retains the last native snapshot and disables its controls. Running another draft or returning to offline replay starts a new session. Both local execution modes use the public SDK calls that power replay and live generation.

## Developer inspection

Pass `InspectionMode::enabled` when constructing a renderer to access its latest `inspection()` snapshot on the GUI thread. It contains the session and revision, projected components in parent-first order, and the runtime store as JSON. Stable component keys correspond to the renderer's reconciliation keys. The store can contain user-entered values, including scoped form edits, and a host controls how it displays or retains them. The Workbench displays these values in memory.

Call `set_stream_profiling(true)` on the GUI thread to measure append, batch, and finish updates. Read the borrowed `stream_profile()` immediately after the update. The runtime duration covers the runtime call, including parsing and evaluation. Native reconciliation covers the projected view, widget reconciliation, and layout. A skipped phase has no duration. Widget events carry a session-local native instance number and the component and statement identifiers when available. Removal records when a widget leaves the preview and is queued for destruction. Replacing a widget records the outgoing and incoming instances. The panel bounds each update to 128 widget events and counts omitted events.

## Edits and offline tool providers

Use `apply_edit(session, patch)` with a completed patch after finishing a stream or replacing a document. A compatible edit keeps its widget identity and dirty state. A malformed UTF-8 patch or an oversized result is rejected before changing the active program. Wait for pending mutations to resolve or decline them before editing.

Configure exact query and mutation names with `RendererOptions::allowed_tools`. The default is an empty tool list. Call `poll_tools(session)` from a GUI timer to get the current requests and drive refresh intervals and timeouts. Key asynchronous work by panel identity, session and request ID. Deliver the result back to the originating panel on the GUI thread. Drop work for requests that disappear, and invalidate host callbacks when the panel is destroyed. Use `cancel_stream(session)` to end the whole session and discard further results.

A mutation appears as a pending proposal with its tool and arguments. Confirm it with the user before calling `confirm_mutation(session, id, true)` and before executing the provider. On refusal, call `confirm_mutation(session, id, false)`. The panel accepts a completion for a confirmed mutation once. A failed mutation stops its suspended action sequence. A successful mutation resumes the sequence with the originating widget and statement IDs.

The broker bounds each panel to 32 pending requests, 1 MiB of JSON per tool argument/result, a 30-second deadline and a 250-ms minimum query refresh interval. Mutation requests are serialized per panel. Providers should apply their domain schemas, resource and authorization rules, cancellation and idempotency using the request metadata. The renderer performs no network or filesystem effects on their behalf.


## Python query providers

Pass a mapping from exact query names to Python functions when constructing a wxPython `RendererPanel`. The example's loaded dataset is immutable, and its provider validates the station argument before looking up readings.

```python
panel = RendererPanel(parent, queries={"station_readings": read_station})
session = panel.begin_stream()
panel.append_chunk(session, source_bytes)
panel.finish_stream(session)
```

The C++ broker allows reads only for names registered in the query mapping. After the stream finishes, the panel polls on the GUI thread and submits enabled requests to a pool of up to four workers per panel. A provider receives its decoded arguments as a dictionary and returns a JSON-compatible value. It must be thread-safe and avoid calling wxWidgets from the worker. Exceptions and invalid results produce the generic `tool-error` diagnostic, available through `panel.diagnostics()`.

The broker accepts results only for the current request ID and session. Pending work from an earlier session or a destroyed panel loses its delivery path, and queued work can be cancelled. A running Python function can finish after cancellation or window close. Use finite I/O timeouts in providers so those workers can also finish when the process exits. The broker's own request timeout limits how long a result can be applied.


## Python mutation providers

Register writes separately from reads using `MutationProvider`. Supply a host-authored description of the affected resource and a function that validates the arguments and performs the write.

```python
panel = RendererPanel(parent, queries={"read_note": store.read},
                      mutations={"write_note": MutationProvider("the in-memory note", store.write)})
```

A generated action can propose an allowlisted mutation. The native confirmation shows the resource, tool name, and complete JSON arguments before a worker can run. **No** is the default and closing the confirmation declines it. The panel declines proposals whose review exceeds 4 KiB. After **Yes**, the C++ broker checks the session and request again before the worker starts. A successful result resumes the originating action. A provider failure ends the action and records a diagnostic.

The panel runs at most one approved write at a time, including across restarts. Cancellation retires its request and discards any late result. A provider that already started can still finish its write. Hosts own validation, resource authorization, and idempotency for durable effects.

## Python native components

Pass a tuple of `NativeComponent` definitions as `native_components` when constructing a wxPython `RendererPanel`. Each definition declares a component name, an ordered tuple of `NativeProperty` schemas, a factory, and an updater. OpenUI Lang calls the component by its registered name with positional properties. The renderer uses the same schema validation and reconciliation as C++ factories.

The factory and updater run on the wx GUI thread. The factory receives a borrowed `wx.Panel` and creates one direct child. Return that live, parent-owned `wx.Window` and put any subordinate widgets inside it. Use the supplied mount only while creating the control. Let wxWidgets parent ownership handle destruction and keep both callbacks synchronous.

The updater receives the original Python control and a tuple of properties in declaration order. Values arrive as `str`, `float`, `bool`, or `None` for an omitted optional property. The renderer updates the control after creation and whenever those values change. A callback exception records `native-component-failed` for that instance. The renderer uses a placeholder for a failed factory and disables controls whose update failed. [Offline report example](../examples/wxpython/report.py)

On Linux wxGTK, call `openui_wx.set_accessible_name(widget, name)` on the GUI thread to label a custom control for assistive technology. Use a stable name when the widget already exposes a changing value through its native role. The offline report names its progress bar **Report data** and leaves the percentages to the native value interface. [Linux accessibility verification](ACCESSIBILITY.md)

## Workbench replay file format

Version 1 uses an eight-byte signature, `OUWXTR1` followed by a line feed. Two little-endian unsigned 64-bit words follow, the original renderer session ID and event count. The format covers source transport and stores raw bytes without redaction. The payload consists of source bytes delivered to the renderer. Sensitive material present in generated or drafted source is stored verbatim. Use the separate JSON Lines summary for metadata-only sharing.

Each event has nine little-endian unsigned 64-bit words, in order.

| Word | Meaning |
| --- | --- |
| 1 | One-based sequence number |
| 2 | Relative monotonic timestamp in milliseconds |
| 3 | Inspection revision |
| 4 | Kind. Codes 0 through 4 are begin, append, batch, finish, and cancel. |
| 5 | Result. Codes 0 through 9 are applied, stale session, closed, byte limit, invalid UTF-8, truncated UTF-8, runtime failure, wrong thread, busy, and tool rejected. |
| 6 | Component count |
| 7 | Diagnostic count |
| 8 | FNV-1a fingerprint of component types, parent positions, and diagnostic codes |
| 9 | Raw source byte count, followed by that many bytes |

The file has at most 4,096 events and 1 MiB of source bytes. A sequence begins with a successful begin event and ends with a batch, finish, cancel, or renderer failure. Import rejects unsupported versions, unknown codes, invalid ordering, missing bytes, and trailing bytes. Replay recomputes the update result, component structure, and diagnostic codes. Relative times describe the original capture. The Workbench uses them to set the renderer's logical clock at each event during timed playback, stepping, seeking, and CLI checks. Playback speed changes the wait between events. CLI checks advance through the events immediately.


Version 2 starts with `OUWXTR2` and a line feed. It extends v1 with text-field interaction events when the user opts in before the session. Kind 5 records a native text edit and puts its UTF-8 value in the payload. Kind 6 records a text control's focus and caret, with an empty control key representing focus outside the supported fields. The field key is the renderer's logical instance key. Password fields are outside the text recorder's supported controls.

In each v2 event, three additional little-endian unsigned 64-bit words follow the original nine words. They contain the control key's UTF-8 byte length, the caret position, and the FNV-1a fingerprint of the runtime store at that boundary. The payload follows in two parts, the source or edited text bytes and then the control key bytes. The 1 MiB budget covers both parts across the capture.

Replay applies edits through the runtime's native input path and checks the store fingerprint at each boundary. The visible Workbench restores focus to the recorded text control when it is available. The hidden CI checker validates control identity, caret position, and store fingerprints. Focus outside native text fields is represented as a focus-clear event.


Version 3 starts with `OUWXTR3` and a line feed. A third header word follows the session ID and event count. Bit 0 indicates native text interaction, and bit 1 marks a saved prefix. An unset flag word describes a complete source-only trace. Each event retains the original nine words and, for text interaction files, the three v2 words. Three additional words follow those fields.

| Word | Meaning |
| --- | --- |
| 1 | Structural detail present, 0 or 1 |
| 2 | Component detail byte count |
| 3 | Diagnostic detail byte count |

The payload contains source or edited text, the control key when present, the component detail, and the diagnostic detail in that order. Component lines contain a type identifier and a tab followed by the zero-based parent index or `root`. Diagnostic detail is one code per line. Both use line-feed terminators. Import checks row counts, parent indexes, and consistency with the event's structural fingerprint. Versions 1 and 2 provide comparable counts and fingerprints.

New recordings keep details where the types and codes fit a 4 KiB budget per event and 1 MiB across the trace. When an event exceeds those limits, the recorder retains its counts and fingerprint. The **Differences** tab shows each side of the comparison, and **First difference** rebuilds the preview at the earliest mismatch observed by the replay. Source offsets are zero-based byte ranges in the attempted stream. The displayed chunk excerpt is capped at 512 bytes. The first-difference JSON written by the CLI contains results, counts, and fingerprints.


A failing-prefix export contains the original events from the start through the first observed mismatch, inclusive. A marked prefix can contain only the begin event, or end at an intermediate source or interaction event. Import still requires a valid begin and rejects events after any recorded stream termination. The Workbench and CLI replay only the stored events. The prefix format preserves the original offsets, timings, and expected observations for those events.


Version 4 starts with `OUWXTR4` and a line feed. It retains the v3 header and adds four little-endian unsigned 64-bit words after the structural detail fields and before the payload. They describe measurement flags, runtime nanoseconds, native reconciliation nanoseconds, and the byte count of the widget payload. Flag bits 0 through 3 indicate a profile, a runtime duration, a native reconciliation duration, and widget payload omitted at the capture limit. Duration words are zero when the corresponding phase flag is unset.

Widget observations follow the v3 payload. Each line contains an operation (`Created`, `Updated`, `Moved`, or `Removed`), a positive session-local widget ID, a component identifier, and a statement identifier. Fields are space-separated and a dash represents an unavailable identifier. An optional final `Omitted N - -` line gives the number of additional operations omitted for that event. The payload is bounded at 4 KiB per event and 512 KiB per capture. Widget observations exclude resolved component property values and internal reconciliation keys. Replay measures each event again, while captured measurements remain available in the Renderer tab. Neither set of measurements participates in parity checks. The reader also accepts versions 1 through 3.

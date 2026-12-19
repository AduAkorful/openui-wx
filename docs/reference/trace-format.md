# Workbench trace file format

A trace file (`.ouwxtrace`) records one renderer session: every chunk of source delivered, how the renderer responded, and optionally the user's text edits. The [Workbench](../workbench.md) writes and reads these files, and `openuiwx_workbench --check-trace` replays them for regression testing.

All integers are little-endian unsigned 64-bit words. Files contain raw source bytes without redaction, so anything sensitive in the generated or drafted source is stored verbatim. Use the Workbench's JSON Lines summary to share metadata only.

The current writer produces version 4. The reader accepts versions 1 to 4.

## Version 1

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

## Version 2

Version 2 starts with `OUWXTR2` and a line feed. It extends v1 with text-field interaction events when the user opts in before the session. Kind 5 records a native text edit and puts its UTF-8 value in the payload. Kind 6 records a text control's focus and caret, with an empty control key representing focus outside the supported fields. The field key is the renderer's logical instance key. Password fields are outside the text recorder's supported controls.

In each v2 event, three additional little-endian unsigned 64-bit words follow the original nine words. They contain the control key's UTF-8 byte length, the caret position, and the FNV-1a fingerprint of the runtime store at that boundary. The payload follows in two parts, the source or edited text bytes and then the control key bytes. The 1 MiB budget covers both parts across the capture.

Replay applies edits through the runtime's native input path and checks the store fingerprint at each boundary. The visible Workbench restores focus to the recorded text control when it is available. The `--check-trace` command validates control identity, caret position, and store fingerprints. Focus outside native text fields is represented as a focus-clear event.

## Version 3

Version 3 starts with `OUWXTR3` and a line feed. A third header word follows the session ID and event count. Bit 0 indicates native text interaction, and bit 1 marks a saved prefix. An unset flag word describes a complete source-only trace. Each event retains the original nine words and, for text interaction files, the three v2 words. Three additional words follow those fields.

| Word | Meaning |
| --- | --- |
| 1 | Structural detail present, 0 or 1 |
| 2 | Component detail byte count |
| 3 | Diagnostic detail byte count |

The payload contains source or edited text, the control key when present, the component detail, and the diagnostic detail in that order. Component lines contain a type identifier and a tab followed by the zero-based parent index or `root`. Diagnostic detail is one code per line. Both use line-feed terminators. Import checks row counts, parent indexes, and consistency with the event's structural fingerprint. Versions 1 and 2 provide comparable counts and fingerprints.

New recordings keep details where the types and codes fit a 4 KiB budget per event and 1 MiB across the trace. When an event exceeds those limits, the recorder retains its counts and fingerprint. The **Differences** tab shows each side of the comparison, and **First difference** rebuilds the preview at the earliest mismatch observed by the replay. Source offsets are zero-based byte ranges in the attempted stream. The displayed chunk excerpt is capped at 512 bytes. The first-difference JSON written by the CLI contains results, counts, and fingerprints.

### Failing prefixes

A failing-prefix export contains the original events from the start through the first observed mismatch, inclusive. A marked prefix can contain only the begin event, or end at an intermediate source or interaction event. Import still requires a valid begin and rejects events after any recorded stream termination. The Workbench and CLI replay only the stored events. The prefix format preserves the original offsets, timings, and expected observations for those events.

## Version 4

Version 4 starts with `OUWXTR4` and a line feed. It retains the v3 header and adds four little-endian unsigned 64-bit words after the structural detail fields and before the payload. They describe measurement flags, runtime nanoseconds, native reconciliation nanoseconds, and the byte count of the widget payload. Flag bits 0 through 3 indicate a profile, a runtime duration, a native reconciliation duration, and widget payload omitted at the capture limit. Duration words are zero when the corresponding phase flag is unset.

Widget observations follow the v3 payload. Each line contains an operation (`Created`, `Updated`, `Moved`, or `Removed`), a positive session-local widget ID, a component identifier, and a statement identifier. Fields are space-separated and a dash represents an unavailable identifier. An optional final `Omitted N - -` line gives the number of additional operations omitted for that event. The payload is bounded at 4 KiB per event and 512 KiB per capture. Widget observations exclude resolved component property values and internal reconciliation keys. Replay measures each event again, while captured measurements remain available in the Renderer tab. Neither set of measurements participates in parity checks. The reader also accepts versions 1 through 3.

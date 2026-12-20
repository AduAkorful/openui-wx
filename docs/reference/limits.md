# Limits

OpenUI WX treats OpenUI Lang source as untrusted. Every resource that source can make the renderer allocate or draw has a fixed bound. When source exceeds a bound, the renderer records a diagnostic and degrades the affected component; it does not crash or block the GUI thread.

Only the source byte limit is configurable. The other bounds are fixed in this release.

## Sessions and input

| Resource | Limit | Behavior at the limit |
| --- | --- | --- |
| Source bytes per session | 1 MiB by default, set with `RendererOptions::source_byte_limit` | The stream ends with `byte_limit`. The last snapshot stays on screen, disabled. |
| Edit patch result | Same as the source limit | The edit is rejected before the active program changes. |
| Materialized components | 1,024 per projection, besides the controls in grid table cells | Further components are not created and a diagnostic is recorded. |
| Single-line text input | 16,384 characters | The native control refuses further input. |

## Components

| Component | Limit |
| --- | --- |
| Pie, donut, radial and single stacked bar charts | 128 categories. The values grid lists categories that do not fit the legend. |
| Scatter charts | 12 datasets, 128 points per dataset, 1,024 points in total |
| Radar charts | At least 3 axes |
| `Table` with component cells | 1,024 rows, and 4,096 controls in grid cells per projection. The grid ends at the last whole row that fits and records `table-size-limit`. Controls are created for the first rows and then as more rows near the view. |
| `EntityList` and `ListBlock` | 128 entries |
| Card blocks | 32 items. Gaps are clamped to 0–32 DIP. |
| `ImageGallery` | 16 entries |
| `MarkDownRenderer` and `TextContent` | 32 KiB of UTF-8 and 512 source lines. Inline formatting is limited to 512 tokens and 1 KiB per matched span, a table to 64 columns and 1,024 cells, and quotes and lists to 32 levels. Truncation is shown in the control. |
| `Modal` | Width 400, 560 or 720 pixels by size, capped at 90% of the display. Height fits the content up to 85% of the display. |

## Images

| Resource | Limit |
| --- | --- |
| Registered images per panel | 64 |
| Image size | 2,048 pixels per side, 16 Mi pixels in total across registrations |
| Image identifier | 2 KiB, no NUL bytes, no duplicates |

## Host tools

| Resource | Limit |
| --- | --- |
| Pending tool requests per panel | 32 |
| Tool arguments and results | 1 MiB of JSON each |
| Request deadline | 30 seconds |
| Minimum query refresh interval | 250 ms |
| Concurrent mutations | 1 per panel |
| wxPython provider workers | 4 per panel |
| wxPython mutation review text | 4 KiB. Larger proposals are declined. |

## Custom components

| Resource | Limit |
| --- | --- |
| Registered components per panel | 32 |
| Properties per component | 16 |

## Inspection and profiling

| Resource | Limit |
| --- | --- |
| Widget changes per profiled update | 128. Further changes are counted in `StreamProfile::omitted_changes`. |

## Workbench

| Resource | Limit |
| --- | --- |
| Local stream chunk size | 1 to 65,536 bytes |
| Trace capture | 4,096 events and 1 MiB of source and edited text |
| Structural detail in a trace | 4 KiB per event, 1 MiB per trace |
| Widget observations in a trace | 4 KiB per event, 512 KiB per trace |
| Chunk preview in the Differences tab | 512 bytes per page |
| Live generation output | 8,192 tokens |
| Local provider request | 5 minutes |

# Testing

OpenUI WX is tested at four levels, from pure functions up to real keyboard input in installed applications. Every level runs offline, with bundled fixtures and no model credentials.

| Level | What it covers | Where |
| --- | --- | --- |
| Unit | UTF-8 streaming, chart layout and the Markdown parser, as pure functions | `tests/unit/` |
| Runtime | The Rust adapter against the pinned upstream conformance fixtures | `src/runtime/` (`cargo test`) |
| Native | Real wxWidgets windows driven with simulated keyboard and mouse input | `tests/smoke/`, `apps/workbench/tests/` |
| Installed SDK | Independent hosts built against the installed package, as a user would | `tests/installed_sdk/`, `examples/`, `bindings/python/` |

## Running the tests

```sh
cmake --preset dev
cmake --build --preset dev
GDK_BACKEND=x11 xvfb-run -a ctest --preset dev
```

Native tests open real windows and move keyboard focus, so CTest runs them one at a time. On a desktop session they work without Xvfb, but an isolated display is more reliable because nothing else can take focus. Use `GDK_BACKEND=x11` on Wayland desktops: the tests simulate input through X11.

Select a level with a label or name pattern:

```sh
ctest --preset dev -R '^core\.'       # unit tests only, no display needed
ctest --preset dev -R runtime         # the Rust conformance suite
ctest --preset dev -L native          # tests that need a display
```

## Test suites

### Source tree

| Test | Checks |
| --- | --- |
| `core.utf8_stream` | Incremental validation, split code points, limits and sticky terminal states |
| `core.bar_layout`, `core.polar_layout`, `core.point_layout` | Chart geometry: scales, stacking, signed values, polar angles, gaps and bounds |
| `core.axis_scale` | Axis ticks and niced domains against d3's own output, tick captions and caption fitting against upstream's, and domains too large to nice |
| `core.chart_hover` | Chart curves against d3's paths, the tooltip number format, hit testing and the text read for a focused part |
| `core.markdown` | Block and inline structure against micromark's, the parser upstream uses, with and without GitHub extensions, plus the parser's bounds and truncation rules |
| `core.markdown_layout` | Block spacing as upstream's stylesheet collapses it, list and quote indents, list markers, quote marks and the Pango markup for inline styles and links |
| `core.highlight` | Code colours against Prism's under vscDarkPlus and oneLight for every highlighted language, and a fuzzed tokenizer that always ends |
| `runtime.adapter` | `cargo test` for the runtime adapter, including the conformance fixtures |
| `native.wxwidgets_smoke` | A wxWidgets window can be created and shown |
| `native.workbench` | Offline replay with typing during the stream: focus, caret and form submission survive new chunks |
| `native.workbench_local` | Local batch and streamed drafts, stopping and error recovery |
| `native.workbench_trace` | Capture, replay, stepping, seeking, prefixes and first-difference reports |
| `native.workbench_trace_file` | `--check-trace` against committed trace files of every format version |
| `native.workbench_live_transport` | The live client against a loopback HTTP fixture; makes no external requests (live builds only) |

### Installed SDK

These build in their own CMake projects against `cmake --install` output, which proves the installed package is complete and usable:

| Project | Test | Checks |
| --- | --- | --- |
| `examples/minimal` | `installed_sdk.offline_stream` | Streamed and batch output match; all 98 two-chunk splits of a Unicode-heavy program; form state and actions; query results, stale replies, mutation confirmation and edit retention |
| `examples/data-inspector` | `installed_sdk.data_inspector` | Custom native components, query-driven identity and factory failure cleanup |
| `tests/installed_sdk` | `installed_sdk.native_catalog` | Every supported catalog component renders and responds to input |
| `bindings/python` | `installed_sdk.wxpython_*` | Embedding, queries, destroy-event handling, confirmed mutations, media and the ABI guard |

```sh
cmake --install build/dev
for project in examples/minimal examples/data-inspector tests/installed_sdk bindings/python; do
    cmake -S "$project" -B "build/consumers/$project" -DCMAKE_PREFIX_PATH="$PWD/build/dev-sdk"
    cmake --build "build/consumers/$project" --parallel
    GDK_BACKEND=x11 xvfb-run -a ctest --test-dir "build/consumers/$project" --output-on-failure
done
```

`build/consumers/tests/installed_sdk/openuiwx_catalog_test --preview` opens the catalog as an interactive window, which is a quick way to look at every component.

## Conformance

The runtime suite checks the adapter against the official OpenUI fixtures, and an optional differential test compares streaming behavior with the TypeScript reference implementation. See [Conformance](conformance.md) for results and reproduction steps.

## Accessibility

An AT-SPI probe checks that the renderer's controls are exposed correctly to assistive technology on Linux. See [Accessibility](accessibility.md#reproducing-the-checks).

## Writing tests

- Put pure logic (geometry, parsing, formatting) in functions that take plain data, and test it in `tests/unit/` without a display. Add it with `openuiwx_unit_test()` in `tests/CMakeLists.txt`.
- Test runtime behavior in Rust next to the code in `src/runtime/src/`.
- Test widget behavior through the installed SDK where possible, the way a host would see it.
- Native tests must not depend on window manager timing. Wait for conditions with a bounded event loop rather than fixed sleeps.
- Record a Workbench trace for streaming regressions and commit it under `apps/workbench/fixtures/` so `--check-trace` guards it.

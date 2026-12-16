# Build status

December 16, 2026. The baseline was an empty Git repository on `main`. This increment establishes the source and test baseline for the renderer.

## Implemented

- C++20 source stream with a configurable byte limit, incremental UTF-8 validation, cancellation and terminal error handling. The runtime can consume the validated prefix while a multibyte character is still arriving.
- A native wxWidgets display smoke test that shows a frame, verifies its text control and exits through the GUI event loop.
- Pinned language sources, standard schema export with 82 component signatures, and a reproducible development dependency lock.
- Public [eligibility research](NOVELTY.md) and an initial [runtime decision](adr/0001-runtime-candidate.md).

## Verification

| Check | Result |
| --- | --- |
| Linux x86-64 with Ubuntu 26.04.1, Clang 21.1.8 and CMake 4.2.3 | C++ build passed |
| `GDK_BACKEND=x11 xvfb-run -a ctest --test-dir build/dev-linux --output-on-failure` with wxGTK 3.2.9 | 2/2 passed, including the native smoke |
| `ctest --test-dir build/core-sanitized --output-on-failure` after building with `-fsanitize=address,undefined` and conversion warnings as errors | 1/1 passed with LeakSanitizer enabled outside the workspace sandbox |
| Pinned OpenUI reference suites `src/__tests__/conformance.test.ts` and `src/runtime/renderer/__tests__/conformance.interactions.test.ts` using Vitest 4.1.10 | 72/72 upstream tests passed across two suites |
| `cargo test --locked --all-targets --jobs 2` for published `openui-lang` 0.1.1 | 27/27 candidate tests passed. Its test fixtures matched the pinned upstream fixtures, excluding added license and provenance files |
| `node tools/reference/export-schema.mjs \| cmp - schemas/standard.json` | Byte-identical schema, and upstream system prompt generation passed |

wxWidgets and Xvfb were extracted from Ubuntu packages into a temporary prefix for the Linux checks. A virtual display test confirms toolkit initialization and widget creation. Keyboard, focus and assistive technology behavior still need their own tests. Upstream and Rust candidate totals are separate from OpenUI WX's tests.

## Open gates

The next vertical slice needs a tested native runtime adapter and a keyed panel that renders real OpenUI Lang as bytes arrive. The SDK install, component implementations, action wiring, Workbench, trace replay, Python integration, and Windows and macOS verification are open. Organizer eligibility confirmation is pending.

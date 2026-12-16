# Build status

December 16, 2026. The M0 baseline is `79679e5` and M1 is `df0ed3d`. M2 adds adapter conformance, completed edits, and the asynchronous tool request and confirmation boundary.

## Implemented

- C++20 source stream with a configurable byte limit, incremental UTF-8 validation, cancellation and terminal error handling. The runtime can consume the validated prefix while a multibyte character is still arriving.
- A native wxWidgets display smoke test that shows a frame, verifies its text control and exits through the GUI event loop.
- Pinned language sources, standard schema export with 82 component signatures, and a reproducible development dependency lock.
- Public [eligibility research](NOVELTY.md) and an initial [runtime decision](adr/0001-runtime-candidate.md).
- A private C ABI around the pinned Rust runtime and an installable C++ `OpenUIWX::Renderer` CMake target.
- A keyed wxWidgets panel for the initial component slice, including editable text, reactive state, and typed host actions. See [supported behavior and threading](STREAMING.md).

## Verification

| Check | Result |
| --- | --- |
| Linux x86-64 with Ubuntu 26.04.1, Clang 21.1.8 and CMake 4.2.3 | C++ build passed |
| `GDK_BACKEND=x11 xvfb-run -a ctest --test-dir build/dev-linux --output-on-failure` with wxGTK 3.2.9 | 2/2 passed, including the native smoke |
| `ctest --test-dir build/core-sanitized --output-on-failure` after building with `-fsanitize=address,undefined` and conversion warnings as errors | 1/1 passed with LeakSanitizer enabled outside the workspace sandbox |
| Pinned OpenUI reference suites `src/__tests__/conformance.test.ts` and `src/runtime/renderer/__tests__/conformance.interactions.test.ts` using Vitest 4.1.10 | 72/72 upstream tests passed across two suites |
| `cargo test --locked --all-targets --jobs 2` for published `openui-lang` 0.1.1 | 27/27 candidate tests passed. Its test fixtures matched the pinned upstream fixtures, excluding added license and provenance files |
| `node tools/reference/export-schema.mjs \| cmp - schemas/standard.json` | Byte-identical schema, and upstream system prompt generation passed |
| M1 SDK and independent consumer build with `-Wall -Wextra -Wpedantic -Werror` | Linux x86-64, Clang 21.1.8, Rust 1.98 and wxGTK 3.2.9 |
| M1 SDK `ctest` | 3/3 entries passed, including all four Rust adapter cases for key stability and blocked actions |
| Independent installed host `ctest --repeat until-fail:5` | 5/5 runs passed. Real keyboard input preserves the same control, focus and caret as the forward reference resolves. The mouse click delivers the edited value in the typed host action. Batch parity, worker-thread rejection, self-removing button dispatch, cancellation, stale chunks and recovery are asserted |
| Installed host traced with `strace -f -e trace=connect,sendto` under Xvfb | The verification completed without IPv4 or IPv6 `connect` or `sendto` calls |

wxWidgets and Xvfb were extracted from Ubuntu packages into a temporary prefix for the Linux checks. A virtual display test confirms toolkit initialization and widget creation. Keyboard, focus and assistive technology behavior still need their own tests. Upstream and Rust candidate totals are separate from OpenUI WX's tests.

## M2 verification

M2 passed 59 pinned program and validation cases, 12 pinned headless interactions, and 422 streamed-root comparisons against TypeScript. The independent Linux wxWidgets host exercised allowlisted query delivery, stale reply rejection, mutation confirmation and action resumption, and edit retention. The socket trace recorded no IPv4 or IPv6 connection or `sendto` attempt during the offline host verification. [Conformance methods and commands](CONFORMANCE.md)

## Open gates

The complete component catalog, Workbench, trace replay, Python integration, Windows and macOS verification, and distribution qualification are open. Organizer eligibility confirmation is pending. [Spec coverage by area](SPEC_COVERAGE.md)

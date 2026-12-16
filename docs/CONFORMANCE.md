# OpenUI Lang conformance

M2 verifies the OpenUI 1.0 fixtures pinned in [UPSTREAM.lock.json](../UPSTREAM.lock.json). The reviewed language document is 1.1. The fixture results cover the pinned corpus, with broader 1.1 feature coverage still to be demonstrated.

| Suite | Result | Verification boundary |
| --- | --- | --- |
| Pinned program and validation cases | 59/59 | Rust adapter session using the official fixture library. Checks final semantics, diagnostics, edits, validation and applicable stream/batch and serialization round trips. |
| Pinned headless interactions | 12/12 | Adapter widget projection, state updates, action plans, scoped form state and deterministic tool replies. The host confirms synthetic mutation requests in these fixtures. |
| TypeScript streaming differential | 422/422 | Resolved roots across four streaming fixtures, using the original chunk schedule and single-Unicode-scalar chunks. Counts 414 open-stream prefixes and 8 final states across these schedules. |
| Installed wxWidgets host | Linux x86-64, wxGTK 3.2.9 under Xvfb | Native keyboard and click checks from M1, plus C++ API checks for query results, stale replies, mutation confirmation and edit retention using a deterministic local host. |

The headless interactions exercise the same adapter that ships in the SDK. Native widgets for the full catalog still require separate verification. The differential suite compares the projected semantic root before any tool result arrives. It exercises fixture query defaults and lossless value structure. Broader differential testing across input, diagnostics, permissions, result delivery and native interactions remains open.

## Reproduce

The fixture corpus is committed byte-for-byte, including expected outputs. Run the native adapter tests and optionally write their case reports:

```sh
mkdir -p build
OPENUIWX_CONFORMANCE_REPORT="$PWD/build/conformance.json" \
OPENUIWX_INTERACTION_REPORT="$PWD/build/interactions.json" \
cargo test --locked --manifest-path src/runtime/Cargo.toml -- --nocapture
```

Generate the independent TypeScript oracle and run the differential check:

```sh
npm ci --prefix tools/reference --ignore-scripts
node tools/reference/stream-oracle.mjs fixtures/upstream/1.0 > build/stream-oracle.json
OPENUIWX_DIFFERENTIAL_ORACLE="$PWD/build/stream-oracle.json" \
OPENUIWX_DIFFERENTIAL_REPORT="$PWD/build/differential.json" \
cargo test --locked --manifest-path src/runtime/Cargo.toml \
  conformance::compare_stream_prefixes_to_typescript -- --ignored --nocapture
```

Both npm and Cargo are development requirements for this comparison. The SDK and standalone host require neither at run time. See the [build and native test commands](../README.md).

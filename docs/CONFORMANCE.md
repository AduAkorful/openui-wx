# OpenUI Lang conformance

The conformance suite verifies the OpenUI 1.0 fixtures pinned in [UPSTREAM.lock.json](../UPSTREAM.lock.json). The reviewed language document is 1.1. The fixture results cover the pinned corpus, with broader 1.1 feature coverage still to be demonstrated.

| Suite | Result | Verification boundary |
| --- | --- | --- |
| Pinned program and validation cases | 59/59 | Rust adapter session using the official fixture library. Checks final semantics, diagnostics, edits, validation and applicable stream/batch and serialization round trips. |
| Pinned headless interactions | 12/12 | Adapter widget projection, state updates, action plans, scoped form state and deterministic tool replies. The host confirms synthetic mutation requests in these fixtures. |
| TypeScript streaming differential | 704/704 | 625 open-stream prefixes and 79 final states. Four pinned fixtures use their original schedules and one scalar per chunk. A local Unicode case adds every two-chunk scalar split and one scalar per chunk. |
| Installed wxWidgets host | Linux x86-64, wxGTK 3.2.9 under Xvfb | Native keyboard and click checks from M1, plus C++ API checks for query results, stale replies, mutation confirmation and edit retention using a deterministic local host. |

The headless interactions exercise the same adapter that ships in the SDK. Native widgets for the full catalog still require separate verification. The differential suite compares the projected semantic root before any tool result arrives. It exercises fixture query defaults and lossless value structure. Broader differential testing across input, diagnostics, permissions, result delivery and native interactions remains open.

The installed C++ host compares the exact native label and widget tree with a batch render. It checks all 98 two-chunk byte splits and a one-byte-at-a-time stream. The text includes composed and decomposed accents, CJK, Hebrew, and a joined emoji with a skin-tone modifier.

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

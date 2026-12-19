# Conformance

OpenUI WX is tested against the official OpenUI conformance fixtures and against the TypeScript reference implementation's streaming behavior. This page reports the results and explains how to reproduce them.

## Results

| Suite | Result | What is checked |
| --- | --- | --- |
| Program and validation cases | **59/59** | Final semantics, diagnostics, edits, validation, stream and batch parity, and serialization round trips, through the same adapter session the SDK ships |
| Headless interactions | **12/12** | Widget projection, state updates, action plans, scoped form state and deterministic tool replies. The test host confirms synthetic mutations. |
| TypeScript streaming differential | **704/704** | 625 open-stream prefixes and 79 final states compared with `@openuidev/lang-core` 1.3.0 |
| Installed native host | Linux x86-64, wxGTK | Keyboard and mouse input, query results, stale replies, mutation confirmation and edit retention, using the installed SDK |

The fixtures are the OpenUI 1.0 corpus pinned in [`UPSTREAM.lock.json`](../UPSTREAM.lock.json). The language document at that revision is version 1.1; broader 1.1 coverage beyond the fixture corpus is tracked in the language coverage table below.

### Streaming differential

The differential suite feeds the same fixtures through OpenUI WX and through the TypeScript reference, chunk by chunk, and compares the projected semantic tree after every chunk. Four fixtures use their original upstream chunk schedules and a one-character-per-chunk schedule. A local Unicode case adds every possible two-chunk split and one character per chunk. The comparison covers the state before any tool result arrives, including query defaults and value structure.

### Native host

The installed C++ host compares the exact native label and widget tree of a streamed render with a batch render. It checks all 98 two-chunk byte splits and a one-byte-at-a-time stream of a program that contains composed and decomposed accents, CJK, Hebrew, and a joined emoji with a skin-tone modifier.

## Language coverage

| Language area | Status |
| --- | --- |
| §1 Source, grammar and literals | Pinned fixtures pass. UTF-8 is validated by the C++ stream independently of the parser. |
| §2 Entry, references and orphans | Pinned fixtures pass. |
| §3 Expressions, components and custom calls | Pinned fixtures pass. Hosts can register native components; a public registry for custom functions is not yet exposed. |
| §4 Incremental input | Pinned fixtures and the streaming differential pass. |
| §5 Defaults, bindings and forms | Pinned fixtures pass. State survives compatible edits. |
| §6.1 Queries | Pinned headless cases pass. The host supplies domain schemas and resource rules. |
| §6.2 Mutations | Pinned headless cases pass. The host confirms each mutation before it runs. |
| §6.3 Actions | Pinned headless cases pass. A named form sends only its own fields, including an empty object for an untouched form; this intentionally differs from the reference's whole-page fallback. |
| §6.4 Tool resolution | Pinned missing-tool cases pass. Names match case-sensitively by kind. |
| §7 Edits | Pinned cases pass. |
| §8 Diagnostics | Pinned parser and evaluator cases pass. The C++ API exposes diagnostic codes and statements; rich messages and source spans are not exposed. |
| LibrarySpec, message markers and serialization | Schema export is pinned and fixture round trips pass. No public API for stored message context. |

## Reproducing

The fixture corpus is committed byte for byte under `tests/conformance/upstream/1.0`, including expected outputs. Run the adapter suite, optionally writing per-case reports:

```sh
mkdir -p build
OPENUIWX_CONFORMANCE_REPORT="$PWD/build/conformance.json" \
OPENUIWX_INTERACTION_REPORT="$PWD/build/interactions.json" \
cargo test --locked --manifest-path src/runtime/Cargo.toml -- --nocapture
```

The differential test needs Node.js 22 to generate the reference oracle:

```sh
npm ci --prefix tools/reference --ignore-scripts
node tools/reference/stream-oracle.mjs tests/conformance/upstream/1.0 > build/stream-oracle.json
OPENUIWX_DIFFERENTIAL_ORACLE="$PWD/build/stream-oracle.json" \
OPENUIWX_DIFFERENTIAL_REPORT="$PWD/build/differential.json" \
cargo test --locked --manifest-path src/runtime/Cargo.toml \
  conformance::compare_stream_prefixes_to_typescript -- --ignored --nocapture
```

Node.js and npm are development tools only. The SDK and its applications never need them.

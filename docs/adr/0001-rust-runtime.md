# ADR 0001: Use the Rust openui-lang runtime behind a C ABI

**Status:** Accepted

## Context

OpenUI WX needs an OpenUI Lang parser and evaluator that handles incremental input, reactive state, edits and tool effects with the same semantics as the reference implementation. The application, renderer and public SDK are C++20 and wxWidgets. Options were:

1. Write a new parser and evaluator in C++.
2. Embed the TypeScript reference implementation through a JavaScript engine.
3. Use an existing native implementation.

The published `openui-lang` 0.1.1 crate implements streaming, parsing, evaluation, edit merging, messages, host effects and runtime state. Its parser and materializer bound recursion and its evaluator has a step budget. Its published suite of 27 tests includes hostile inputs, state and tool ordering, and seven 1.1 feature tests. The crate records upstream revision `ae21983c2754a44d7ef02f576227cadeedf58559`, its archive SHA-256 is `bdf4333edbfe5bb87ae37a5ee8bbdb9a53ed3c3b6e239be9ffb9c2fc6c33b762`, and it carries MIT notices for the crate and the Thesys port.

`genui-lang` 0.2.0 was also considered. It documents conformance to a narrower language and fixture baseline.

## Decision

Keep the application, renderer and public SDK in C++20, and use `openui-lang` 0.1.1 for parsing and evaluation, behind a narrow private C ABI:

- Each renderer session owns one runtime instance.
- The adapter returns typed, flat projections and effects that the C++ side copies or reads as borrowed views until the next call.
- Every exported function catches panics, so Rust unwinding never crosses into C++.
- The runtime is linked statically into the shared renderer library and its symbols are hidden. Hosts never see Rust types and never need Cargo.
- The crate source is vendored at its registry checksum, with a small recorded patch for host functions, pending-effect reporting, form scoping and edit preparation.

## Consequences

- Semantics come from a maintained implementation and are verified against the official fixtures (59/59 and 12/12) and a streaming differential against the TypeScript reference (704/704).
- Building from source requires a Rust toolchain. Binary SDK users are unaffected.
- The C ABI must be kept in step between `src/renderer/runtime_ffi.hpp` and `src/runtime/src/lib.rs`.
- Platform support depends on Rust targets as well as wxWidgets. The adapter cross-compiles for Windows x64 and macOS arm64; the full C++ build is verified on Linux x86-64.

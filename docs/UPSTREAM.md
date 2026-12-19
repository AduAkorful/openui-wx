# Upstream provenance

The source pin is OpenUI commit `760f25fabadb57c8467f754ab72f43277840d95c`, retrieved December 16, 2026. The language document identifies itself as 1.1. The overview, LibrarySpec/message document and sole fixture directory identify themselves as 1.0. Package versions at this revision are `@openuidev/lang-core` 1.3.0 and `@openuidev/react-ui` 0.20.6. [Pinned OpenUI source](https://github.com/thesysdev/openui/tree/760f25fabadb57c8467f754ab72f43277840d95c)

The downloaded fixture and lang-core source files were checked against the pinned Git tree. The fixture directory contains 58 `expected.json` files, 54 `input.oui` files and 12 `interactions.json` files. These are inventory counts. The upstream test runner determines the applicable case and assertion totals. The fixture library is a purpose-built testing library. [Pinned fixture instructions](https://github.com/thesysdev/openui/tree/760f25fabadb57c8467f754ab72f43277840d95c/spec/fixtures/1.0)

[UPSTREAM.lock.json](../UPSTREAM.lock.json) records the source pin, fixture tree object, lockfile and selected source digests. No patches were applied to the downloaded OpenUI sources. The repository carries an MIT license. [Pinned OpenUI license](https://github.com/thesysdev/openui/blob/760f25fabadb57c8467f754ab72f43277840d95c/LICENSE)

The canonical `openuiLibrary.toSpec()` export has root `Stack` and 82 component signatures. The exporter also checks that the schema can generate a system prompt through the public API. The generated file retains the upstream order because it represents positional props. [Published component package](https://www.npmjs.com/package/@openuidev/react-ui/v/0.20.6)

To reproduce the schema with Node 22:

```sh
npm ci --prefix tools/reference --ignore-scripts
node tools/reference/export-schema.mjs | cmp - schemas/standard.json
```

The Workbench's live client sends the system prompt that the same pinned library generates through `generateSystemPrompt` with `openuiPromptOptions`. It covers all 82 components and includes six upstream examples. The generated text is stored unchanged in [upstream-system-prompt.txt](../apps/workbench/fixtures/upstream-system-prompt.txt), with its digest in the lock file. To reproduce it:

```sh
node tools/reference/export-prompt.mjs | cmp - apps/workbench/fixtures/upstream-system-prompt.txt
```

The npm dependencies are development tools. The C++ stream and wxWidgets tests require no Node runtime.

The M1 renderer uses the pinned Rust adapter dependency in [Cargo.lock](../src/runtime/Cargo.lock). Its crate checksum and upstream revision appear in the project lock. TypeScript remains a reference and schema tool. [Runtime decision](adr/0001-runtime-candidate.md)

## M2 vendored runtime and fixtures

The M2 SDK builds from the published `openui-lang` 0.1.1 source at its pinned registry checksum. The vendored source is under `src/runtime/vendor/openui-lang`. The original source, manifest and notices are retained, with changes to `src/runtime.rs` and `src/merge.rs` recorded as [OPENUIWX.patch](../src/runtime/vendor/openui-lang/OPENUIWX.patch). This patch registers declared host functions on a Runtime, exposes whether a tool effect is still pending, invalidates outstanding reads when a dynamic query name disappears, waits for failed dependencies to recover, scopes form payloads, saturates refresh deadline arithmetic, and prepares both edit inputs before merging.

The OpenUI 1.0 fixture files in `fixtures/upstream/1.0` are unchanged from the pinned Git tree. [Conformance results and reproduction](CONFORMANCE.md)

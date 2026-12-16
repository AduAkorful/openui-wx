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

The npm dependencies are development tools. The C++ stream and wxWidgets tests require no Node runtime.

The M1 renderer uses the pinned Rust adapter dependency in [Cargo.lock](../src/runtime/Cargo.lock). Its crate checksum and upstream revision appear in the project lock. TypeScript remains a reference and schema tool. [Runtime decision](adr/0001-runtime-candidate.md)

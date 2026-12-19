# Upstream provenance

OpenUI WX implements the OpenUI Lang specification from [thesysdev/openui](https://github.com/thesysdev/openui). Everything taken from upstream is pinned to one commit and checked by digest, so builds are reproducible and changes upstream never reach the SDK silently.

## The pin

| Item | Value |
| --- | --- |
| Commit | `760f25fabadb57c8467f754ab72f43277840d95c`, retrieved 2026-12-16 |
| Language document | version 1.1 |
| Overview, LibrarySpec and message document, fixtures | version 1.0 |
| Reference implementation | `@openuidev/lang-core` 1.3.0 |
| Standard component library | `@openuidev/react-ui` 0.20.6, 82 component signatures |
| Runtime crate | `openui-lang` 0.1.1 |

[`UPSTREAM.lock.json`](../UPSTREAM.lock.json) records the commit, the fixture tree object, the package integrity hashes and SHA-256 digests of every file taken from upstream. No patches are applied to the upstream fixtures or documents.

## What is used, and how

### Conformance fixtures

`tests/conformance/upstream/1.0` holds the upstream fixture directory unchanged: 58 `expected.json` files, 54 `input.oui` files and 12 `interactions.json` files. The upstream test runner defines which cases and assertions apply; see [Conformance](conformance.md).

### Component schema

`schemas/standard.json` is the output of the standard library's `openuiLibrary.toSpec()`: root `Stack` and 82 component signatures in upstream order, because properties are positional. The runtime validates every generated component against it. To regenerate and compare, with Node.js 22:

```sh
npm ci --prefix tools/reference --ignore-scripts
node tools/reference/export-schema.mjs | cmp - schemas/standard.json
```

### System prompt

The Workbench's live client sends the system prompt that the pinned library produces with `generateSystemPrompt` and `openuiPromptOptions`. It covers all 82 components and includes six upstream examples. It is stored unchanged in `apps/workbench/fixtures/upstream-system-prompt.txt`, with its digest in the lock file:

```sh
node tools/reference/export-prompt.mjs | cmp - apps/workbench/fixtures/upstream-system-prompt.txt
```

### Runtime

The SDK builds the published `openui-lang` 0.1.1 crate from source, vendored under `src/runtime/vendor/openui-lang` at its registry checksum. The crate's manifest and notices are kept. A small patch, recorded in [`OPENUIWX.patch`](../src/runtime/vendor/openui-lang/OPENUIWX.patch), changes `src/runtime.rs` and `src/merge.rs` to:

- register declared host functions on a runtime;
- report whether a tool effect is still pending;
- invalidate outstanding reads when a dynamic query name disappears;
- wait for failed dependencies to recover;
- scope form payloads to their form;
- saturate refresh deadline arithmetic;
- prepare both inputs the same way before merging an edit.

See [ADR 0001](adr/0001-rust-runtime.md) for why this runtime was chosen.

## Licenses

OpenUI and the `openui-lang` crate are MIT licensed. Their notices are installed with the SDK under `share/OpenUIWX/licenses`, together with notices for every Rust dependency. See [`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md).

The npm packages in `tools/reference` are development tools for regenerating and checking these files. The SDK never needs Node.js.

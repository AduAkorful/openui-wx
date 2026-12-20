# Contributing to OpenUI WX

Thank you for helping improve OpenUI WX. This guide covers how to set up a development build, the checks every change must pass, and the conventions the codebase follows.

## Before you start

- For a bug, open an issue with the OpenUI Lang source that reproduces it, the wxWidgets port and version, and what you expected to see. A saved Workbench trace (`.ouwxtrace`) is the most useful reproduction for streaming bugs.
- For a new feature or a change to the public API, open an issue to discuss the design before writing code. The public headers in `include/openui/wx/` and the Python module in `bindings/python/openui_wx.py` are the stable surface.
- Report security problems privately as described in [SECURITY.md](SECURITY.md), not in a public issue.

## Development setup

You need CMake 3.27 or newer, a C++20 compiler, a Rust toolchain with Cargo (edition 2024), and wxWidgets 3.2 with the core, base and adv libraries. [Building from source](docs/building.md) lists the packages for each platform.

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

The `dev` preset builds the SDK, the Workbench and all tests in `build/dev` with warnings treated as errors. On a Linux machine without a desktop session, run the tests under Xvfb: `GDK_BACKEND=x11 xvfb-run -a ctest --preset dev`. Run `cmake --list-presets` to see the other presets.

## Repository layout

| Path | Contents |
| --- | --- |
| `include/openui/wx/` | Public C++ headers installed with the SDK |
| `src/core/` | `OpenUIWX::Core`, the dependency-free UTF-8 stream boundary |
| `src/renderer/` | `OpenUIWX::Renderer`, the native wxWidgets renderer, split into `charts/`, `controls/`, `layout/`, `markdown/` and `platform/` |
| `src/runtime/` | Rust adapter around the pinned OpenUI Lang runtime, linked privately into the renderer |
| `bindings/python/` | wxPython bridge and the `openui_wx` Python module |
| `apps/workbench/` | The Workbench developer application (`src/`, `tests/`, `fixtures/`) |
| `examples/` | Independent hosts that build against the installed SDK |
| `tests/` | Unit and smoke tests, upstream conformance fixtures in `conformance/`, and `installed_sdk/` tests that consume the installed package |
| `schemas/` | The pinned OpenUI component schema |
| `tools/` | Catalog coverage, upstream reference exports, packaging and wheel scripts, and README screenshots |
| `cmake/` | CMake modules and package configuration templates |
| `docs/` | User and contributor documentation |

[Architecture](docs/architecture.md) explains how these parts fit together.

## Making a change

1. Create a branch from `main`.
2. Add or update tests with the change. Renderer behavior is tested through native controls, so most component work needs a case in `tests/installed_sdk/catalog_test.cpp` or the Workbench verification in `apps/workbench/tests/`. Runtime behavior is tested in Rust with `cargo test` inside `src/runtime`.
3. Run the full test suite, as described in [Testing](docs/testing.md). Changes to the Python bridge also need the Python binding tests.
4. Update the documentation in `docs/` when behavior, options or limits change. If you change component support, regenerate the coverage report with `python3 tools/catalog/generate.py > docs/components.md`. If you change how components look, regenerate the README images in `docs/images/` with `tools/screenshots/capture.sh`, as its header describes.
5. Add an entry under **Unreleased** in [CHANGELOG.md](CHANGELOG.md) for any user-visible change.

## Coding conventions

### C++

- C++20, formatted with the repository's `.clang-format` by clang-format 21.1. Run `python3 tools/format.py` before committing; `python3 tools/format.py --check` lists any source it would change. `pip install clang-format==21.1.8` provides the release. The commit that first formatted the tree is listed in `.git-blame-ignore-revs`; `git config blame.ignoreRevsFile .git-blame-ignore-revs` makes `git blame` look past it.
- The renderer is single-threaded: every `RendererPanel` call runs on the wxWidgets GUI thread. Keep that contract in new APIs and document any borrowed references and their lifetimes in the header.
- Public headers export only what hosts need. Implementation types belong in `src/renderer/` and must not appear in `include/`.
- Treat OpenUI Lang source as untrusted input. Bound sizes, reject what cannot be validated, and report the problem as a diagnostic rather than failing silently.
- Comments explain why, not what.

### Rust

- Format with `cargo fmt` and keep `cargo clippy --all-targets -- -D warnings` clean.
- Give each exported `unsafe` function a `# Safety` section that states what it requires of its pointers.
- The FFI surface in `src/runtime/src/lib.rs` must not unwind across the boundary. Route new exported functions through the existing `guarded` helper, which turns a panic into a failure result.

### Python

- Follow PEP 8. The bridge targets the CPython versions that the supported Linux distributions ship.

### CMake

- Use target-based commands (`target_include_directories`, `target_link_libraries`). Do not change global flags.
- New targets owned by this project call `openuiwx_enable_warnings()`.

## Commit messages

Write a short imperative summary line (for example, "Add native radar charts"), followed by a blank line and a body that explains the motivation when it is not obvious. Keep unrelated changes in separate commits.

## Releases

Set the version in the top-level `CMakeLists.txt`, move the **Unreleased** entries in [CHANGELOG.md](CHANGELOG.md) under that version, and push a matching tag, for example `v0.1.0`. The Release workflow builds the Linux SDK archive and the Ubuntu 26.04, Debian 13 and Ubuntu 24.04 wheels in each distribution's own container, verifies every wheel installed in a clean environment, and attaches them with their checksums to a draft GitHub release, whose notes are that version's section of the changelog. Review the draft, then publish it.

## Licensing

Third-party components and their licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). By contributing, you agree that your contributions are licensed under the same terms as the rest of the project.

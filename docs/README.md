# OpenUI WX documentation

OpenUI WX renders streamed [OpenUI Lang](https://github.com/thesysdev/openui) as native wxWidgets controls. These pages cover using it, how it works, and how to build and test it.

## Start here

- [Getting started](getting-started.md): run the Workbench and build your first host in a few minutes.
- [Architecture](architecture.md): how source becomes native widgets, and the rules that keep it safe.

## Guides

- [Embedding in C++](guides/embedding-cpp.md): sessions, streaming, actions, edits, images, inspection.
- [Host tools](guides/host-tools.md): queries and confirmed mutations.
- [Custom components](guides/custom-components.md): render your own wxWidgets controls from generated source.
- [Using wxPython](guides/python.md): the Python binding, providers and custom components.
- [Workbench](workbench.md): the developer application for drafting, live generation, recording and replay.

## Reference

- [C++ API](reference/cpp-api.md)
- [Component coverage](components.md): all 82 standard components, their native behavior and known gaps.
- [Limits](reference/limits.md): every resource bound the renderer enforces.
- [Trace file format](reference/trace-format.md)

## Quality

- [Conformance](conformance.md): results against the official fixtures and the TypeScript reference.
- [Accessibility](accessibility.md)
- [Testing](testing.md)

## Building and distribution

- [Building from source](building.md)
- [Linux SDK archive](packaging/linux-sdk.md)
- [Python wheel](packaging/python-wheel.md)

## Background

- [Upstream provenance](upstream.md): what is pinned from OpenUI and how it is verified.
- Architecture decisions: [0001 Rust runtime](adr/0001-rust-runtime.md), [0002 wxPython embedding](adr/0002-wxpython-embedding.md)

For contributing, security reports and release history, see [CONTRIBUTING.md](../CONTRIBUTING.md), [SECURITY.md](../SECURITY.md) and [CHANGELOG.md](../CHANGELOG.md) in the repository root.

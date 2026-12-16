# 0001 Evaluate a native OpenUI Lang core

**Status:** Candidate accepted for the adapter prototype on December 16, 2026.

Keep the application, renderer and public SDK in C++20. Prototype a narrow C ABI around the Rust `openui-lang` 0.1.1 crate. Each renderer session will own its runtime, and the adapter will return typed snapshots or effects to the host. The wxWidgets layer will keep GUI operations on its event thread. This decision is limited to the prototype until the bridge, schema compatibility and behavior under simultaneous sessions have been tested.

The published crate identifies repository revision `ae21983c2754a44d7ef02f576227cadeedf58559` in its Cargo provenance. The archive SHA-256 is `bdf4333edbfe5bb87ae37a5ee8bbdb9a53ed3c3b6e239be9ffb9c2fc6c33b762`. The archive contains separate MIT notices for the crate and the Thesys port. Its source exposes streaming, parsing, evaluation, edit merge, messages, host effects and runtime state. The parser and materializer bound recursion, and the evaluator has a step budget. The published suite passed 27 tests, including documented hostile inputs, state and tool ordering, and seven 1.1 feature tests. [Published runtime source and license](https://docs.rs/crate/openui-lang/0.1.1/source/)

`genui-lang` 0.2.0 exposes a bounded parser and host-dispatched actions, and documents 1.0 level-one conformance. Its published claim covers a narrower language and fixture baseline, so it is a secondary candidate for this audit. [Published genui-lang API](https://docs.rs/genui-lang/0.2.0/genui_lang/)

Before selecting a shipped engine, verify the canonical schema through the bridge and compare emitted trees, effects and error paths against the pinned TypeScript oracle. Demonstrate bounds and exception containment at the ABI, verify tool-effect ownership and cancellation, and audit the Rust dependency licenses and lock on target platforms. A C++ runtime port remains an option if these checks expose a release blocker.

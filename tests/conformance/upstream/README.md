# Upstream conformance fixtures

`1.0/` is the official OpenUI 1.0 conformance corpus, copied byte for byte from `spec/fixtures/1.0` of [thesysdev/openui](https://github.com/thesysdev/openui) at the commit pinned in [UPSTREAM.lock.json](../../../UPSTREAM.lock.json). Its git tree hash is the lock's `fixtureTreeGitSha`, so it is not edited here; changes arrive by updating the pin.

The fixtures' own READMEs link to `language.md` and `prompt.md`, which sit beside the corpus in upstream's `spec/` folder and are not copied into this repository. Read them in [upstream's spec at the pinned commit](https://github.com/thesysdev/openui/tree/760f25fabadb57c8467f754ab72f43277840d95c/spec).

The Rust adapter's conformance suite runs every case; [Conformance](../../../docs/conformance.md) reports the results and how to reproduce them. The corpus is MIT licensed: see [LICENSE-openui](LICENSE-openui).

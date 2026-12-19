# OpenUI WX

OpenUI WX is a C++20 SDK for rendering streamed OpenUI Lang in native wxWidgets applications. The renderer updates native forms, tabs, tables, and basic charts as source arrives. It evaluates reactive state and sends typed actions to the host. Completed edits preserve compatible widgets and dirty state. Allowlisted queries and confirmed mutations run through a host-owned provider.

## Linux binary archive

The Linux x86-64 archive includes the SDK, the offline Workbench, and two independent C++ examples. The package guide covers checksum verification, runtime dependencies, and building an example against the unpacked SDK. [Linux archive guide](docs/LINUX_PACKAGE.md)

## Run the Workbench

Build the Workbench with the SDK and launch the bundled offline replay.

```sh
cmake -S . -B build/dev-linux -DCMAKE_BUILD_TYPE=Debug
cmake --build build/dev-linux --target openuiwx_workbench --parallel
build/dev-linux/apps/workbench/openuiwx_workbench
```

Start typing in **Name** while the sample is playing. **Pause** and **Step** let you control when each chunk arrives. Press **F6** to step while the preview keeps keyboard focus. **Restart replay** starts a fresh session and clears the current form edits. The **Source** tab shows received lines and diagnostics, **Components** shows the projected tree and stable instance IDs, and **State** shows the runtime store as you edit the form.

Open **Local Source** to edit or paste OpenUI Lang. **Run** renders the draft in one pass. **Stream** sends a snapshot of the draft in chunks of 1 to 65,536 UTF-8 bytes, according to **Bytes per chunk**. Use **Pause** and **Step** to inspect an intermediate preview, or **Stop local stream** to retain it with disabled controls. The editor keeps the draft when a run fails or when you switch to offline replay. Use **Source** to inspect the received text and diagnostics.

The Workbench can also build on its own against the installed renderer.

```sh
cmake -S apps/workbench -B build/workbench -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/workbench --parallel
build/workbench/openuiwx_workbench
GDK_BACKEND=x11 xvfb-run -a ctest --test-dir build/workbench --output-on-failure
```

Use `-DOPENUIWX_BUILD_WORKBENCH=OFF` to omit the application from the SDK build. The desktop verification command builds and tests the installed SDK with independent applications. [Windows, macOS, and Linux verification](docs/DESKTOP_VERIFICATION.md)

### Capture and replay a source stream

On the **Trace** tab, enable **Capture the next session**, then start the bundled replay, run or stream a local draft, or generate live. Use a session with non-sensitive source. The Workbench holds one capture in memory, up to 1 MiB and 4,096 events, and reports how many events it omitted if it reaches a limit.

After the session ends, choose **Replay**. **Play events** follows the recorded intervals at speeds from 0.25× to 4×. **Pause events** holds your place, including any remaining wait before the next event. Use **Next event**, **Previous event**, or select a timeline row to inspect the preview after that event. The Workbench compares component structure and diagnostic codes at each boundary. Stepping or seeking backward rebuilds the recorded prefix in a fresh offline renderer. By default the capture tracks source delivery and termination. Before starting the session, also enable **Include text edits, focus, and caret** to record native text-field edits and positions during streaming. Playback restores the recorded field and caret in the native preview.

Select a **Trace** row and open the **Renderer** tab to see the runtime and native reconciliation time for that update. The widget list shows controls created, updated, moved, or removed from the preview, with session-local IDs and source identifiers. A replacement appears as a removal and a creation. **Captured** shows the original measurement and **Replayed** shows the result of running the event again. Replay files retain captured measurements when available. Timing and widget operations do not affect the replay comparison.

When replay diverges, choose **First difference** to seek to the first failing event and open the **Differences** tab. It shows the affected source byte range and a bounded chunk preview, plus the expected and replayed results, component types and parent indexes, and diagnostic codes. An asterisk marks a differing row. Older replay files provide expected counts and fingerprints.

Choose **Export failing prefix** on the Differences tab to save events 1 through the first observed mismatch. Review the included source chunks and typed values page by page before exporting a non-sensitive prefix. After saving, the Differences tab displays a copyable `--check-trace` command for that file.

**Export summary** saves a local JSON Lines file with timestamps relative to session start, revisions, event results, and counts. The summary excludes source, entered text, control IDs, caret positions, and runtime state.

For a non-sensitive capture, **Export replay file** saves the original source bytes and any opted-in text-field values after you review what the file contains. Password controls are excluded from text capture. **Open replay file** validates the file and starts an offline replay in a fresh native renderer. A complete capture can include a cancellation or renderer failure. Full replay export requires a capture without dropped events. An intact earlier prefix can still be exported through its first mismatch.

Run `openuiwx_workbench --check-trace PATH` to replay a file in a fresh process and check every event. It exits with `0` for a match, `1` for a divergence, and `2` when the file cannot be read or replayed. On divergence it writes a JSON object to stderr with the first failing event and its expected and replayed results, counts, and fingerprints. The command uses the native renderer, so it needs a graphical session or Xvfb on Linux.

### Generate live with OpenAI, OpenRouter or a local model

The Workbench includes its live client whenever libcurl 7.85 or newer (with asynchronous DNS) and json-c with UTF-8 validation are installed. CMake reports `Workbench live generation enabled` or names the missing packages. On Debian and Ubuntu, install `libcurl4-openssl-dev` and `libjson-c-dev`. Pass `-DOPENUIWX_WORKBENCH_OPENAI=ON` to require the client, or `OFF` to leave it out. The Linux archive always ships the offline Workbench. The Linux build was verified with libcurl 8.18 and json-c 0.18.

```sh
cmake -S . -B build/live
cmake --build build/live --target openuiwx_workbench --parallel
```

Set a provider in the Workbench process environment before launching. The provider picker opens on the first one that is configured, and **Generate live** stays disabled until one is.

| Provider | Required | Optional | Default model |
| --- | --- | --- | --- |
| OpenAI | `OPENAI_API_KEY` | `OPENAI_MODEL` | `gpt-5.4-mini` |
| OpenRouter | `OPENROUTER_API_KEY` | `OPENROUTER_MODEL` | `openai/gpt-5.4-mini` |
| Local | `OPENUIWX_LOCAL_MODEL` | `OPENUIWX_LOCAL_BASE_URL` (default `http://localhost:11434/v1`), `OPENUIWX_LOCAL_API_KEY` | None |

All three stream text through the Responses API. **Local** works with any OpenAI-compatible server that implements `/v1/responses` with streaming, such as Ollama 0.13.3 or newer. It sends no Authorization header unless `OPENUIWX_LOCAL_API_KEY` is set. Plain `http` is accepted only for `localhost`, `127.0.0.0/8` and `[::1]`; any other host must use `https`. Local requests may run for up to five minutes. The instructions are about 9,000 tokens, so give the local model a context window of at least 16,384 tokens, for example with `OLLAMA_CONTEXT_LENGTH=16384 ollama serve`. [OpenAI model documentation](https://developers.openai.com/api/docs/models/gpt-5.4-mini) · [OpenRouter Responses API](https://openrouter.ai/docs/api/api-reference/responses/create-a-response) · [Ollama OpenAI compatibility](https://docs.ollama.com/api/openai-compatibility)

```sh
OPENAI_API_KEY=... build/live/apps/workbench/openuiwx_workbench
```

```sh
ollama pull qwen3
OPENUIWX_LOCAL_MODEL=qwen3 build/live/apps/workbench/openuiwx_workbench
```

Enter a prompt such as “Create a report form with a required name field and a quarterly bar chart,” then click **Generate live**. Text from the Responses API appears in the source inspector and feeds the native preview as it arrives. The instructions are the system prompt generated by the pinned upstream component library, covering all 82 components, followed by a short note on what the native preview serves: no data tools and no approved image sources. The request allows up to 8,192 output tokens, sets `store: false`, and enables no tools. [Upstream system prompt](docs/UPSTREAM.md) Preview actions remain local. [OpenAI streaming documentation](https://developers.openai.com/api/docs/guides/streaming-responses)

**Cancel generation** closes the client connection and keeps the partial preview visible with its controls disabled. **Restart replay** starts a new offline session. The bundled replay opens on launch and remains available without credentials in both builds.

In a live-enabled build with tests, `native.workbench_live_transport` exercises the HTTP event stream against a loopback fixture. The test uses local fixture credentials for OpenAI and OpenRouter, configures the Local provider only through its environment variables with no key, checks which base URLs are accepted, and makes no external requests. With a valid OpenRouter key and `BUILD_TESTING=ON`, pass `--verify-openrouter` to the Workbench binary to run the opt-in smoke check. It sends two requests to OpenRouter and uses account credits.

## Build, install and run the independent host

Use CMake 3.27+, a C++20 compiler, Cargo with a Rust 2024 toolchain, and wxWidgets 3.2 with the core, base, adv, and richtext modules. The example also requires wxWidgets' native UI action simulator. The verified configuration uses Linux x86-64, Clang 21, Rust 1.98, wxGTK 3.2.9 and Xvfb. Cargo resolves the locked dependencies at build time. Once cached, use `-DOPENUIWX_CARGO_OFFLINE=ON` for an offline build. The Rust adapter currently uses Cargo's development profile for every CMake configuration.

```sh
cmake -S . -B build/dev-linux -DCMAKE_BUILD_TYPE=Debug
cmake --build build/dev-linux --parallel
xvfb-run -a ctest --test-dir build/dev-linux --output-on-failure
cmake --install build/dev-linux --prefix "$PWD/build/sdk"

cmake -S examples/minimal -B build/minimal -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/minimal --parallel
build/minimal/openuiwx_minimal_host
```

The host replays a bundled OpenUI Lang program in three chunks. Edit the name while the replay is running, then activate **Record name** to see the event and its context in the host window. The installed example runs without Cargo, Node.js, network access or credentials.

With `BUILD_TESTING=ON` in the independent host, run `build/minimal/openuiwx_catalog_test --preview` to explore the offline catalog. Submitting the sample form displays its data in the host status bar.

Run `GDK_BACKEND=x11 xvfb-run -a ctest --test-dir build/minimal --output-on-failure` for the automated verification. On an X11 desktop, use `ctest --test-dir build/minimal --output-on-failure` to test on the active display. The automated test uses native keyboard and mouse input, so an isolated Xvfb display is preferable.

## Run the wxPython embedding proof

Install the verified Linux wheel for Ubuntu 26.04 (Python 3.14), Debian 13 (Python 3.13) or Ubuntu 24.04 (Python 3.12) and run its bundled report, station explorer, or confirmed-write example in a virtual environment. [Python wheel guide](docs/PYTHON_PACKAGE.md)

For a source build, build against the installed SDK from the previous section. Use a matching distro wxPython and wxGTK development build. The verified setup uses Ubuntu 26.04.1 x86-64, CPython 3.14.4, Phoenix 4.2.4, and wxGTK 3.2.9. On Ubuntu, the additional packages are `python3-dev` and `python3-wxgtk4.0`.

```sh
cmake -S bindings/python -B build/wxpython -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/wxpython --parallel
python3 examples/wxpython/report.py --binding-dir build/wxpython
GDK_BACKEND=x11 xvfb-run -a ctest --test-dir build/wxpython --output-on-failure
```

Type in the name field and press **F6** to deliver the banner while the field has focus. Keep stepping until the chart appears, then submit the form to see its action in the host. The report's custom wxPython gauge advances from 25% to 75% to 100% as data arrives. The report uses the installed C++ renderer and runs without provider credentials. [Python native component contract](docs/STREAMING.md#python-native-components)

### Run the Python station queries

```sh
python3 examples/wxpython/stations.py --binding-dir build/wxpython
```

Choose a station to load the bundled readings into a native table and chart. The named Python provider runs in a worker thread and submits its result through the C++ query broker. Changing stations clears the previous readings while the new query is pending. [Python query API and cancellation behavior](docs/STREAMING.md#python-query-providers)

### Run the confirmed Python write demo

```sh
python3 examples/wxpython/notes.py --binding-dir build/wxpython
```

Edit the note and choose **Save note** to review the target and arguments. Choose **Yes** to update the in-memory note and refresh its displayed value, or **No** to leave it as it was. The example runs offline and keeps changes only for the current run. [Python mutation contract](docs/STREAMING.md#python-mutation-providers)

## Run the Data Inspector

The independent Data Inspector host demonstrates two registered wxWidgets controls and an offline, read-only sensor query. Load the bundled dataset or open a CSV with the header `station,temperature,humidity` and rows for North or South stations. The station filter drives the custom summary and humidity gauge. **View → Compare stations** adds a computed table and chart.

Build the example against the installed SDK.

```sh
cmake -S examples/data-inspector -B build/data-inspector -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/data-inspector --parallel
build/data-inspector/openuiwx_data_inspector
GDK_BACKEND=x11 xvfb-run -a ctest --test-dir build/data-inspector --output-on-failure
```

For a transport-only build, configure with `-DOPENUIWX_BUILD_RENDERER=OFF -DOPENUIWX_NATIVE_SMOKE=OFF`.

See [build status](docs/BUILD_STATUS.md), [streaming behavior](docs/STREAMING.md), [component coverage](docs/COMPONENT_COVERAGE.md), [conformance](docs/CONFORMANCE.md), and [upstream provenance](docs/UPSTREAM.md) for results, limitations and version pins.

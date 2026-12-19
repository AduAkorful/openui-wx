# Host tools: queries and mutations

OpenUI Lang programs can call tools. A `Query` reads data and can refresh on an interval; a `Mutation` changes something and is triggered by a button. OpenUI WX never runs a tool itself. It turns tool calls into requests that the host fulfils with its own code, under rules the host controls.

```mermaid
sequenceDiagram
    participant S as Generated source
    participant R as RendererPanel
    participant H as Host
    S->>R: Query("station_readings", {station: "North"})
    H->>R: poll_tools(session)
    R-->>H: ToolRequest{id, name, arguments_json, kind=query}
    H->>H: run provider
    H->>R: complete_tool(session, id, true, result_json)
    R-->>S: query value updates, UI re-renders
```

## Allow the tools

Tools are denied by default. List every allowed name and its kind when constructing the panel:

```cpp
using openui::wx::ToolKind;

openui::wx::RendererOptions options;
options.allowed_tools = {
    {"station_readings", ToolKind::query},
    {"save_note", ToolKind::mutation},
};
renderer_ = new RendererPanel(this, options);
```

Names match exactly and case-sensitively. A call to any other name, or to a query name used as a mutation, fails with a diagnostic and never reaches the host.

## Poll and complete requests

Queries start after `finish_stream`. Poll from a GUI timer and deliver results on the GUI thread:

```cpp
void MainFrame::poll() {
    for (const auto& request : renderer_->poll_tools(session_)) {
        if (request.kind != ToolKind::query || in_flight_.contains(request.id)) continue;
        in_flight_.insert(request.id);
        const auto result = run_query(request.name, request.arguments_json);   // your code
        renderer_->complete_tool(session_, request.id, result.has_value(), result.value_or(""));
    }
}
```

`poll_tools` returns every request that is still pending, so the host should remember which it has already started. Calling it also advances refresh intervals and deadlines, which is why it belongs on a timer (for example every 100 ms).

On success, pass a JSON value as the result. On failure, pass `false`; the program sees a generic tool error, and the host's own error text is never shown to the model.

### Running providers asynchronously

Slow providers should run off the GUI thread. Key each job by panel, session and request ID, and deliver the result back with `CallAfter`. Before completing, check that the panel still exists and the session is still current. If the request has disappeared from `poll_tools` (the program changed, the session ended, or the deadline passed), drop the result; `complete_tool` would return `tool_rejected` anyway.

## Confirm mutations

A mutation appears as a request with `kind == ToolKind::mutation` and `confirmed == false`. The host must ask the user before doing anything:

```cpp
for (const auto& request : renderer_->poll_tools(session_)) {
    if (request.kind != ToolKind::mutation || request.confirmed) continue;
    const bool approved = ask_user(request.name, request.arguments_json);   // show the full arguments
    renderer_->confirm_mutation(session_, request.id, approved);
    if (approved) {
        const auto result = run_mutation(request.name, request.arguments_json);
        renderer_->complete_tool(session_, request.id, result.has_value(), result.value_or(""));
    }
}
```

Declining ends the button's action sequence. A successful result resumes it from the next step, attributed to the original button. A failed result stops it and records a diagnostic. The panel accepts one completion per confirmed mutation, and runs one mutation at a time.

## Bounds

The broker limits each panel to 32 pending requests, 1 MiB of JSON per argument and result, a 30-second deadline, and a minimum query refresh interval of 250 ms. See [Limits](../reference/limits.md#host-tools).

## What the host owns

The renderer guarantees that only allowed names reach the host, that mutations wait for confirmation, and that late or stale results are discarded. Everything about the data itself is up to the host:

- validating arguments against your own schema;
- authorization and resource scoping;
- idempotency and retries for writes;
- timeouts for your own I/O.

Replay sessions never issue tool requests.

## In Python

The wxPython binding runs this loop for you with a worker pool and a built-in confirmation dialog. See [Python: queries and mutations](python.md#queries).

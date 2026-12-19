# Security policy

## Supported versions

| Version | Supported |
| --- | --- |
| 0.1.x | Yes |

Security fixes are released for the latest minor version.

## Reporting a vulnerability

Please do not report security problems in public issues, pull requests or discussions.

Report them privately through GitHub's private vulnerability reporting: open the repository's **Security** tab and choose **Report a vulnerability**. Include:

- the affected version or commit,
- the OpenUI Lang source, trace file or host code that triggers the problem,
- the platform, wxWidgets version and, for the Python binding, the Python and wxPython versions,
- the impact you observed or expect.

You will receive an acknowledgement within five working days. We will keep you informed while we investigate, agree on a disclosure date with you, and credit you in the release notes unless you prefer otherwise.

## Security model

OpenUI WX renders source that a language model or another untrusted party may have written. The renderer is designed so that such source cannot act on the host's behalf without the host's consent.

- **Bounded input.** Each session accepts at most `RendererOptions::source_byte_limit` bytes (1 MiB by default). Invalid or truncated UTF-8 is rejected. Single-line text inputs accept at most 16,384 characters.
- **No network or file access.** The renderer never opens a path or URL from the source. Images are displayed only when the host has registered a bitmap for that exact identifier with `RendererPanel::register_image`.
- **Actions are allow-listed.** Custom actions and `OpenUrl` reach the host only when listed in `RendererOptions::allowed_actions`. `OpenUrl` additionally requires an `http` or `https` URL with a host and without embedded credentials. The host decides whether to open it.
- **Host tools are allow-listed.** Queries and mutations run only when the host lists them in `RendererOptions::allowed_tools`. Mutations wait for the host to call `confirm_mutation`. Replay sessions disable tools, actions, mutations and custom components.
- **Passwords stay out of observers.** Password inputs are excluded from text-edit callbacks, `text_input` lookups and Workbench trace capture.
- **Memory safety at the boundary.** The Rust runtime does not unwind across the C ABI. A panic becomes a failure result and the session is discarded.

The Workbench live client reads API keys only from its process environment and never writes them to traces, logs or the screen. It accepts plain `http` only for loopback hosts. Requests set `store: false` and enable no tools.

Reports about behavior that is outside this model, such as a host that allow-lists an unsafe action, are still welcome. We may handle them as documentation or hardening changes.

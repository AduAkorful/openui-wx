"""Exercise the live client against a local Responses API stream fixture."""

import http.server
import json
import os
import subprocess
import sys
import threading
from pathlib import Path

PROMPT = Path(__file__).resolve().parent.parent / "fixtures" / "upstream-system-prompt.txt"


class ResponsesHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_POST(self):
        try:
            assert self.path == "/v1/responses"
            request = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            prompt = request["input"]
            if prompt == "local":
                assert "Authorization" not in self.headers
                assert request["model"] == "fixture-local-model"
            else:
                name = "workbench-test" if prompt == "cancel" else "workbench-test-openrouter"
                assert self.headers["Authorization"] == f"Bearer {name}-key"
                assert request["model"] == f"{name}-model"
            assert request["stream"] is True and request["store"] is False
            assert request["max_output_tokens"] == 8192
            with open(PROMPT, encoding="utf-8") as upstream:
                assert request["instructions"].startswith(upstream.read() + "\n## Native desktop preview\n")
            assert "tools" not in request
            self.server.requests.append(prompt)
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream; charset=utf-8")
            self.end_headers()
            if prompt in self.server.disconnected:
                field = "partial" if prompt == "cancel" else "switchField"
                self.delta(f'root = Stack([{field}])\n{field} = Input("name", "Partial", "text")\n')
                self.connection.settimeout(8)
                try:
                    if self.connection.recv(1) == b"":
                        self.server.disconnected[prompt].set()
                except ConnectionResetError:
                    self.server.disconnected[prompt].set()
            elif prompt == 'complete: "café"':
                self.delta('root = Stack([finishedField, heading])\nfinishedField = Input("name", "Ready", "text")\n')
                self.delta('heading = InlineHeader("Café ready")\n')
                self.event("response.output_text.done")
                self.event("response.completed")
            elif prompt == "local":
                self.delta('root = Stack([localField])\nlocalField = Input("name", "From a local model", "text")\n')
                self.event("response.completed")
            elif prompt == "truncated":
                self.delta('root = Stack([unfinished])\nunfinished = Input("name", "Incomplete", "text")\n')
                self.event("response.output_text.done")
            else:
                raise AssertionError("Unexpected fixture prompt")
        except (AssertionError, KeyError, ValueError, OSError) as exc:
            self.server.errors.append(str(exc) or type(exc).__name__)

    def event(self, kind, **fields):
        data = json.dumps({"type": kind, **fields}, ensure_ascii=False)
        event = f": fixture\r\nevent: {kind}\r\ndata: {data}\r\n\r\n".encode()
        # Flush separately across a UTF-8 code point and across an SSE record
        # boundary. The client must also tolerate coalescing by the transport.
        split = event.find(b"\xc3") + 1 or len(event) // 2
        for part in (event[:split], event[split:-1], event[-1:]):
            self.wfile.write(part)
            self.wfile.flush()

    def delta(self, text):
        self.event("response.output_text.delta", delta=text)


def main(executable):
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), ResponsesHandler) as server:
        server.requests = []
        server.errors = []
        server.disconnected = {prompt: threading.Event() for prompt in ("cancel", "switch")}
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        try:
            subprocess.run([executable, "--verify-live", str(server.server_port)], check=True, timeout=20)
            assert server.requests == ["cancel", 'complete: "café"', "truncated", "switch"]
            for prompt, disconnected in server.disconnected.items():
                assert disconnected.wait(2), f"{prompt} did not close the live HTTP connection"
            assert not server.errors, server.errors
            # The local provider is configured only through the environment, as a user would.
            environment = {key: value for key, value in os.environ.items()
                           if key not in ("OPENAI_API_KEY", "OPENROUTER_API_KEY", "OPENUIWX_LOCAL_API_KEY")}
            environment["OPENUIWX_LOCAL_BASE_URL"] = f"http://127.0.0.1:{server.server_port}/v1/"
            environment["OPENUIWX_LOCAL_MODEL"] = "fixture-local-model"
            subprocess.run([executable, "--verify-local-provider"], check=True, timeout=20, env=environment)
            assert server.requests[-1] == "local", server.requests
            assert not server.errors, server.errors
        except subprocess.SubprocessError:
            print(f"Fixture requests: {server.requests!r}; errors: {server.errors!r}", file=sys.stderr)
            raise
        finally:
            server.shutdown()
            thread.join()


if __name__ == "__main__":
    main(sys.argv[1])

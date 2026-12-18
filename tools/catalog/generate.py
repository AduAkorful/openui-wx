#!/usr/bin/env python3
"""Generate the component audit from the pinned LibrarySpec."""
import collections
import hashlib
import json
from pathlib import Path

root = Path(__file__).resolve().parents[2]
source = (root / "schemas/standard.json").read_bytes()
lock = json.loads((root / "UPSTREAM.lock.json").read_text())
assert hashlib.sha256(source).hexdigest() == lock["standardComponentPackage"]["schemaSha256"]
components = json.loads(source)["components"]
manifest = json.loads((root / "tools/catalog/coverage.json").read_text())
rows = manifest["implemented"]
for group, reason in manifest["gaps"].items():
    for name in group.split():
        if name in rows:
            raise ValueError(f"Duplicate inventory entry for {name}")
        rows[name] = ["Unsupported", reason, "Pending"]
if set(rows) != set(components):
    raise ValueError(f"Missing {set(components) - set(rows)}; unexpected {set(rows) - set(components)}")
counts = collections.Counter(row[0] for row in rows.values())
def escape(text):
    return text.replace("|", "&#124;")

print("# Native component coverage\n")
print(f"The pinned OpenUI library contains {len(rows)} signatures. "
      f"The C++ catalog has {counts['Native']} direct native mapping, "
      f"{counts['Partial']} partial native mappings, "
      f"{counts['Data mapping']} data mappings, and {counts['Unsupported']} unsupported signatures. "
      "The wxPython host shares the native renderer, with separate host-level verification. Counts measure mapping status. Native tests verify the listed behavior on Linux wxGTK.\n")
print("The signatures preserve upstream positional argument order. Bounds, variant gaps and control lifetimes are described in [Streaming and the native panel](STREAMING.md).\n")
print("| Component and positional arguments | C++ status | Native behavior and limitations | Evidence |")
print("| --- | --- | --- | --- |")
for name, component in components.items():
    status, description, evidence = rows[name]
    print(f"| `{escape(component['signature'])}` | {status} | {escape(description)} | {escape(evidence)} |")

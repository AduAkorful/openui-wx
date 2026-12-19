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
        rows[name] = ["Unsupported", "", reason, "Pending"]
if set(rows) != set(components):
    raise ValueError(f"Missing {set(components) - set(rows)}; unexpected {set(rows) - set(components)}")
counts = collections.Counter(row[0] for row in rows.values())
def escape(text):
    return text.replace("|", "&#124;")

partial = sorted(name for name, row in rows.items() if row[0] == "Partial")
print("# Native component coverage\n")
print(f"The pinned OpenUI library contains {len(rows)} signatures. "
      f"The C++ catalog renders {counts['Native']} natively, {counts['Partial']} partially, "
      f"maps {counts['Data mapping']} as data consumed by their parent component, "
      f"and leaves {counts['Unsupported']} unsupported. "
      "The wxPython host shares the native renderer, with separate host-level verification. "
      "Native tests verify the listed behavior on Linux wxGTK.\n")
print("- **Native**: the component renders as native controls with its content, data and interaction. "
      "Known gaps list visual differences from the upstream web look and behavior not yet verified.")
print("- **Partial**: an upstream mode, prop value or interaction is missing. "
      f"This applies to {', '.join(partial)}.")
print("- **Data mapping**: the element carries data that its parent component consumes; it draws nothing itself.\n")
print("The signatures preserve upstream positional argument order. Size bounds are listed in [Limits](reference/limits.md), and control identity across updates is described in [Architecture](architecture.md#widget-identity-and-reconciliation).\n")
print("| Component and positional arguments | Status | Native behavior | Known gaps | Evidence |")
print("| --- | --- | --- | --- | --- |")
for name, component in components.items():
    status, behavior, gaps, evidence = rows[name]
    print(f"| `{escape(component['signature'])}` | {status} | {escape(behavior)} | {escape(gaps) or 'None'} | {escape(evidence)} |")

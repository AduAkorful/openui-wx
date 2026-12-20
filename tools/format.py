"""Format the repository's C++ sources with clang-format, or check that they are formatted.

    python3 tools/format.py           # rewrite every tracked C++ source in place
    python3 tools/format.py --check   # list the sources that differ and fail

The style is .clang-format at the repository root. Output differs between clang-format releases,
so this takes the release below: `pip install clang-format==21.1.8` provides it. Set CLANG_FORMAT
to use a binary that is not on the path.
"""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RELEASE = "21.1."
PATTERNS = ("*.cpp", "*.hpp", "*.h")


def sources():
    listed = subprocess.check_output(["git", "ls-files", "-z", "--", *PATTERNS], cwd=ROOT, text=True)
    return [name for name in listed.split("\0") if name]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="report unformatted sources instead of rewriting them")
    check = parser.parse_args().check
    binary = os.environ.get("CLANG_FORMAT") or shutil.which("clang-format")
    if not binary:
        sys.exit("clang-format was not found; install it with `pip install clang-format==21.1.8`")
    version = subprocess.check_output([binary, "--version"], text=True)
    if f"version {RELEASE}" not in version:
        sys.exit(f"clang-format {RELEASE}x is required, found: {version.strip()}")
    files = sources()
    if not check:
        subprocess.check_call([binary, "-i", "--style=file", *files], cwd=ROOT)
        return
    unformatted = []
    for name in files:
        original = (ROOT / name).read_bytes()
        formatted = subprocess.check_output([binary, "--style=file", f"--assume-filename={name}", name], cwd=ROOT)
        if formatted != original:
            unformatted.append(name)
    for name in unformatted:
        print(f"not formatted: {name}")
    if unformatted:
        sys.exit(f"{len(unformatted)} of {len(files)} sources need `python3 tools/format.py`")
    print(f"{len(files)} sources are formatted")


if __name__ == "__main__":
    main()

"""Records openuiwx_capture streaming a document and saves the recording as an animated WebP.

    python3 record.py CAPTURE DOC OUT.webp [--size 900x1090] [--width 720] [--frame-ms 100]

CAPTURE is the openuiwx_capture executable. It runs on the display named by DISPLAY, which
should have no window manager, and this script grabs that display from outside the process
every --frame-ms milliseconds until the window closes. Grabbing from inside the renderer's
process disturbs its painting, so the frames are taken here. Needs Pillow with WebP support.
"""

import argparse
import os
import subprocess
import tempfile
import time
from pathlib import Path

from PIL import Image, ImageGrab

# Holds the finished page before the animation loops.
HOLD_MS = 2500


def blank(frame: Image.Image) -> bool:
    """True for a single-colour frame: the empty display, or the window before it paints."""
    return all(low == high for low, high in frame.getextrema())


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("capture", type=Path)
    parser.add_argument("document", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--size", default="900x1090")
    parser.add_argument("--width", type=int, default=720)
    parser.add_argument("--frame-ms", type=int, default=100)
    args = parser.parse_args()

    width, height = (int(part) for part in args.size.split("x"))
    display = os.environ["DISPLAY"]
    frames = []
    with tempfile.TemporaryDirectory() as scratch:
        process = subprocess.Popen([args.capture, args.document, Path(scratch) / "final.png", "--size", args.size])
        start = time.monotonic()
        while process.poll() is None:
            frame = ImageGrab.grab(bbox=(0, 0, width, height), xdisplay=display).convert("RGB")
            frames.append(frame)
            time.sleep(max(0.0, start + len(frames) * args.frame_ms / 1000 - time.monotonic()))
        if process.returncode != 0:
            raise SystemExit(f"{args.capture} exited with status {process.returncode}")

    # Drop the frames from before the window appeared and after it closed.
    while frames and blank(frames[0]):
        frames.pop(0)
    while frames and blank(frames[-1]):
        frames.pop()
    if not frames:
        raise SystemExit("The recording has no visible frames")

    scaled = [frame.resize((args.width, round(height * args.width / width)), Image.Resampling.LANCZOS)
              for frame in frames]
    durations = [args.frame_ms] * len(scaled)
    durations[-1] = HOLD_MS
    scaled[0].save(args.output, save_all=True, append_images=scaled[1:], duration=durations, loop=0,
                   quality=82, method=6)


if __name__ == "__main__":
    main()

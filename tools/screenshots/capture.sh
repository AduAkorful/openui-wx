#!/bin/sh
# Regenerates the README screenshots in docs/images from report.oui: the finished report in
# light and dark Adwaita, and an animation of it streaming in.
#
#   xvfb-run -a -s "-screen 0 1280x1200x24" tools/screenshots/capture.sh SDK_PREFIX
#
# SDK_PREFIX is an installed OpenUI WX SDK. Run under a display with no window manager, so
# the window sits undecorated at the screen origin. Needs python3 with Pillow (WebP support).
# Set WX_CONFIG to a wx-config executable, and WX_CONFIG_OPTIONS to options for it, to pass
# them to CMake.
set -eu

if [ $# -ne 1 ]; then
    echo "usage: $0 SDK_PREFIX" >&2
    exit 2
fi

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
build="$repo/build/screenshots"
images="$repo/docs/images"

cmake -S "$here" -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$1" \
    ${WX_CONFIG:+-DwxWidgets_CONFIG_EXECUTABLE="$WX_CONFIG"} \
    ${WX_CONFIG_OPTIONS:+-DwxWidgets_CONFIG_OPTIONS="$WX_CONFIG_OPTIONS"}
cmake --build "$build" --parallel
capture="$build/openuiwx_capture"

mkdir -p "$images"
export GDK_BACKEND=x11 NO_AT_BRIDGE=1
GTK_THEME=Adwaita:light "$capture" "$here/report.oui" "$images/report-light.png"
GTK_THEME=Adwaita:dark "$capture" "$here/report.oui" "$images/report-dark.png"

GTK_THEME=Adwaita:light python3 "$here/record.py" "$capture" "$here/report.oui" "$images/report-streaming.webp"
echo "Wrote report-light.png, report-dark.png and report-streaming.webp to $images"

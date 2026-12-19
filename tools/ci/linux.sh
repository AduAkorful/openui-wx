#!/bin/sh
# Builds and tests OpenUI WX on Linux: the SDK, Workbench and unit tests from the source tree,
# then the examples, installed-SDK tests and wxPython binding against the installed SDK.
#
# Native tests open windows, so run this under a display, for example:
#   GDK_BACKEND=x11 xvfb-run -a tools/ci/linux.sh
#
# Environment:
#   OPENUIWX_PRESET          configure preset for the source tree build (default: dev-live)
#   OPENUIWX_CARGO_OFFLINE   ON to build the Rust runtime from the local Cargo cache only
set -eu

repo=$(cd "$(dirname "$0")/../.." && pwd)
preset=${OPENUIWX_PRESET:-dev-live}
offline=${OPENUIWX_CARGO_OFFLINE:-OFF}
jobs=$(nproc)
sdk="$repo/build/$preset-sdk"
consumers="$repo/build/$preset-consumers"

section() { printf '\n==> %s\n' "$*"; }

cd "$repo"

section "Configure $preset"
cmake --preset "$preset" -DOPENUIWX_CARGO_OFFLINE="$offline"

section "Build $preset"
cmake --build --preset "$preset" --parallel "$jobs"

# Native tests drive real keyboard focus, so they run one at a time.
section "Test $preset"
ctest --preset "$preset"

section "Install the SDK to $sdk"
rm -rf "$sdk"
cmake --install "build/$preset"

wx_config=$(sed -n 's/^wxWidgets_CONFIG_EXECUTABLE:FILEPATH=//p' "build/$preset/CMakeCache.txt")
for project in examples/minimal examples/data-inspector tests/installed_sdk bindings/python; do
    name=$(echo "$project" | tr / -)
    section "Build and test $project against the installed SDK"
    cmake -S "$project" -B "$consumers/$name" -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
        -DCMAKE_PREFIX_PATH="$sdk" -DwxWidgets_CONFIG_EXECUTABLE="$wx_config"
    cmake --build "$consumers/$name" --parallel "$jobs"
    ctest --test-dir "$consumers/$name" --output-on-failure --no-tests=error
done

section "All checks passed"

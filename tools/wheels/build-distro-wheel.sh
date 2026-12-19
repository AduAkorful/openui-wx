#!/bin/sh
# Builds and verifies the wxPython wheel for another distro's Python without
# Docker or root. The root folder comes from mmdebstrap's unshare mode, for
# example:
#   mmdebstrap --mode=unshare --variant=apt --include=build-essential,cmake,pkgconf,\
#   libwxgtk3.2-dev,python3-dev,python3-venv,python3-wxgtk4.0,xvfb,xauth,\
#   fonts-dejavu-core trixie debian13.tar
#   mkdir debian13 && tar -xf debian13.tar -C debian13 --exclude='./dev/*'
# Usage: build-distro-wheel.sh ROOT PYWHEELS OUT
# PYWHEELS holds the build and scikit-build-core 0.11.6 wheels with their
# dependencies. The host's Rust toolchain and Cargo cache are mounted in, and
# the build runs without network access.
set -eu
root=$(realpath "$1"); pywheels=$(realpath "$2"); mkdir -p "$3"; out=$(realpath "$3")
repo=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
rustup_home=${RUSTUP_HOME:-$HOME/.rustup}; cargo_home=${CARGO_HOME:-$HOME/.cargo}

rm -rf "$root/work"; mkdir -p "$root/work/src"
git -C "$repo" ls-files -z --cached --others --exclude-standard |
    (cd "$repo" && tar --null -T - -cf -) | tar -xf - -C "$root/work/src"

toolchain=$(rustup which rustc | sed 's,/bin/rustc$,,')
exec bwrap --unshare-user --uid 0 --gid 0 --unshare-net --unshare-ipc --unshare-pid --die-with-parent \
    --bind "$root" / --dev /dev --proc /proc --tmpfs /tmp \
    --ro-bind "$toolchain" /opt/rust --ro-bind "$cargo_home/registry" /opt/cargo/registry \
    --ro-bind "$pywheels" /pywheels --bind "$out" /out \
    --setenv PATH /opt/rust/bin:/usr/sbin:/usr/bin:/sbin:/bin --setenv CARGO_HOME /opt/cargo \
    --setenv LANG C.UTF-8 --unsetenv DISPLAY --unsetenv WAYLAND_DISPLAY \
    sh /work/src/tools/wheels/build-in-root.sh

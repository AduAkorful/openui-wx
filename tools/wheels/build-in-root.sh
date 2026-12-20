#!/bin/sh
# Runs inside a distro root (see build-distro-wheel.sh) with no network access,
# or in that distro's container for a release (see .github/workflows/release.yml).
# Builds the Linux SDK and the wxPython wheel against that distro's own
# libraries, installs the wheel into a clean environment, and runs the
# installed-wheel checks. Writes the SDK archive, the wheel, their checksums and
# a log to the output folder.
#
# Environment:
#   OPENUIWX_WORK      work folder holding the source in src/ (default: /work)
#   OPENUIWX_PYWHEELS  folder with the build and scikit-build-core wheels (default: /pywheels)
#   OPENUIWX_OUT       output folder (default: /out)
set -eu
work=${OPENUIWX_WORK:-/work}
pywheels=${OPENUIWX_PYWHEELS:-/pywheels}
out=${OPENUIWX_OUT:-/out}
nproc=$(nproc)
export HOME=/root GDK_BACKEND=x11 NO_AT_BRIDGE=1

cmake -S "$work/src" -B "$work/sdk-build" -DCMAKE_BUILD_TYPE=Release \
    -DOPENUIWX_PACKAGE_LINUX=ON -DBUILD_TESTING=OFF -DOPENUIWX_CARGO_OFFLINE=ON
cmake --build "$work/sdk-build" --parallel "$nproc"
cpack --config "$work/sdk-build/CPackConfig.cmake" -B "$work/dist"
tar -xzf "$work"/dist/OpenUIWX-*-linux-x86_64.tar.gz -C "$work"
sdk=$(echo "$work"/OpenUIWX-*-linux-x86_64)

python3 -m venv --system-site-packages "$work/build-env"
"$work/build-env/bin/pip" install --quiet --no-index --find-links "$pywheels" build scikit-build-core==0.11.6
(cd "$work/src" && CMAKE_GENERATOR="Unix Makefiles" "$work/build-env/bin/python" -m build --wheel \
    --no-isolation --outdir "$work/wheel" \
    -C"cmake.define.OpenUIWX_DIR=$sdk/lib/cmake/OpenUIWX" \
    -C"cmake.define.OPENUIWX_WHEEL_NOTICES=$sdk/share/OpenUIWX/licenses")
wheel=$(echo "$work"/wheel/openui_wx-*.whl)
name=$(basename "$wheel")
log="$out/${name%.whl}.verification.log"

# A plain subshell keeps errexit; inside an || list the shell would ignore failures.
set +e
(
    set -e
    . /etc/os-release
    echo "Built and verified on $PRETTY_NAME with $(python3 --version)"
    python3 -c 'import wx; print(wx.version())'
    python3 -m venv --system-site-packages "$work/clean environment"
    "$work/clean environment/bin/pip" install --no-index --no-deps "$wheel"
    "$work/clean environment/bin/pip" show openui-wx
    cd /
    for check in "report --verify" verify_queries "verify_queries --consume-destroy" verify_mutations; do
        # shellcheck disable=SC2086
        xvfb-run -a "$work/clean environment/bin/python" -m openui_wx_examples.$check
    done
    "$work/clean environment/bin/python" -m openui_wx_examples.verify_abi
    echo "All five installed-wheel verification cases passed."
) > "$log" 2>&1
status=$?
set -e
if [ "$status" -ne 0 ]; then
    cat "$log"
    rm -f "$log"
    echo "Installed-wheel verification failed." >&2
    exit 1
fi

archive=$(echo "$work"/dist/OpenUIWX-*-linux-x86_64.tar.gz)
cp "$wheel" "$archive" "$out/"
(cd "$out" && sha256sum "$name" > "$name.sha256" && sha256sum "$(basename "$archive")" > "$(basename "$archive").sha256")
cat "$log"

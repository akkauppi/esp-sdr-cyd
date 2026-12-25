#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
source "$(dirname "$0")/environment.sh"
profile="${1:-rf}"
export IDF_PY_BUILD_JOBS="${IDF_PY_BUILD_JOBS:-4}"
cd "$RF_ROOT"
case "$profile" in
    baseline)
        # Separate checkout even when building from the locally modified tree.
        if [[ ! -e "$RF_CACHE/display/.git" ]]; then
            git clone --no-checkout --branch displays "$RF_FORK_URL" "$RF_CACHE/display"
            git -C "$RF_CACHE/display" checkout --detach "$RF_FORK"
        fi
        cd "$RF_CACHE/display"
        git submodule update --init --recursive components/esp-dsp
        if [[ "$(git rev-parse HEAD)" != "$RF_FORK" || -n "$(git status --porcelain --untracked-files=no)" ]]; then
            echo 'Refusing to label a modified or different checkout as the baseline.' >&2
            exit 1
        fi
        defaults="sdkconfig.defaults;sdkconfig.defaults.cyd"
        ;;
    rf)
        defaults="sdkconfig.defaults;sdkconfig.defaults.cyd;sdkconfig.defaults.rf"
        export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct)}"
        ;;
    *) echo "Usage: $0 [rf|baseline]" >&2; exit 2 ;;
esac
[[ "$(git -C components/esp-dsp rev-parse HEAD)" == "$RF_DSP" ]] || {
    echo 'Wrong ESP-DSP revision. Run scripts/bootstrap.sh from a clean checkout.' >&2
    exit 1
}
build="$PWD/build-$profile"
# Regenerate sdkconfig when a defaults file changes, even for an incremental build.
IFS=';' read -r -a inputs <<< "$defaults"
mkdir -p "$build"
digest="$(sha256sum "${inputs[@]}" sdkconfig.defaults.esp32 main/Kconfig.projbuild | sha256sum | cut -d' ' -f1)"
if [[ ! -f "$build/defaults.sha" || "$(< "$build/defaults.sha")" != "$digest" ]]; then
    if [[ -f "$build/sdkconfig" ]]; then mv "$build/sdkconfig" "$build/sdkconfig.previous"; fi
    echo "$digest" > "$build/defaults.sha"
fi
idf.py -B "$build" -DIDF_TARGET=esp32 -DSDKCONFIG="$build/sdkconfig" -DSDKCONFIG_DEFAULTS="$defaults" build
grep -qx 'CONFIG_ESP_SDR_CYD=y' "$build/sdkconfig"
grep -qx 'CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y' "$build/sdkconfig"
if [[ "$profile" != baseline ]]; then grep -qx 'CONFIG_RF_INSTRUMENT=y' "$build/sdkconfig"; fi
python "$RF_ROOT/scripts/package.py" "$profile" "$build" "$RF_ROOT/artifacts/$profile"

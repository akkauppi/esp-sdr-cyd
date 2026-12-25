#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Host prerequisites in docs/rf/build.md. No sudo or changes to shell startup.
set -euo pipefail
source "$(dirname "$0")/versions.sh"
mkdir -p "$RF_CACHE"
cd "$RF_ROOT"
if ! test -d "$RF_IDF_PATH/.git"; then
    mkdir -p "$RF_IDF_PATH"
    git -C "$RF_IDF_PATH" init -q
    git -C "$RF_IDF_PATH" remote add origin https://github.com/espressif/esp-idf.git
fi
if ! git -C "$RF_IDF_PATH" rev-parse --verify HEAD >/dev/null 2>&1; then
    git -C "$RF_IDF_PATH" fetch --depth 1 origin "$RF_IDF"
    git -C "$RF_IDF_PATH" checkout --detach "$RF_IDF"
fi
if [[ "$(git -C "$RF_IDF_PATH" rev-parse HEAD)" != "$RF_IDF" ]]; then
    echo "Expected ESP-IDF $RF_IDF. Choose another RF_IDF_PATH for this checkout." >&2
    exit 1
fi
git -C "$RF_IDF_PATH" submodule update --init --recursive --depth 1 --jobs 4
if [[ ! -f components/esp-dsp/CMakeLists.txt ]]; then
    git submodule update --init --recursive components/esp-dsp
fi
python3 -m venv "$RF_CACHE/host"
"$RF_CACHE/host/bin/python" -m pip install 'cmake==3.31.6' 'ninja==1.11.1.4'
PIP_CONSTRAINT="$RF_ROOT/scripts/idf-python.lock" "$RF_IDF_PATH/install.sh" esp32
echo 'Ready. Run scripts/build.sh'

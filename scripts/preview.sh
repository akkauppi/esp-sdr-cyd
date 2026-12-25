#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
cache="${RF_CACHE:-$HOME/.cache/esp-sdr-cyd}"
root="${WASI_ROOT:-$cache/packages/local/usr}"
if [[ ! -x "$root/bin/clang-18" ]]; then root=/usr; fi
clang="${CLANG:-$root/bin/clang-18}"
linker="${WASM_LD:-$root/bin/wasm-ld-18}"
if [[ ! -x "$clang" || ! -x "$linker" ]]; then
    echo "Install clang-18 lld-18 wasi-libc libclang-rt-18-dev-wasm32 or set WASI_ROOT." >&2
    exit 1
fi
mkdir -p build-preview
export LD_LIBRARY_PATH="$root/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"
"$clang" --target=wasm32-wasi --sysroot="$root" -fuse-ld="$linker" -mexec-model=reactor \
    -std=c11 -O3 -Wall -Wextra -Werror -I main/rf -Wl,--strip-all \
    preview/wasm.c main/rf/{measurement,codec,ui,display,controls}.c -o build-preview/rf.wasm
python3 - <<'PY'
from base64 import b64encode
from pathlib import Path
src = Path("preview/shell.html").read_text()
assert src.count("%%WASM%%") == 1
payload = b64encode(Path("build-preview/rf.wasm").read_bytes()).decode('ascii')
Path("preview/index.html").write_text(src.replace("%%WASM%%", payload))
print("Open preview/index.html directly in a modern browser.")
PY

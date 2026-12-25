#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
dir="$(mktemp -d)"
cleanup_recording_tool() {
    rm -f -- "$dir/read-rfs"
    rmdir -- "$dir"
}
trap cleanup_recording_tool EXIT
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -I "$root/main/rf" \
    "$root/scripts/recording.c" "$root/main/rf/codec.c" "$root/main/rf/measurement.c" -o "$dir/read-rfs"
"$dir/read-rfs" "$@"

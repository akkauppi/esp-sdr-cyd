#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
dest="$(mktemp -d)"
cleanup_test_directory() {
    rm -f -- "$dest/rf_core" "$dest/rf_card" "$dest/rf_stress" "$dest"/*.o "$dest"/RF????.RFS
    rmdir -- "$dest"
}
trap cleanup_test_directory EXIT
flags=(-std=c11 -g -O1 -fno-omit-frame-pointer -Wall -Wextra -Werror -I main/rf -I main/common)
if [[ "${SANITIZE:-1}" == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-sanitize-recover=all -no-pie)
fi
for unit in codec controls measurement ui display dsp; do
    "${CC:-cc}" "${flags[@]}" -c "main/rf/$unit.c" -o "$dest/$unit.o"
done
state=("$dest"/{codec,controls,measurement,ui}.o)
"${CC:-cc}" "${flags[@]}" tests/rf_core.c "${state[@]}" "$dest/display.o" "$dest/dsp.o" -o "$dest/rf_core" -lm
"$dest/rf_core"
"${CC:-cc}" "${flags[@]}" tests/rf_stress.c "${state[@]}" "$dest/display.o" -o "$dest/rf_stress"
"$dest/rf_stress"
"${CC:-cc}" "${flags[@]}" -I tests tests/rf_card.c "${state[@]}" -o "$dest/rf_card"
(cd "$dest" && ./rf_card)
if [[ "${1:-}" != --core ]]; then python3 -m unittest discover -s tests -p 'test_*.py'; fi

#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
source "$(dirname "$0")/environment.sh"
exec python "$RF_ROOT/scripts/board.py" "$@"

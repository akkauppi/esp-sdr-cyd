# SPDX-License-Identifier: GPL-3.0-or-later
# Keep the private PHY ABI and the DSP tables pinned to the display fork.
RF_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
RF_CACHE="${RF_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/esp-sdr-cyd}"
RF_IDF=25fe69f946311abdaf9ad56591f25fedbc20ac98
RF_DSP=a53a0756833c045311ea1d79a2badf495cdfde4c
RF_FORK=2d32152ace0494c285021eae7209664ee71fba68
RF_FORK_URL=https://github.com/andrewsharmon/esp-sdr-art.git
export IDF_TOOLS_PATH="${RF_TOOLS_PATH:-$RF_CACHE/tools}"
RF_IDF_PATH="${RF_IDF_PATH:-$RF_CACHE/idf}"
export PIP_DISABLE_PIP_VERSION_CHECK=1

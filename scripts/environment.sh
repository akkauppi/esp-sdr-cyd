# SPDX-License-Identifier: GPL-3.0-or-later
# Source this file in a bash shell, or use scripts/build.sh.
source "$(dirname "${BASH_SOURCE[0]}")/versions.sh"
if [[ ! -x "$RF_IDF_PATH/tools/idf.py" || "$(git -C "$RF_IDF_PATH" rev-parse HEAD)" != "$RF_IDF" ]]; then
    echo "Run scripts/bootstrap.sh to install ESP-IDF $RF_IDF." >&2
    return 1
fi
# Do not activate a second Python environment on top of ESP-IDF.
if [[ -x "$RF_CACHE/host/bin/ninja" ]]; then
    export PATH="$RF_CACHE/host/bin:$PATH"
fi
if [[ -d "$RF_CACHE/packages/local/usr/bin" ]]; then
    export PATH="$RF_CACHE/packages/local/usr/bin:$PATH"
    export BISON_PKGDATADIR="$RF_CACHE/packages/local/usr/share/bison"
    export M4="$RF_CACHE/packages/local/usr/bin/m4"
fi
unset IDF_PATH IDF_PYTHON_ENV_PATH IDF_PATH_FORCE
# SDK-supplied shell activation uses optional unset variables.
case $- in *u*) rf_had_nounset=yes; set +u ;; *) rf_had_nounset=no ;; esac
source "$RF_IDF_PATH/export.sh" >/dev/null || return 1
if [[ "$rf_had_nounset" == yes ]]; then set -u; fi
unset rf_had_nounset

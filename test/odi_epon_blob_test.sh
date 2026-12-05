#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# odi_epon_blob_test.sh -- compiles and runs odi_epon_blob_test.c: the rules
# an EPON init table must meet to be loaded, and the two record kinds only
# that table holds, in the replay engine. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
python3 "$ROOT/tools/regtrace/replayblob.py" build-tables
BIN=$(mktemp -t odi_epon_blob_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c99 -Wall -Wextra -Werror -I "$ROOT/test" -o "$BIN" "$ROOT/test/odi_epon_blob_test.c"
"$BIN"

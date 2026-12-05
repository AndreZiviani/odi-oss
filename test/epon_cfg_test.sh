#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# epon_cfg_test.sh -- compiles and runs epon_cfg_test.c with the host cc:
# the parse half of the config store reader of oamd (src/epon/cfg.c), with
# the file access left out. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t epon_cfg_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c11 -Wall -Wextra -Werror -DCFG_NO_FILES -I "$ROOT/src/epon" -o "$BIN" \
	"$ROOT/test/epon_cfg_test.c" "$ROOT/src/epon/cfg.c"
"$BIN"

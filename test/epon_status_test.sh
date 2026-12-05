#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# epon_status_test.sh -- compiles and runs epon_status_test.c with the
# host cc: the status of oamd as text (src/epon/status.c), the keys of
# `oamd -s` and what stands behind them. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t epon_status_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c11 -Wall -Wextra -Werror -I "$ROOT/src/epon" -o "$BIN" \
	"$ROOT/test/epon_status_test.c" "$ROOT/src/epon/pdu.c" "$ROOT/src/epon/disc.c" \
	"$ROOT/src/epon/link.c" "$ROOT/src/epon/status.c" "$ROOT/src/epon/oui/util.c" \
	"$ROOT/src/epon/oui/ctc.c" "$ROOT/src/epon/oui/tk.c" "$ROOT/src/epon/oui/kt.c" \
	"$ROOT/src/epon/oui/pmc.c" "$ROOT/src/epon/oui/dasan.c" "$ROOT/src/epon/oui/gcom.c" \
	"$ROOT/src/epon/oui/cortina.c"
"$BIN"

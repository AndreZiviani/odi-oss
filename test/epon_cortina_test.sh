#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# epon_cortina_test.sh -- compiles and runs epon_cortina_test.c with the
# host cc: Cortina OAM (OUI 00:A1:02) of oamd
# (src/epon/oui/cortina.c). Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t epon_cortina_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c11 -Wall -Wextra -Werror -I "$ROOT/src/epon" -o "$BIN" \
	"$ROOT/test/epon_cortina_test.c" "$ROOT/src/epon/pdu.c" "$ROOT/src/epon/disc.c" \
	"$ROOT/src/epon/link.c" "$ROOT/src/epon/oui/ctc.c" "$ROOT/src/epon/oui/util.c" "$ROOT/src/epon/oui/cortina.c"
"$BIN"

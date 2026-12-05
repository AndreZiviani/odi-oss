#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# epon_dasan_test.sh -- compiles and runs epon_dasan_test.c with the
# host cc: Dasan OAM (OUI 00:D0:CB) of oamd (src/epon/oui/dasan.c).
# Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t epon_dasan_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c11 -Wall -Wextra -Werror -I "$ROOT/src/epon" -o "$BIN" \
	"$ROOT/test/epon_dasan_test.c" "$ROOT/src/epon/pdu.c" "$ROOT/src/epon/disc.c" \
	"$ROOT/src/epon/link.c" "$ROOT/src/epon/oui/util.c" "$ROOT/src/epon/oui/dasan.c"
"$BIN"

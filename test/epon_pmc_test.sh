#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# epon_pmc_test.sh -- compiles and runs epon_pmc_test.c with the
# host cc: PMC OAM (OUI 00:0C:D5) of oamd (src/epon/oui/pmc.c).
# Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t epon_pmc_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c11 -Wall -Wextra -Werror -I "$ROOT/src/epon" -o "$BIN" \
	"$ROOT/test/epon_pmc_test.c" "$ROOT/src/epon/pdu.c" "$ROOT/src/epon/disc.c" \
	"$ROOT/src/epon/link.c" "$ROOT/src/epon/oui/util.c" "$ROOT/src/epon/oui/pmc.c"
"$BIN"

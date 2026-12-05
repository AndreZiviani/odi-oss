#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# epon_tk_test.sh -- compiles and runs epon_tk_test.c with the host
# cc: the TK OAM of oamd (src/epon/oui/tk.c), held against every request of
# the TK table of test/epon_pairs.c.
# Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t epon_tk_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c11 -Wall -Wextra -Werror -I "$ROOT/src/epon" -o "$BIN" \
	"$ROOT/test/epon_tk_test.c" "$ROOT/src/epon/pdu.c" "$ROOT/src/epon/disc.c" \
	"$ROOT/src/epon/link.c" "$ROOT/test/epon_pairs.c" "$ROOT/src/epon/oui/util.c" \
	"$ROOT/src/epon/oui/tk.c"
"$BIN"

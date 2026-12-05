#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# epon_kt_test.sh -- compiles and runs epon_kt_test.c with the host
# cc: the KT OAM of oamd (src/epon/oui/kt.c), held against every request of
# the KT table of test/epon_pairs.c.
# Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t epon_kt_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c11 -Wall -Wextra -Werror -I "$ROOT/src/epon" -o "$BIN" \
	"$ROOT/test/epon_kt_test.c" "$ROOT/src/epon/pdu.c" "$ROOT/src/epon/disc.c" \
	"$ROOT/src/epon/link.c" "$ROOT/test/epon_pairs.c" "$ROOT/src/epon/oui/util.c" \
	"$ROOT/src/epon/oui/kt.c"
"$BIN"

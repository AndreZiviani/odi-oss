#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# epon_link_test.sh -- compiles and runs epon_link_test.c with the host cc:
# one logical link of oamd (src/epon/link.c) against a recording stand-in for
# the hardware: the registration tries, the answers to the OLT and what ends
# a registration. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t epon_link_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c11 -Wall -Wextra -Werror -I "$ROOT/src/epon" -o "$BIN" \
	"$ROOT/test/epon_link_test.c" "$ROOT/src/epon/pdu.c" "$ROOT/src/epon/disc.c" \
	"$ROOT/src/epon/link.c"
"$BIN"

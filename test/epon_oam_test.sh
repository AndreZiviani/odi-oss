#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# epon_oam_test.sh -- compiles and runs epon_oam_test.c with the host cc: the
# OAMPDU parse and build and the passive discovery state machine of oamd
# (src/epon/pdu.c, disc.c), which touch no syscall. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t epon_oam_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c11 -Wall -Wextra -Werror -I "$ROOT/src/epon" -o "$BIN" \
	"$ROOT/test/epon_oam_test.c" "$ROOT/src/epon/pdu.c" "$ROOT/src/epon/disc.c"
"$BIN"

#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# odi_switch_epon_platform_test.sh -- compiles and runs
# odi_switch_epon_platform_test.c: the switch settings of an EPON boot,
# with the host cc against the register mock. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t odi_switch_epon_platform_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c99 -Wall -Wextra -Werror -I "$ROOT/test" -o "$BIN" \
	"$ROOT/test/odi_switch_epon_platform_test.c"
"$BIN"

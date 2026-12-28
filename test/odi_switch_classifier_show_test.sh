#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# odi_switch_classifier_show_test.sh -- compiles and runs odi_switch_classifier_show_test.c with
# the host cc, against the same register mock as odi_switch_cmd_test.sh.
# Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t odi_switch_classifier_show_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c99 -Wall -Wextra -Werror -I "$ROOT/test" -o "$BIN" \
	"$ROOT/test/odi_switch_classifier_show_test.c"
# A list that outgrows the seq_file buffer reads the whole table once more.
grep -A3 '^static int odi_gpon_proc_classifier_open' "$ROOT/kernel/extra/drivers/net/ethernet/odi/odi_gpon.c" |
	tr -d '\n' | grep -q 'single_open_size(.*ODI_SWITCH_CLASSIFIER_SHOW_MAX' ||
	{ echo "FAIL: /proc/odi_gpon/classifier is not opened with a buffer for the whole list"; exit 1; }
"$BIN" "$ROOT/tools/regtrace/tables/modload.txt"

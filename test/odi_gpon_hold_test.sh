#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# odi_gpon_hold_test.sh -- compiles and runs odi_gpon_hold_test.c: the kept
# Emergency Stop (GPON_KEEP_DISABLE) in the GPON leaf, with the gponhold verb
# and the transition note cut out of odi_gpon.c. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
DIR=$(mktemp -d -t odi_gpon_hold_test.XXXXXX)
trap 'rm -rf "$DIR"' EXIT
for f in odi_gpon_note_transition odi_gpon_verb_hold; do
	awk -v name="$f" '$0 ~ "^static [a-z ]*" name "\\(" { on = 1 }
		on { print }
		on && $0 == "}" { exit }' \
		"$ROOT/kernel/extra/drivers/net/ethernet/odi/odi_gpon.c" > "$DIR/$f.inc"
	[ -s "$DIR/$f.inc" ] || { echo "odi_gpon_hold_test: $f not found in odi_gpon.c" >&2; exit 1; }
done
cc ${ODI_SAN_CFLAGS-} -std=c99 -Wall -Wextra -Werror -I "$ROOT/test" -I "$DIR" -o "$DIR/test" "$ROOT/test/odi_gpon_hold_test.c"
"$DIR/test"

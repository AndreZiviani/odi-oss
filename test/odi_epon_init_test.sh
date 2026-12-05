#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# odi_epon_init_test.sh -- compiles odi_epon_init_test.c, runs its unit
# checks, then replays the shipped epon_init.bin through the register mock
# and compares every write, table row, SoC write and wait, in order, with
# what the emulated trace of the stock EPON bring-up
# (test/fixtures/epon-stock-emu.txt) says, as test/epon_init_expect.py
# works it out from the trace. Twice: over a register file of zeros and
# over one of ones, so that a field record with a wrong mask shows either
# way. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
python3 "$ROOT/tools/regtrace/replayblob.py" build-tables
FIXTURE="$ROOT/test/fixtures/epon-stock-emu.txt"

BIN=$(mktemp -t odi_epon_init_test.XXXXXX)
OUT=$(mktemp -t odi_epon_init_test_out.XXXXXX)
GOT=$(mktemp -t odi_epon_init_test_got.XXXXXX)
WANT=$(mktemp -t odi_epon_init_test_want.XXXXXX)
trap 'rm -f "$BIN" "$OUT" "$GOT" "$WANT"' EXIT

cc ${ODI_SAN_CFLAGS-} -std=c99 -Wall -Wextra -Werror -I "$ROOT/test" -o "$BIN" "$ROOT/test/odi_epon_init_test.c"
"$BIN"

for fill in 0x00000000 0xffffffff; do
	"$BIN" dump "$fill" "$OUT"
	# Without the timestamp column.
	cut -d' ' -f2- "$OUT" > "$GOT"
	python3 "$ROOT/test/epon_init_expect.py" "$FIXTURE" "$fill" > "$WANT"
	if ! cmp -s "$WANT" "$GOT"; then
		diff "$WANT" "$GOT" | head -40
		echo "odi_epon_init_test: FAILED (fill $fill: the replay differs from the trace)"
		exit 1
	fi
	echo "odi_epon_init_test: fill $fill: $(wc -l < "$GOT") log lines match the trace"
done
echo "odi_epon_init_test: ok"

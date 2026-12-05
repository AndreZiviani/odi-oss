#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# mkeponinit_test.sh -- the committed EPON init table
# (tools/regtrace/tables/epon_init.txt) is what tools/regtrace/mkeponinit.py
# makes of the emulated trace (test/fixtures/epon-stock-emu.txt), compacted:
# a hand edit of either shows here. Also what the generator refuses: a trace
# with a record it has no rule for where it expects one. Part of
# `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
RB="$ROOT/tools/regtrace/replayblob.py"
GEN="$ROOT/tools/regtrace/mkeponinit.py"
FIXTURE="$ROOT/test/fixtures/epon-stock-emu.txt"
TABLE="$ROOT/tools/regtrace/tables/epon_init.txt"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fail=0
ok() { echo "ok    $1"; }
no() { echo "FAIL  $1"; fail=1; }

python3 "$GEN" "$FIXTURE" "$T/raw.bin"
python3 "$RB" compact "$T/raw.bin" "$T/compact.bin"
python3 "$RB" build "$TABLE" "$T/committed.bin"
if cmp -s "$T/compact.bin" "$T/committed.bin"; then
	ok "the committed table is the generator output, compacted"
else
	no "the committed table differs from the generator output"
	python3 "$RB" dump "$T/compact.bin" > "$T/a.txt"
	python3 "$RB" dump "$T/committed.bin" > "$T/b.txt"
	diff "$T/a.txt" "$T/b.txt" | head -20
fi

# Expanded again, the compact table holds the records the generator made.
python3 "$RB" expand "$T/committed.bin" "$T/expanded.bin"
if cmp -s "$T/expanded.bin" "$T/raw.bin"; then
	ok "expanded, it is the generator output record for record"
else
	no "the expanded table differs from the generator output"
fi

# The four phases, in order, and nothing the table must not hold.
python3 "$RB" dump "$T/committed.bin" > "$T/dump.txt"
phases=$(grep -v '^#' "$T/dump.txt" | cut -d' ' -f1 | uniq | tr '\n' ' ')
[ "$phases" = "modeset pins mac dp " ] && ok "four phases in replay order" || no "phases: $phases"
grep -q 'off=0x0001d00c' "$T/dump.txt" && no "the table unmasks an interrupt source" || ok "no interrupt source is unmasked"
grep -Eq 'SOC .*off=0xb800330[8c]' "$T/dump.txt" && no "the table drives the laser pin" || ok "the laser pin is left to the laser verb"
[ "$(grep -c '^pins ' "$T/dump.txt")" = 3 ] && ok "the pins phase is three records" || no "the pins phase"

# A trace the generator cannot stand behind is refused, not guessed at.
grep -v '^F 0x01d00c ' "$FIXTURE" > "$T/noirq.txt"
if python3 "$GEN" "$T/noirq.txt" "$T/x.bin" 2>"$T/err"; then
	no "a trace without the interrupt unmask was accepted"
else
	grep -q 'dropped' "$T/err" && ok "a trace without the interrupt unmask is refused" || no "refused, for another reason: $(cat "$T/err")"
fi
sed 's/^F 0x02311c 0x000003ff .*/F 0x02311c 0x000000ff 0x00000000/' "$FIXTURE" > "$T/nofc.txt"
if python3 "$GEN" "$T/nofc.txt" "$T/x.bin" 2>"$T/err"; then
	no "a trace without a flow control field was accepted"
else
	ok "a trace without a flow control field is refused"
fi
printf 'F 0x000000 0x1 0x1\n' > "$T/nophase.txt"
python3 "$GEN" "$T/nophase.txt" "$T/x.bin" 2>/dev/null && no "a record before the first phase was accepted" || ok "a record before the first phase is refused"

[ "$fail" = 0 ] && echo "mkeponinit_test: ok"
exit "$fail"

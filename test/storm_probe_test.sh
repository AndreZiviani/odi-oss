#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# storm_probe_test.sh -- runs tools/storm-control/storm-probe.sh against stub
# diag (a register file) and sleep: a run writes the limit and puts every
# register back, and so does one ended by SIGINT or SIGTERM in either window,
# which must also end there instead of going on to set the limit, and
# take the arping senders of the window with it. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SCRIPT=$ROOT/tools/storm-control/storm-probe.sh
W=$(mktemp -d -t storm_probe_test.XXXXXX)
trap 'rm -rf "$W"' EXIT
fail=0
ok() { echo "ok   $1"; }
bad() { echo "FAIL $1"; fail=1; }

mkdir -p "$W/bin"
cat > "$W/bin/diag" <<'STUB'
#!/bin/sh
S=$FAKE_STATE
while read -r a b c d; do
	case "$a $b" in
	"register get")
		# FAKE_NOREAD: reads of this address print no word.
		[ "$c" != "${FAKE_NOREAD:-}" ] || continue
		echo "$c $(cat "$S/reg_$(printf %08x $((c)))" 2> /dev/null || echo 0x00000000)" ;;
	"register set")
		echo "$c $d" >> "$S/log"
		# FAKE_STUCK: writes of this value to the enable word are lost.
		[ "$c $d" != "0x00017048 ${FAKE_STUCK:-}" ] || continue
		echo "$d" > "$S/reg_$(printf %08x $((c)))" ;;
	"mib dump") for p in 0 2 3; do echo "Port: $p"; done ;;
	esac
done
STUB
# Each window is one sleep: the one FAKE_STOP_AT counts to sends FAKE_SIG to
# the run, as Ctrl-C or a kill in that window does.
cat > "$W/bin/sleep" <<'STUB'
#!/bin/sh
n=$(( $(cat "$FAKE_STATE/naps") + 1 ))
echo "$n" > "$FAKE_STATE/naps"
[ "$n" = "${FAKE_STOP_AT:-0}" ] || exit 0
# With senders in the window, only once they all run.
i=0
while [ "$PORT" = 3 ] && [ "$i" -lt 500 ] &&
	[ "$(cat "$FAKE_STATE/arping" 2> /dev/null | wc -l)" -lt "$WORKERS" ]; do
	i=$((i + 1))
	command -p sleep 0.01
done
kill -s "$FAKE_SIG" "$PPID"
STUB
# The senders outlive any run here unless the run ends them.
cat > "$W/bin/arping" <<STUB
#!/bin/sh
echo \$\$ >> "\$FAKE_STATE/arping"
exec $(command -v sleep) 20
STUB
cat > "$W/bin/ip" <<'STUB'
#!/bin/sh
echo "5: br0    inet 192.0.2.1/24 scope global br0"
STUB
cat > "$W/bin/timeout" <<'STUB'
#!/bin/sh
shift
exec "$@"
STUB
chmod +x "$W/bin/"*
export PATH="$W/bin:$PATH" FAKE_STATE=$W/state OUT=$W/out PORT=0 WIN_S=1 WORKERS=3 FAKE_STOP_AT FAKE_SIG

EN=00017048 SEL=00017058 HI=00025074 LO=00025078
regv() { cat "$W/state/reg_$1"; }
run() {	# run STOP_AT SIGNAL: the exit status in rc
	rm -rf "$W/state" "$W/out"
	mkdir -p "$W/state"
	echo 0 > "$W/state/naps"
	echo 0x00000000 > "$W/state/reg_$EN"
	echo 0x00000000 > "$W/state/reg_$SEL"
	echo 0x0007ffff > "$W/state/reg_$HI"
	echo 0x00007ffe > "$W/state/reg_$LO"
	FAKE_STOP_AT=$1 FAKE_SIG=$2 rc=0
	sh "$SCRIPT" > "$W/run.log" 2>&1 || rc=$?
}
put_back() {
	[ "$(regv $EN)" = 0x00000000 ] && [ "$(regv $SEL)" = 0x00000000 ] &&
		[ "$(regv $HI)" = 0x0007ffff ] && [ "$(regv $LO)" = 0x00007ffe ] &&
		[ "$(tail -n 1 "$W/state/log")" = "0x00025084 0x00004000" ] &&
		[ ! -f "$W/out/state" ]
}
enables() { grep -c '^0x00017048 0x00000001$' "$W/state/log" || true; }

run 0 TERM
if [ "$rc" = 0 ] && [ "$(enables)" = 1 ]; then ok "a run sets the limit once"; else bad "a run: status $rc, enabled $(enables) times"; cat "$W/run.log"; fi
if put_back; then ok "and puts every register back"; else bad "a run left the switch changed"; fi

for sig in INT TERM; do
	run 1 "$sig"
	if [ "$rc" = 130 ] && [ "$(enables)" = 0 ]; then ok "SIG$sig before the limit ends the run, no limit set"
	else bad "SIG$sig in window a: status $rc, enabled $(enables) times"; fi
	if put_back; then ok "and every register is back"; else bad "SIG$sig in window a left the switch changed"; fi
	run 2 "$sig"
	if [ "$rc" = 130 ] && [ "$(enables)" = 1 ] && ! grep -q -- '---- done' "$W/run.log"; then ok "SIG$sig under the limit ends the run"
	else bad "SIG$sig in window b: status $rc, enabled $(enables) times"; fi
	if put_back; then ok "and every register is back"; else bad "SIG$sig in window b left the switch changed"; fi
done

# A register the run changes and cannot read: no start, nothing written.
export FAKE_NOREAD=0x00017058
run 0 TERM
if [ "$rc" = 1 ] && [ ! -f "$W/out/state" ] && [ ! -s "$W/state/log" ] && grep -q 'nothing written' "$W/run.log"; then ok "a run that cannot save the registers does not start"
else bad "an unreadable register: status $rc"; cat "$W/run.log"; fi
FAKE_NOREAD=''

# A restore the switch does not take keeps the state file, and says so; the
# restore command then finishes it.
export FAKE_STUCK=0x00000000
run 0 TERM
if [ "$rc" = 1 ] && [ -f "$W/out/state" ] && grep -q 'NOT restored' "$W/run.log" &&
	[ "$(grep -c 'restore, try' "$W/run.log")" = 3 ]; then ok "a failed restore keeps the state file and exits 1"
else bad "a failed restore: status $rc"; cat "$W/run.log"; fi
rc=0; sh "$SCRIPT" restore > "$W/run.log" 2>&1 || rc=$?
if [ "$rc" = 1 ] && [ -f "$W/out/state" ]; then ok "and so does a restore command that fails"; else bad "restore command: status $rc"; fi
FAKE_STUCK=''
rc=0; sh "$SCRIPT" restore > "$W/run.log" 2>&1 || rc=$?
if [ "$rc" = 0 ] && put_back; then ok "and the restore command puts every register back"; else bad "restore command after that: status $rc"; cat "$W/run.log"; fi

# The upstream direction, with senders in the background.
PORT=3
run 1 TERM
if [ "$rc" = 130 ] && put_back; then ok "port 3: SIGTERM ends the run and puts every register back"
else bad "port 3: status $rc after SIGTERM"; cat "$W/run.log"; fi
left=0
for p in $(cat "$W/state/arping" 2> /dev/null); do
	i=0
	while kill -0 "$p" 2> /dev/null && [ "$i" -lt 100 ]; do i=$((i + 1)); command -p sleep 0.02; done
	if kill -0 "$p" 2> /dev/null; then left=$((left + 1)); kill "$p"; fi
done
if [ "$(wc -l < "$W/state/arping")" -eq 3 ] && [ "$left" = 0 ]; then ok "and its senders are gone"; else bad "port 3: $left senders go on"; fi

[ "$fail" = 0 ] && echo "storm_probe_test: all ok"
exit "$fail"

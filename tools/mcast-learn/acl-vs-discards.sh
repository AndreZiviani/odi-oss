#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# acl-vs-discards.sh -- does an ACL counting rule on a port count the frames
# the switch goes on to discard (dot1dTpPortInDiscards), or only the frames
# it accepts? Runs ON THE STICK, under busybox ash, on an image whose kernel
# and diag have the group counters (diag mc-count):
#
#     nohup sh /var/tmp/acl-vs-discards.sh > /var/tmp/acl-vs-discards.log 2>&1 &
#
# Why: a way to learn the multicast VLAN from the stream would count the
# frames of an unbridged multicast GEM by VLAN with ACL rules on the PON
# ingress, and the stream is discarded by the switch. That only works if the
# ACL stage sees the frames that are discarded later.
#
# What it does, in one window (default 60 s), writing nothing but ACL rules:
#   1. installs ten count-only rules through diag mc-count: on the PON
#      ingress (slots 0 to 4) and on the UNI ingress (slots 5 to 9), five
#      each that between them match every frame once. In a slot order that
#      lets the specific rule win (of two rules that match one frame only
#      the lower entry counts): broadcast, 01/8 (IPv4 and 802.1 multicast),
#      33:33/16 (IPv6 multicast), then the two halves of the MAC space by
#      the top bit of the first octet, which take every remaining frame;
#   2. reads the MIB counters of ports 0 and 2 and the rules, waits, reads
#      them again, and once more a second later;
#   3. removes the rules and prints the deltas, then a verdict per port.
# The rules count and change the forwarding of no frame. Nothing else is
# touched: no flash, no config store, no register write, no service stopped,
# nothing sent. It refuses to run while igmpd runs (it would hold the
# group counters) or while an ACL probe is in.
#
# The window needs frames that are DISCARDED to say anything about the
# question. The script does not make any. On the ISP2 test stick the PON port normally
# discards nothing (dot1dTpPortInDiscards +0 in a baseline window), so
# expect "INCONCLUSIVE: no discards" unless the line or the host does
# produce some (the UNI port can: frames of the router that the switch
# drops for SA_MOVED, a few a minute on some lines). The counting itself,
# the rules against the MIB totals, is checked either way.
#
# Provoking discards: MODE=manvid (the way to ask for it) changes the one key
# VLAN_MANU_TAG_VID to a VID nobody uses, with the supported reload
# (apply.sh omci-live, no re-registration, the fibre stays in O5), so the
# downstream frames of the service VLAN match no rule any more and are
# dropped at the classifier catch-all, the stage of the unbridged multicast
# GEM. The line loses its services for the window. It needs the stick in
# manual VLAN mode (VLAN_CFG_TYPE 1 and VLAN_MANU_MODE 1) and refuses
# otherwise. The four VLAN keys are read first and written back after the
# window, also from the way out; the restore is verified (the keys read back
# equal, and omcli conn equals what it was, bounded wait). If the keys cannot
# be written back the script says so loudly and does NOT reboot (a reboot
# would keep the wrong VID); if the keys are right and the bridge rules are
# not back, it reboots the stick as the last resort.
# Other ways: GEN_ON and GEN_OFF, shell commands run once after the first
# reading and once after the window (GEN_OFF also from the way out if GEN_ON
# ran), each under timeout 30.
#
# Settings, from the environment:
#   OUT      where the snapshots and results go (default /var/tmp/acl-vs-discards)
#   WIN_S    the window in seconds (default 90)
#   MODE     manvid, see above (default: none)
#   GEN_VID  the VID MODE=manvid sets (default 3999; refused when the OLT
#            provisioned it or it is the current one)
#   GEN_ON GEN_OFF   see above
#   DEV PROC /dev/odi_sw and /proc
#
# POSIX sh; busybox timeout, mkfifo, pidof, awk.

PATH=${PATH:+$PATH:}/sbin:/usr/sbin:/bin:/usr/bin
export PATH
set -u
trap '' HUP

OUT=${OUT:-/var/tmp/acl-vs-discards}
DEV=${DEV:-/dev/odi_sw}
PROC=${PROC:-/proc}
WIN_S=${WIN_S:-90}
MODE=${MODE:-}
GEN_VID=${GEN_VID:-3999}
GEN_ON=${GEN_ON:-}
GEN_OFF=${GEN_OFF:-}

DIAG_S=10
POLL_TENTHS=50
FIFO=$OUT/ctl
RES=$OUT/results.txt
HOLDER=
GEN_RAN=0
OVERALL_S=$((WIN_S + 600))

exec 5>&1
say() { echo "acl-vs-discards: $*" >&5; }
die() { say "$*"; exit 1; }

diag1() { timeout "$DIAG_S" diag "$@" 4>&-; }
nap() {
	sleep "$1" 4>&- &
	wait $!
}

# ---- preconditions --------------------------------------------------------

mkdir -p "$OUT" || die "cannot create $OUT"
rm -f "$OUT"/*.mib "$OUT"/*.mcc "$OUT"/*.t "$RES" "$FIFO"
[ -c "$DEV" ] || die "no $DEV: not an odi-oss image"
command -v diag >/dev/null || die "no diag"
if pidof igmpd >/dev/null 2>&1; then
	die "igmpd is running: it holds the group counters; run this with IGMP_SNOOPING unset"
fi
diag1 mc-count show 0 > "$OUT/check.txt" 2>&1
grep -q '^slot=0 ' "$OUT/check.txt" ||
	die "this image has no group counters (diag mc-count show 0: $(cat "$OUT/check.txt"))"
grep -q ' empty$' "$OUT/check.txt" || die "a counter is already installed by another process"

# ---- the holder -------------------------------------------------------------
# The rules belong to the diag process that installed the first; it reads
# its commands from a FIFO and its exit, for any reason, removes them all.

start_holder() {
	mkfifo "$FIFO" || die "mkfifo $FIFO failed"
	timeout -s KILL "$OVERALL_S" diag < "$FIFO" > "$OUT/holder.out" 2>&1 &
	HOLDER=$!
	exec 4<>"$FIFO"
}

hold() { printf '%s\n' "$*" >&4; }

wait_slot() {
	t=0
	while [ "$t" -lt "$POLL_TENTHS" ]; do
		diag1 mc-count show "$1" > "$OUT/slot.txt" 2>&1
		if [ "${2:-}" = empty ]; then
			grep -q ' empty$' "$OUT/slot.txt" && return 0
		else
			grep -q ' port=' "$OUT/slot.txt" && return 0
		fi
		nap 0.1
		t=$((t + 1))
	done
	return 1
}

count() {
	hold "mc-count $*"
	wait_slot "$2" || {
		say "counter '$*' did not go in; the holder said: $(sed -n '$p' "$OUT/holder.out")"
		exit 1
	}
}

# ---- snapshots ---------------------------------------------------------------

# One diag process, one batch: the ten rules, the MIB of ports 0 and 2, the
# ten rules again. The rules read before the MIB are never above the MIB
# frames, the ones after are never below; the gap between them is the skew.
snap() {
	{
		printf 'mc-count show %s\n' 0 1 2 3 4 5 6 7 8 9
		printf 'mib dump counter port 0,2\n'
		printf 'mc-count show %s\n' 0 1 2 3 4 5 6 7 8 9
		printf 'exit\n'
	} | timeout "$DIAG_S" diag 4>&- > "$OUT/$1.mib" 2>&1
	grep '^slot=' "$OUT/$1.mib" | sed -n '1,10p' > "$OUT/$1.mcc"
	grep '^slot=' "$OUT/$1.mib" | sed -n '11,20p' > "$OUT/$1.mcp"
	awk '{ print int($1) }' "$PROC/uptime" > "$OUT/$1.t"
	{
		awk '$1 == "frames_delivered" { print "omci_delivered", $2 }' "$PROC/odi_omci"
		awk '$1 == "rx_pon" || $1 == "rx_pon_dropped" { print $1, $2 }' "$PROC/odi_nic"
	} > "$OUT/$1.prc" 2>/dev/null
}

# prc A B NAME: the delta of a /proc counter, or ?.
prcd() {
	a=$(awk -v n="$3" '$1 == n { print $2 }' "$OUT/$1.prc")
	b=$(awk -v n="$3" '$1 == n { print $2 }' "$OUT/$2.prc")
	if [ -n "$a" ] && [ -n "$b" ]; then echo $((b - a)); else echo '?'; fi
}

mib() {
	awk -v p="$2" -v n="$3" '/^Port:/ { cur = $2 } cur == p && $1 == n { print $3; exit }' \
		"$OUT/$1.mib"
}

# mibd A B PORT NAME: the delta, or ? when a reading is missing.
mibd() {
	a=$(mib "$1" "$3" "$4")
	b=$(mib "$2" "$3" "$4")
	if [ -n "$a" ] && [ -n "$b" ]; then echo $((b - a)); else echo '?'; fi
}

cv() {
	awk -v s="slot=$2" -v k="$3" '$1 == s {
		for (i = 2; i <= NF; i++) { split($i, kv, "="); if (kv[1] == k) { print kv[2]; exit } }
	}' "$OUT/$1.${4:-mcc}"
}

cnt() { v=$(cv "$1" "$2" counted "${3:-mcc}"); echo "${v:-?}"; }

secs() { echo $(($(cat "$OUT/$2.t") - $(cat "$OUT/$1.t"))); }

sum() {
	s=0
	for v in "$@"; do
		case $v in *[!0-9]*|'') echo '?'; return ;; esac
		s=$((s + v))
	done
	echo "$s"
}

# ---- provoking discards -------------------------------------------------------

KEYS="VLAN_CFG_TYPE VLAN_MANU_MODE VLAN_MANU_TAG_VID VLAN_MANU_TAG_PRI"
GEN_STATE=0	# 0 untouched, 1 the key may be changed (restore it)
FAILED=0

keys_now() {
	for k in $KEYS; do
		timeout 10 /etc/scripts/flash get "$k" 2>&1
	done
}

conn_now() {
	timeout 15 omcli conn 2>&1 | sed 's/rule_gen=[0-9]*//g'
}

reload() {
	timeout 40 /etc/scripts/apply.sh omci-live 20 >> "$OUT/apply.out" 2>&1
}

manvid_on() {
	keys_now > "$OUT/keys.before"
	conn_now > "$OUT/conn.before"
	grep -q '=' "$OUT/keys.before" || die "cannot read the VLAN keys"
	grep -q 'GET fail' "$OUT/keys.before" && die "a VLAN key is missing from the store: $(cat "$OUT/keys.before")"
	[ "$(sed -n 's/^VLAN_CFG_TYPE=//p' "$OUT/keys.before")" = 1 ] &&
		[ "$(sed -n 's/^VLAN_MANU_MODE=//p' "$OUT/keys.before")" = 1 ] ||
		die "not in manual VLAN mode (VLAN_CFG_TYPE and VLAN_MANU_MODE are not both 1): $(tr '\n' ' ' < "$OUT/keys.before")"
	cur=$(sed -n 's/^VLAN_MANU_TAG_VID=//p' "$OUT/keys.before")
	case $cur in ''|*[!0-9]*) die "VLAN_MANU_TAG_VID is not a number: $cur" ;; esac
	[ "$cur" != "$GEN_VID" ] || die "GEN_VID $GEN_VID is the current VID"
	timeout 15 omcli provision > "$OUT/provision.txt" 2>&1
	if grep -q "vid=$GEN_VID " "$OUT/provision.txt"; then die "GEN_VID $GEN_VID is a VLAN the OLT provisioned"; fi
	[ -s "$OUT/conn.before" ] || die "omcli conn printed nothing"
	sleep 2
	conn_now > "$OUT/conn.before2"
	cmp -s "$OUT/conn.before" "$OUT/conn.before2" ||
		die "omcli conn changes by itself between two reads, so the restore cannot be checked by comparing it; nothing was touched"
	GEN_STATE=1
	say "manvid: VLAN_MANU_TAG_VID $cur -> $GEN_VID, reloading (the line loses its services until the window ends)"
	timeout 10 /etc/scripts/flash set VLAN_MANU_TAG_VID "$GEN_VID" >> "$OUT/apply.out" 2>&1 || {
		say "manvid: flash set failed"
		return 1
	}
	reload || say "manvid: apply.sh omci-live reported a failure (see $OUT/apply.out); the window runs anyway"
	return 0
}

# manvid_off: the keys back, a reload, and a check of both. Safe to call twice.
manvid_off() {
	[ "$GEN_STATE" = 1 ] || return 0
	cur=$(sed -n 's/^VLAN_MANU_TAG_VID=//p' "$OUT/keys.before")
	n=0
	while [ "$n" -lt 3 ]; do
		timeout 10 /etc/scripts/flash set VLAN_MANU_TAG_VID "$cur" >> "$OUT/apply.out" 2>&1
		keys_now > "$OUT/keys.after"
		cmp -s "$OUT/keys.before" "$OUT/keys.after" && break
		n=$((n + 1))
		sleep 1
	done
	if ! cmp -s "$OUT/keys.before" "$OUT/keys.after"; then
		FAILED=1
		say "!!! RESTORE FAILED: the VLAN keys could not be written back. Not rebooting (it would keep the wrong VID)."
		say "!!! RUN BY HAND: /etc/scripts/flash set VLAN_MANU_TAG_VID $cur && /etc/scripts/apply.sh omci-live"
		say "!!! before: $(tr '\n' ' ' < "$OUT/keys.before") now: $(tr '\n' ' ' < "$OUT/keys.after")"
		return 1
	fi
	n=0
	ok=0
	while [ "$n" -lt 2 ] && [ "$ok" = 0 ]; do
		reload || say "manvid: apply.sh omci-live reported a failure on the restore (attempt $((n + 1)))"
		t=0
		while [ "$t" -lt 15 ]; do
			conn_now > "$OUT/conn.after"
			if cmp -s "$OUT/conn.before" "$OUT/conn.after"; then ok=1; break; fi
			sleep 2
			t=$((t + 1))
		done
		n=$((n + 1))
	done
	if [ "$ok" = 1 ]; then
		GEN_STATE=0
		say "manvid: restored and verified (keys equal, omcli conn equal to before)"
		return 0
	fi
	FAILED=1
	say "!!! RESTORE NOT VERIFIED: the keys are back but omcli conn differs from before (diff below). Rebooting the stick as the last resort."
	diff "$OUT/conn.before" "$OUT/conn.after" 2>&1 | head -20 | sed 's/^/!!! /' >&5
	GEN_STATE=0
	sync
	timeout 10 reboot
	sleep 60
	return 1
}

# ---- the way out --------------------------------------------------------------

cleanup() {
	trap '' INT TERM
	manvid_off
	if [ "$GEN_RAN" = 1 ] && [ -n "$GEN_OFF" ]; then
		timeout 30 sh -c "$GEN_OFF" 4>&- >> "$OUT/gen.out" 2>&1
		GEN_RAN=0
	fi
	if [ -n "$HOLDER" ]; then
		hold "mc-count delete all" 2>/dev/null
		hold "exit" 2>/dev/null
		exec 4>&-
		t=0
		while kill -0 "$HOLDER" 2>/dev/null && [ "$t" -lt "$POLL_TENTHS" ]; do
			sleep 0.1
			t=$((t + 1))
		done
		kill -9 "$HOLDER" 2>/dev/null
		HOLDER=
	fi
	rm -f "$FIFO"
	printf 'mc-count show %s\n' 0 1 2 3 4 5 6 7 8 9 | timeout "$DIAG_S" diag |
		grep '^slot=' > "$OUT/left.mcc"
	left=$(grep -vc ' empty$' "$OUT/left.mcc")
	[ "$(grep -c '^slot=' "$OUT/left.mcc")" = 10 ] || left="? (the slots could not be read)"
	say "restored: counters left ${left:-?}"
	[ -f "$RES" ] && echo "restored: counters left ${left:-?}" >> "$RES"
}
trap cleanup EXIT
trap 'exit 130' INT TERM

# ---- the window ------------------------------------------------------------------

start_holder

# Slot order is the priority: broadcast, 01/8, 33:33/16 first, then the two
# halves of the MAC space (first octet 00..7f, 80..ff), which take what the
# first three did not. Every frame is counted once on its ingress port.
# The first octet of broadcast and of 01:00:5e is in the upper half or the
# lower: the specific rules sit in lower slots and win.
count frames 0 pon mac 0xffff 0xffffffff 48
count frames 1 pon mac 0x0100 0 8
count frames 2 pon mac 0x3333 0 16
count frames 3 pon mac 0x0000 0 1
count frames 4 pon mac 0x8000 0 1
count frames 5 uni mac 0xffff 0xffffffff 48
count frames 6 uni mac 0x0100 0 8
count frames 7 uni mac 0x3333 0 16
count frames 8 uni mac 0x0000 0 1
count frames 9 uni mac 0x8000 0 1

say "window: $WIN_S s${MODE:+, MODE=$MODE}"
snap w.a
case $MODE in
'') ;;
manvid) manvid_on || exit 1 ;;
*) die "MODE must be empty or manvid" ;;
esac
if [ -n "$GEN_ON" ]; then
	GEN_RAN=1
	timeout 30 sh -c "$GEN_ON" 4>&- > "$OUT/gen.out" 2>&1
fi
nap "$WIN_S"
snap w.b
# Read again a second later with nothing changed: a counter that cleared on
# read, or a total that did not fold, would read low.
nap 1
snap w.c
manvid_off
if [ "$GEN_RAN" = 1 ] && [ -n "$GEN_OFF" ]; then
	timeout 30 sh -c "$GEN_OFF" 4>&- >> "$OUT/gen.out" 2>&1
	GEN_RAN=0
fi

# ---- the results -----------------------------------------------------------------

rl() { printf '  %-44s %10s\n' "$1" "$2"; }

# verdict PORT FIRSTSLOT NAME
verdict() {
	p=$1
	s0=$2
	acl=$(sum "$(cnt w.b "$s0")" "$(cnt w.b $((s0 + 1)))" "$(cnt w.b $((s0 + 2)))" \
		"$(cnt w.b $((s0 + 3)))" "$(cnt w.b $((s0 + 4)))")
	in=$(sum "$(mibd w.a w.b "$p" ifInUcastPkts)" "$(mibd w.a w.b "$p" ifInMulticastPkts)" \
		"$(mibd w.a w.b "$p" ifInBroadcastPkts)")
	dis=$(mibd w.a w.b "$p" dot1dTpPortInDiscards)
	case "$acl$in$dis" in *'?'*) echo "  $3: UNKNOWN (a reading is missing: acl=$acl in=$in discards=$dis)"; return ;; esac
	if [ "$in" -lt 20 ]; then
		echo "  $3: INCONCLUSIVE (the port received only $in frames; acl counted $acl)"
		return
	fi
	awk -v a="$acl" -v i="$in" -v d="$dis" -v n="$3" 'function ab(x) { return x < 0 ? -x : x }
	function near(x, y,   t) { t = y / 20; if (t < 3) t = 3; return ab(x - y) <= t }
	BEGIN {
		acc = i - d
		if (d < 10)
			printf "  %s: INCONCLUSIVE for the question (no discards: %d of %d frames); counting alone: %s (acl %d, MIB in %d)\n",
				n, d, i, near(a, i) ? "PASS" : "MISMATCH", a, i
		else if (d < i / 5)
			printf "  %s: WEAK (discards %d are under a fifth of %d frames, the two readings are too close); acl %d, MIB in %d, accepted %d\n",
				n, d, i, a, i, acc
		else if (near(a, i) && !near(a, acc))
			printf "  %s: ACL SEES DISCARDED FRAMES (acl %d = MIB in %d, not in minus discards %d): a learn mode is buildable\n",
				n, a, i, acc
		else if (near(a, acc) && !near(a, i))
			printf "  %s: ACL DOES NOT SEE DISCARDED FRAMES (acl %d = in minus discards %d, MIB in %d): not buildable on this stage\n",
				n, a, acc, i
		else
			printf "  %s: UNCLEAR (acl %d, MIB in %d, discards %d, accepted %d)\n", n, a, i, d, acc
	}'
}

results() {
	echo "---- acl-vs-discards results, $(cat /etc/odi-build 2>/dev/null || echo '?'), window $(secs w.a w.b) s ----"
	for pp in 2:0:PON 0:5:UNI; do
		p=${pp%%:*}
		rest=${pp#*:}
		s0=${rest%%:*}
		nm=${rest#*:}
		echo "$nm ingress (MIB port $p), frames in the window:"
		rl "ACL broadcast" "$(cnt w.b "$s0")"
		rl "ACL 01/8 (IPv4 and 802.1 multicast)" "$(cnt w.b $((s0 + 1)))"
		rl "ACL 33:33/16 (IPv6 multicast)" "$(cnt w.b $((s0 + 2)))"
		rl "ACL rest, first octet 00..7f" "$(cnt w.b $((s0 + 3)))"
		rl "ACL rest, first octet 80..ff" "$(cnt w.b $((s0 + 4)))"
		rl "ACL total" "$(sum "$(cnt w.b "$s0")" "$(cnt w.b $((s0 + 1)))" "$(cnt w.b $((s0 + 2)))" "$(cnt w.b $((s0 + 3)))" "$(cnt w.b $((s0 + 4)))")"
		rl "ACL total, read after the MIB in the batch" "$(sum "$(cnt w.b "$s0" mcp)" "$(cnt w.b $((s0 + 1)) mcp)" "$(cnt w.b $((s0 + 2)) mcp)" "$(cnt w.b $((s0 + 3)) mcp)" "$(cnt w.b $((s0 + 4)) mcp)")"
		rl "ACL total at the start, before / after the MIB" "$(sum "$(cnt w.a "$s0")" "$(cnt w.a $((s0 + 1)))" "$(cnt w.a $((s0 + 2)))" "$(cnt w.a $((s0 + 3)))" "$(cnt w.a $((s0 + 4)))") / $(sum "$(cnt w.a "$s0" mcp)" "$(cnt w.a $((s0 + 1)) mcp)" "$(cnt w.a $((s0 + 2)) mcp)" "$(cnt w.a $((s0 + 3)) mcp)" "$(cnt w.a $((s0 + 4)) mcp)")"
		rl "read again 1 s later, total" "$(sum "$(cnt w.c "$s0")" "$(cnt w.c $((s0 + 1)))" "$(cnt w.c $((s0 + 2)))" "$(cnt w.c $((s0 + 3)))" "$(cnt w.c $((s0 + 4)))")"
		rl "MIB ifInUcastPkts" "$(mibd w.a w.b "$p" ifInUcastPkts)"
		rl "MIB ifInMulticastPkts" "$(mibd w.a w.b "$p" ifInMulticastPkts)"
		rl "MIB ifInBroadcastPkts" "$(mibd w.a w.b "$p" ifInBroadcastPkts)"
		rl "MIB dot1dTpPortInDiscards" "$(mibd w.a w.b "$p" dot1dTpPortInDiscards)"
		rl "MIB etherStatsDropEvents" "$(mibd w.a w.b "$p" etherStatsDropEvents)"
	done
	echo "frames the CPU took from the PON in the window (OMCI):"
	rl "/proc/odi_omci frames_delivered" "$(prcd w.a w.b omci_delivered)"
	rl "/proc/odi_nic rx_pon" "$(prcd w.a w.b rx_pon)"
	rl "/proc/odi_nic rx_pon_dropped" "$(prcd w.a w.b rx_pon_dropped)"
	echo "every MIB counter of ports 0 and 2 that moved in the window (name, port, delta):"
	awk 'FNR == NR { if ($1 == "Port:") pa = $2; else if ($2 == ":" ) a[pa " " $1] = $3; next }
	     $1 == "Port:" { pb = $2; next }
	     $2 == ":" { k = pb " " $1; if (k in a && $3 != a[k]) printf "  %-40s port %s %12d\n", $1, pb, $3 - a[k] }' \
		"$OUT/w.a.mib" "$OUT/w.b.mib"
	echo "verdicts:"
	verdict 2 0 PON
	verdict 0 5 UNI
	pa=$(sum "$(cnt w.b 0)" "$(cnt w.b 1)" "$(cnt w.b 2)" "$(cnt w.b 3)" "$(cnt w.b 4)")
	pi=$(sum "$(mibd w.a w.b 2 ifInUcastPkts)" "$(mibd w.a w.b 2 ifInMulticastPkts)" "$(mibd w.a w.b 2 ifInBroadcastPkts)")
	echo "  PON: ACL total minus MIB in = $(awk -v a="$pa" -v i="$pi" 'BEGIN { if (a ~ /^[0-9]+$/ && i ~ /^[0-9]+$/) print a - i; else print "?" }'); OMCI frames delivered to omcid $(prcd w.a w.b omci_delivered)"
	echo "  restore of the VLAN keys (MODE=manvid): $([ "$FAILED" = 0 ] && echo 'OK or not used' || echo 'FAILED, see the !!! lines')"
	echo "  A VERDICT FOR THE LEARN MODE needs PON discards: INCONCLUSIVE means nothing was discarded in the window."
}

results | tee "$RES"

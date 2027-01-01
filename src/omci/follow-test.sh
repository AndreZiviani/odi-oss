#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# A class 171 table that takes untagged frames (adding VLAN 101) and frames
# tagged 101 (left as they are), odi-oss #738: coming down, the tag comes off
# or stays as the router does (respond/follow.c, docs/SWITCH.md, "When the
# table does not say who tags"). The counts of the switch come from a file (omcid
# -e), lines "<vlan> <count>" with 0 for frames with no tag; the link and the
# clock too (-l, -t).
#
# Run from src/omci, inside the toolchain image (make test-omci-follow):
#   docker run --rm -v "$PWD/../..":/src -w /src/src/omci "$(../../toolchain/image.sh diag)" \
#          sh follow-test.sh
set -u
Q=qemu-mips-static
FIX=../../test/fixtures
fail=0
. ./testlib.sh

check() {
	if [ "$2" = "$3" ]; then
		echo "ok    $1"
	else
		echo "FAIL  $1"
		echo "--- expected"; printf '%s\n' "$3"
		echo "--- got";      printf '%s\n' "$2"
		fail=$((fail + 1))
	fi
}

CAPS=020000ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00000000000000010000000300000002ffffffff000000000000001000000040000000800000000800000000000000100000000f00000440
D=/tmp/omci-follow
rm -rf "$D"
mkdir -p "$D" /var/config /var/run
rm -f /var/config/lastgood_hs.xml /var/config/odi.conf /var/run/omcid-mib.snap \
      /var/run/omcid-resume-decision
# The isp2 store on the OLT rules (VLAN_CFG_TYPE 0).
sed -e 's/"VLAN_CFG_TYPE" Value="1"/"VLAN_CFG_TYPE" Value="0"/' \
    -e 's/"VLAN_MANU_MODE" Value="1"/"VLAN_MANU_MODE" Value="0"/' \
    "$FIX/omci-store-isp2.xml" > /var/config/lastgood.xml
printf 'alloc_ids 1 348\n' > "$D/gpon"

tid=40960
frame() { # <cmd-byte> <class4> <inst4> <contents-hex>
	tid=$((tid + 1))
	printf '%04x%s0a%s%s%s' "$tid" "$1" "$2" "$3" "$4" |
		awk '{ printf "%s", $0; for (i = length($0); i < 86; i++) printf "0"; print "2800000000" }'
}
set171() { frame 48 00ab "$1" "0400$2"; }

DEF1=f8000000e8000000c00f8000000f8000
DEF2=e8000000e8000000c00f8000000f8000
UNT=f8000000f8000000000f80000002032c      # untagged: VLAN 101 priority 2 added
SECOND=f800000088000000000f000000080328   # any single tag: a second one, 101
OWN=f800000080328000400f000000080328      # VLAN 101, any priority: left as it is
GONE=ffffffffffffffff                     # the treatment that deletes a row

# The isp2 session with these rows on instance 1, DsMode $DSM, and a split
# mapper when $SPLIT is set: priorities 4 to 7 on GEM port 1000. $C84 is a class
# 84 filter for the bridge port.
session() {
	grep -v '^#' "$FIX/omci-session-isp2.txt" |
		awk 'substr($0, 7, 6) == "0a00ab" { next } { print }'
	frame 44 00ab 0001 "020101"
	frame 48 00ab 0001 "380081008100${DSM:-00}"
	for e in "$@"; do set171 0001 "$e"; done
	frame 44 00ab 0002 "0a0601"
	frame 48 00ab 0002 "3800810081000000"
	set171 0002 "$DEF1"
	set171 0002 "$DEF2"
	if [ -n "${SPLIT:-}" ]; then
		frame 44 010c 0003 "03e8800003800700000008"
		frame 44 010a 1003 "00030510020000000200"
		frame 48 0082 1002 "${MAP:-07801003100310031003}"
	fi
	if [ -n "${C84:-}" ]; then frame 44 0054 1002 "$C84"; fi
}

# up <name> [option...]: omcid with the driver calls logged and answered ok.
up() {
	log=$D/$1.log
	shift
	: > "$log"
	$Q respond/build/omcid-drvtrace ${APPLY--a} -d -c "$CAPS" -g "$D/gpon" "$@" > "$log" 2>&1 &
	pid=$!
	omcid_up "$log"
}
send() { # <frame-file>
	$Q cli/build/omcli --inject-file "$1" > /dev/null 2>&1
	settled "$log"
}
counts() { # <tagged 101> <untagged>
	printf '101 %s\n0 %s\n' "$1" "$2" > "$D/counts.new"
	mv "$D/counts.new" "$D/counts"
}
clock() { echo "$1" > "$D/clock.new"; mv "$D/clock.new" "$D/clock"; }
follow() { $Q cli/build/omcli services 2>&1 | grep '^follow'; }
# What takes VLAN 101 coming down: GEM port, action, router side, priority.
down() {
	$Q cli/build/omcli services 2>&1 |
		sed -n 's/.* dir=2 .* ds_gem=\([0-9]*\) .* inner_action=\([a-z]*\) .* wan_inner=\([a-z0-9]*\) .* pon_inner=101 .* ds_pri=\([a-z0-9]*\) .*/\1 \2 \3 \4/p' | sort
}
# router <tagged|untagged> <what>: omcid says so within 5 s.
router() {
	_r_i=0
	while [ "$_r_i" -lt 50 ]; do
		case $(follow) in *"router=$1 "*) echo "ok    $2"; return 0;; esac
		sleep 0.1
		_r_i=$((_r_i + 1))
	done
	echo "FAIL  $2: $(follow)"
	fail=$((fail + 1))
}
# stays <tagged|untagged> <what>: and still so after three looks at the counts.
stays() {
	sleep 3.3
	check "$2" "$(follow)" "follow vid=101 router=$1 counting=1"
}
OFF="657 pop none any"
ON="657 rewrite 101 any"

# ---- the table of #738, one life of omcid -----------------------------------

session "$UNT" "$SECOND" "$OWN" "$DEF2" "$DEF1" > "$D/s738"
counts 7 90
clock 1000
echo 1 > "$D/link"
up live -e "$D/counts" -l "$D/link" -t "$D/clock"
send "$D/s738"
router untagged "nothing seen yet: the router is taken to send untagged frames"
check "down, VLAN 101 loses its tag at every priority, in one rule" "$(down)" "$OFF"
stays untagged "what the counters held before does not count"
counts 7 95
stays untagged "untagged frames change nothing"
check "and nothing was sent to the switch for it" "$(rebuilt "$log")" "$(grep -c 'bridge connections sent' "$log")"
n=$(rebuilt "$log")

counts 8 96
router tagged "one frame tagged 101: the router tags"
check "down, VLAN 101 keeps its tag at every priority, 2 included" "$(down)" "$ON"
check "one rebuild" "$(rebuilt "$log")" "$((n + 1))"
check "which sent that rule and left every other alone" \
	"$(grep 'bridge connections sent' "$log" | tail -1 | sed 's/.*connections sent: \([0-9]*\), .*withdrawn: \([0-9]*\)$/\1 \2/')" "1 0"
check "said once, in words" \
	"$(grep -c 'ext vlan: VLAN 101: the router sends it tagged: the tag stays on downstream$' "$log")" "1"

counts 8 200
stays tagged "a tagged router that sends an untagged frame: no change"
clock 1299
counts 8 300
stays tagged "nor for just under five minutes of them"
clock 1300
router untagged "five minutes of untagged frames and no tagged one: the tag comes off again"
check "down as at the start" "$(down)" "$OFF"

counts 9 300
router tagged "the next tagged frame: it stays on"
clock 9000
stays tagged "a router that sends nothing at all is not a router that sends untagged frames"
counts 10 300
sleep 2.2
counts 10 301
clock 9599
stays tagged "after one wrong guess the wait is twice as long"
clock 9600
router untagged "and ends"

counts 11 301
router tagged "tagged again"
echo 0 > "$D/link"
router untagged "the link to the router goes down: as at the start"
echo 1 > "$D/link"
stays untagged "and up: until a tagged frame comes"
counts 12 301
router tagged "which is seen at once"
counts 12 302
clock 9899
stays tagged "the wait is the first one again: not over"
clock 9900
router untagged "and over after five minutes"
counts 13 302
router tagged "tagged, for what follows"

# A change of the OLT elsewhere rebuilds the rules: the answer stays.
set171 0001 "$DEF1" > "$D/more"
send "$D/more"
check "the OLT sends a row again and the rules are rebuilt: VLAN 101 keeps its tag" "$(down)" "$ON"
check "and is said to be followed still" "$(follow)" "follow vid=101 router=tagged counting=1"

# ---- respawn ----------------------------------------------------------------

kill -9 "$pid" 2> /dev/null
wait "$pid" 2> /dev/null
counts 0 0
up resumed -s 5 -e "$D/counts" -l "$D/link" -t "$D/clock"
check "respawned: resumed" "$(grep -c 'resume: onu state 5, snapshot loaded' "$log")" "1"
router tagged "and the router still tags"
stays tagged "with the counters in again from nothing"
check "the rules as they were" "$(down)" "$ON"
check "with no driver call for them" "$(grep -c '^drv ' "$log")" "0"
echo 0 > "$D/link"
router untagged "it goes on following: link down"
check "down, the tag comes off" "$(down)" "$OFF"
check "and here too the other rules were left alone" \
	"$(grep 'bridge connections sent' "$log" | tail -1 | sed 's/.*connections sent: \([0-9]*\), .*withdrawn: \([0-9]*\)$/\1 \2/')" "1 0"
echo 1 > "$D/link"
counts 1 0
router tagged "tagged once more"

# Without the row that leaves VLAN 101 alone the table is refused, and there is
# nothing to follow.
set171 0001 "f800000080328000$GONE" > "$D/gone"
send "$D/gone"
check "the row for VLAN 101 deleted: nothing is followed" "$(follow)" ""
set171 0001 "$OWN" > "$D/back"
send "$D/back"
router untagged "and back: from the start"
omcid_stop "$pid"

# ---- no counters ------------------------------------------------------------

rm -f /var/run/omcid-mib.snap
clock 1000
up nocount -t "$D/clock"
send "$D/s738"
check "no /dev/odi_sw: the tag comes off at every priority" "$(down)" "$OFF"
check "and it is said that nothing counts" "$(follow)" "follow vid=101 router=untagged counting=0"
for t in 1060 1120 1180; do clock "$t"; sleep 1.2; done
check "once, however often it is tried" "$(grep -c 'does not count tagged frames' "$log")" "1"
omcid_stop "$pid"

# A dry run leaves the counters of the switch alone too: it does not ask for them.
rm -f /var/run/omcid-mib.snap
APPLY=
up dry -t "$D/clock"
send "$D/s738"
sleep 2.4
check "a dry run follows nothing in the switch" \
	"$(follow) $(grep -c 'does not count tagged frames' "$log")" "follow vid=101 router=untagged counting=0 0"
omcid_stop "$pid"
unset APPLY

# The counters fail later on, with a router that tags: the tag stays on.
rm -f /var/run/omcid-mib.snap
counts 0 0
clock 1000
up lost -e "$D/counts" -t "$D/clock"
send "$D/s738"
router untagged "counting"
sleep 1.2
counts 1 0
router tagged "tagged"
rm "$D/counts"
sleep 2.4
check "the counters go: the last answer stays" "$(follow)" "follow vid=101 router=tagged counting=0"
check "down, the tag stays on" "$(down)" "$ON"
counts 1 0
clock 1060
stays tagged "they come back: followed again"
counts 1 5
clock 1360
router untagged "and a router that stopped tagging is seen"
omcid_stop "$pid"

# ---- which tables are followed ----------------------------------------------

# shape <name> <expected follow line, or none> <expected rules down> <row>...
shape() {
	_s_n=$1 _s_f=$2 _s_d=$3
	shift 3
	rm -f /var/run/omcid-mib.snap
	session "$@" > "$D/s-$_s_n"
	up "$_s_n" -e "$D/counts"
	send "$D/s-$_s_n"
	check "$_s_n: followed" "$(follow | sed 's/ counting.*//')" "$_s_f"
	check "$_s_n: down" "$(down)" "$_s_d"
	if [ -n "${TAGGED:-}" ]; then
		sleep 1.2
		counts $((TAGGED)) 0
		router tagged "$_s_n: the router tags"
		check "$_s_n: down, tagged" "$(down)" "$TAGGED_DOWN"
	fi
	omcid_stop "$pid"
}
Y="follow vid=101 router=untagged"
counts 0 0
PT=f800000000000000400f800000020328       # priority-tagged 0: VLAN 101, priority 2
OWNP5=f800000050328000000f8000000f8000    # VLAN 101 priority 5: passed as it is
V5P2=f800000080028000400f80000002032c     # VLAN 5: to 101, priority 2
PRI5=f800000058000000000f8000000f8000     # priority 5 of every VLAN: passed as it is
EAP=f8000000f8000005000f80000002032c      # untagged EAPOL: VLAN 101 priority 2 added

TAGGED=100 TAGGED_DOWN=$ON
shape plain "$Y" "$OFF" "$UNT" "$OWN" "$DEF1" "$DEF2"
counts 0 0
shape prio "$Y" "$OFF" "$UNT" "$OWN" "$PT" "$OWNP5" "$DEF1" "$DEF2"
counts 0 0
# Two GEM ports: one rule on each, for every priority.
SPLIT=1 TAGGED_DOWN="1000 rewrite 101 any
657 rewrite 101 any"
shape eapol2 "$Y" "1000 pop none any
657 pop none any" "$EAP" "$UNT" "$OWN" "$DEF1" "$DEF2"
counts 0 0
shape split "$Y" "1000 pop none any
657 pop none any" "$UNT" "$OWN" "$DEF1" "$DEF2"
SPLIT='' TAGGED=''
counts 0 0

# Not followed, and built as before.
shape addonly "" "657 pop none 2
657 rewrite 5 2
657 rewrite 5 any" "$UNT" "$V5P2" "$DEF1" "$DEF2"
shape pass5only "" "657 pass 101 5
657 pass 101 any
657 pop none 2" "$UNT" "$OWNP5" "$DEF1" "$DEF2"
# Untagged EAPOL gets the VLAN, and the data is the tagged frames: EAPOL
# replies lose the tag at the priority of the row, the data keeps it.
shape eapol "" "657 pop none 2
657 rewrite 101 any" "$EAP" "$OWN" "$DEF1" "$DEF2"
shape another "" "657 pop none 2
657 rewrite 101 any
657 rewrite 5 2" "$UNT" "$OWN" "$V5P2" "$DEF1" "$DEF2"
shape onepri "" "657 pop none 2
657 rewrite 101 any" "$UNT" "$OWN" "$PRI5" "$DEF1" "$DEF2"
DSM=03
shape dsmode3 "" "657 pop none any
657 rewrite 101 any" "$UNT" "$OWN" "$DEF1" "$DEF2"
DSM=

# A class 84 filter that goes by the priority: for VLAN 101 at 2, for priority
# 2 of any VLAN, and by the VID where priority 4 alone has a GEM port.
TAGOK=f8000000e8000000000f8000000f8000    # other tagged frames pass
C84=4065$(printf '%044d' 0)0b01
shape c84tci "" "657 pop none 2
657 rewrite 101 any" "$UNT" "$OWN" "$DEF1" "$DEF2"
C84=4000$(printf '%044d' 0)0701
shape c84pri "" "657 pop none 2
657 rewrite 101 any" "$UNT" "$OWN" "$DEF1" "$DEF2"
C84=0065$(printf '%044d' 0)1001
shape c84vid "$Y" "$OFF" "$UNT" "$OWN" "$DEF1" "$DEF2"
SPLIT=1 MAP=04001003
shape c84split "" "1000 rewrite 101 4
657 pop none 2
657 rewrite 101 0
657 rewrite 101 1
657 rewrite 101 2
657 rewrite 101 3
657 rewrite 101 5
657 rewrite 101 6
657 rewrite 101 7" "$UNT" "$OWN" "$TAGOK" "$DEF2"
SPLIT='' C84='' MAP=''

# Five such VLANs: four are followed, the last is built by the priority.
rm -f /var/run/omcid-mib.snap
session "$UNT" "$OWN" \
	f8000000f8000001000f800000020334 f800000080330000400f000000080330 \
	f8000000f8000002000f80000002033c f800000080338000400f000000080338 \
	f8000000f8000003000f800000020344 f800000080340000400f000000080340 \
	f8000000f8000004000f80000002034c f800000080348000400f000000080348 \
	"$DEF1" "$DEF2" > "$D/s-five"
up five -e "$D/counts"
send "$D/s-five"
check "five VLANs: four are followed" "$(follow | wc -l | tr -d ' ')" "4"
check "five VLANs: one rule down for each of those, two for the other" \
	"$($Q cli/build/omcli services 2>&1 | sed -n 's/.* dir=2 .* pon_inner=\(10[1-5]\) .*/\1/p' | sort | uniq -c | awk '{ print $1 }' | sort | tr '\n' ' ')" "1 1 1 1 2 "
omcid_stop "$pid"

[ "$fail" -eq 0 ] && echo "follow-test.sh: all checks passed" || echo "follow-test.sh: $fail check(s) failed"
suite_exit

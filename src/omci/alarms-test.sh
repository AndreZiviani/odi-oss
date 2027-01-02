#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# Alarms and attribute value changes (respond/alarm.c): what omcid sends the
# OLT on its own, and Get All Alarms / Get All Alarms Next.
#
# omcid-drvtrace runs with -a, so the driver calls (command 11, the signal
# thresholds) are in the log; its DDM stub reads /tmp/omcid-ddm ("<rx> <tx>"
# in 0.1 uW) when it exists. The PON state and the link come in through -g
# and -l, as in live-test.sh. With no line side an autonomous message is
# printed as "=> <frame>" (a reply as "-> ").
#
# The ANI-G alarms made from the DDM (powers, bias current) are raised after
# 3 s and cleared after 300 s (respond/alarm.c); omcid-drvtrace is built with
# 2 s to clear. test/alarm_hold_test.c has the shipped times, second by second.
#
# Run from src/omci, inside the toolchain image (make test-omci-alarms):
#   docker run --rm -v "$PWD/../..":/src -w /src/src/omci "$(../../toolchain/image.sh diag)" \
#          sh alarms-test.sh
set -u
Q=qemu-mips-static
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

# frame <tci> <type> <class> <inst> <contents hex>, contents zero-padded.
frame() {
	_c=$5
	while [ "${#_c}" -lt 64 ]; do _c="${_c}0"; done
	printf '%s%s0a%s%s%s0000002800000000' "$1" "$2" "$3" "$4" "$_c"
}
send() {   # send <tci> <type> <class> <inst> <contents>
	inject_wait "$log" "$(frame "$1" "$2" "$3" "$4" "$5")"
}
answer() {  # the contents of the last answer to a tci
	grep -- "^-> $1" "$log" | tail -1 | cut -c20-83
}
gpon() {    # gpon <state>
	printf 'state %s (O%s)\nonu_id 1\nsn 4f44495400000001\nalloc_ids 0\n' \
		"$1" "$1" > /tmp/alarms-gpon
}
Z27=000000000000000000000000000000000000000000000000000000
Z30=000000000000000000000000000000000000000000000000000000000000
# alarm <class> <inst> <first bitmap byte> <seq>: the notification, as printed
alarm() { printf '=> 0000100a%s%s%s' "$1" "$2" "${3:-}"; [ -n "${4:-}" ] && printf '%s%s' "$Z30" "$4"; return 0; }
# avc <class> <inst> <mask> <value>
avc() { printf '=> 0000110a%s%s%s%s' "${1:-}" "${2:-}" "${3:-}" "${4:-}"; }
count() { grep -c -- "^$1" "$log"; }

CAPS=020000ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00000000000000010000000300000002ffffffff000000000000001000000040000000800000000800000000000000100000000f00000440

mkdir -p /var/config /var/run /var/log
rm -f /var/config/odi.conf /var/config/lastgood.xml /var/config/lastgood_hs.xml \
      /var/config/omci-identity.on /var/run/omcid-mib.snap /var/run/omcid-resume-decision \
      /tmp/omcid-ddm
gpon 5
printf '1\n' > /tmp/alarms-link

log=/tmp/omcid-alarms.log
: > "$log"
$Q respond/build/omcid-drvtrace -a -d -c "$CAPS" -g /tmp/alarms-gpon -l /tmp/alarms-link > "$log" 2>&1 &
pid=$!
omcid_up "$log"
sleep 3
check "nothing is sent while nothing changes" "$(count '=> ')" "0"

# The host link goes: the PPTP port's operational state (attribute 6, mask
# 0400) becomes disabled, and LAN-LOS (alarm 0, the top bit) is declared,
# alarm sequence number 1.
printf '0\n' > /tmp/alarms-link
need "$log" "^$(alarm 000b 0101 80 01)" 10
check "link down: the AVC of the operational state, disabled" \
      "$(count "$(avc 000b 0101 0400 01)")" "1"
check "link down: LAN-LOS declared, sequence number 1" \
      "$(count "$(alarm 000b 0101 80 01)")" "1"

# Get All Alarms: one entity; Next 0 is it; Next 1 is past the end.
send 0101 4b 0002 0000 ""
check "Get All Alarms counts the entity with an alarm" \
      "$(answer 0101 | cut -c1-4)" "0001"
send 0102 4c 0002 0000 "0000"
check "Get All Alarms Next 0: the PPTP port and its bitmap" \
      "$(answer 0102)" "000b010180$Z27"
send 0103 4c 0002 0000 "0001"
check "Get All Alarms Next past the end is a parameter error" \
      "$(answer 0103 | cut -c1-2)" "03"

# The alarm retrieval mode (G.988 A.1.4.2), contents byte 1: 1 leaves out
# what is under ARC. ARC on the PPTP port (attributes 12 and 13, mask 0018).
send 0104 48 000b 0101 "001801ff"
send 0105 4b 0002 0000 "01"
check "mode 1 leaves out the entity under ARC" "$(answer 0105 | cut -c1-4)" "0000"
send 0106 4b 0002 0000 "00"
check "mode 0 counts it whatever its ARC" "$(answer 0106 | cut -c1-4)" "0001"
n=$(count '=> ')
send 0109 48 000b 0101 "00180000"
sleep 2
check "ARC off: an alarm the OLT has read is not sent again" "$(count '=> ')" "$n"

# A reload that changes nothing (apply.sh omci with the store as it was)
# leaves the alarms as they stand: LAN-LOS is not declared again. It was,
# with each reload, since every one rebuilt the autonomous entities and
# their alarm state with them.
n=$(count '=> ')
before=$(sed -n 's/^id=//p' /var/run/omcid-reload 2>/dev/null)
kill -HUP "$pid"
i=0
while [ "$i" -lt 50 ]; do
	id=$(sed -n 's/^id=//p' /var/run/omcid-reload 2>/dev/null)
	[ -n "$id" ] && [ "$id" != "$before" ] &&
		grep -q '^state=done$' /var/run/omcid-reload && break
	sleep 0.2
	i=$((i + 1))
done
check "the reload ran, and changed nothing" \
      "$(sed -n 's/^changed=//p' /var/run/omcid-reload)" "none"
sleep 3
check "a reload that changes nothing declares no standing alarm again" "$(count '=> ')" "$n"

# The link comes back: enabled, LAN-LOS cleared. Get All Alarms reset the
# sequence number, so this one is 1 again.
printf '1\n' > /tmp/alarms-link
need "$log" "^$(alarm 000b 0101 00 01)" 10
check "link up: the AVC of the operational state, enabled" \
      "$(count "$(avc 000b 0101 0400 00)")" "1"
check "link up: LAN-LOS cleared, the sequence restarted by Get All Alarms" \
      "$(count "$(alarm 000b 0101 00 01)")" "1"

# Received power 0.5 uW (-33 dBm), under the default low threshold (-28 dBm):
# ANI-G 0x8001 alarm 0, sequence 2.
printf '5 5000\n' > /tmp/omcid-ddm
need "$log" "^$(alarm 0107 8001 80 02)" 10
check "low received power: ANI-G alarm 0" "$(count "$(alarm 0107 8001 80 02)")" "1"
# Transmit power 50 uW (-13 dBm) too, under -8 dBm: alarm 4 joins it.
printf '5 500\n' > /tmp/omcid-ddm
need "$log" "^$(alarm 0107 8001 88 03)" 10
check "low transmit power: ANI-G alarm 4, the bitmap carries both" \
      "$(count "$(alarm 0107 8001 88 03)")" "1"
printf '5 5000\n' > /tmp/omcid-ddm
need "$log" "^$(alarm 0107 8001 80 04)" 10
# 1.7 uW (-27.7 dBm) is inside the threshold but within its 0.5 dB band:
# the alarm holds. 3.5 uW (-24.6 dBm) clears it.
printf '17 5000\n' > /tmp/omcid-ddm
sleep 5
check "a level just inside the threshold does not clear it (0.5 dB band)" \
      "$(count "$(alarm 0107 8001 00)")" "0"
printf '35 5000\n' > /tmp/omcid-ddm
need "$log" "^$(alarm 0107 8001 00 05)" 10
check "back above the band: cleared" "$(count "$(alarm 0107 8001 00 05)")" "1"

# A threshold the OLT set wins over the default: low Rx threshold 0x28
# (-20 dBm, attribute 11, mask 0020), and 3.5 uW (-24.6 dBm) is under it.
send 0110 48 0107 8001 "002028"
need "$log" "^$(alarm 0107 8001 80 06)" 10
check "an OLT low Rx threshold of -20 dBm raises the alarm at -24.6 dBm" \
      "$(count "$(alarm 0107 8001 80 06)")" "1"

# ARC on (attribute 8 and its interval 9, mask 0180; 255 = indefinitely):
# the alarm table still moves, the notification does not go.
send 0111 48 0107 8001 "018001ff"
printf '1000 5000\n' > /tmp/omcid-ddm
sleep 5
check "ARC on: a cleared alarm is not notified" \
      "$(count "$(alarm 0107 8001 00 07)")" "0"
send 0112 4b 0002 0000 ""
check "but the alarm table moved: Get All Alarms finds nothing" \
      "$(answer 0112 | cut -c1-4)" "0000"
# ARC off, then on again with interval 0: it ends at the next second, ARC
# reads off again and the AVC of ARC (mask 0100) says so.
send 0113 48 0107 8001 "010000"
sleep 2
send 0114 48 0107 8001 "01800100"
need "$log" "^$(avc 0107 8001 0100 00)" 10
check "an ARC interval that ends is an AVC of ARC, off" \
      "$(count "$(avc 0107 8001 0100 00)")" "1"
send 0115 49 0107 8001 "0100"
check "and ARC reads off" "$(answer 0115 | cut -c1-8)" "00010000"

# The OLT unlocks the VEIP (attribute 1): its operational state (2, mask
# 4000), which follows, is an AVC; the AdminState it wrote is not.
send 0120 48 0149 0601 "800000"
need "$log" "^$(avc 0149 0601 4000 00)" 10
check "VEIP unlocked: the AVC of its operational state" \
      "$(count "$(avc 0149 0601 4000 00)")" "1"
check "and none of the AdminState the OLT wrote" \
      "$(count "$(avc 0149 0601 8000)")" "0"

# Signal fail / degrade thresholds go to the kernel: driver command 11,
# {4, SF} on a Set of attribute 6 (mask 0400), {5, SD} of 7 (0200).
send 0130 48 0107 8001 "06000607"
check "a Set of the SF and SD thresholds sends both to the kernel" \
      "$(grep -c '^drv 11 8 0000000400000006$' "$log")$(grep -c '^drv 11 8 0000000500000007$' "$log")" "11"
# The kernel's signal lines raise alarms 2 (SF) and 3 (SD).
printf 'state 5 (O5)\nonu_id 1\nsn 4f44495400000001\nalloc_ids 0\nsignal sf 1 threshold 6\nsignal sd 1 threshold 7\n' > /tmp/alarms-gpon
need "$log" "^$(alarm 0107 8001 30 01)" 10
check "the kernel's SF and SD lines: ANI-G alarms 2 and 3" \
      "$(count "$(alarm 0107 8001 30 01)")" "1"

# Laser bias (ANI-G alarm 6, bit 0x02 of the first bitmap byte): the module's
# own flags, A2h byte 112, the third field of the stub file. A temperature
# flag (0x80) is not a bias flag and raises nothing; the bias low flag (0x04)
# raises alarm 6, the high flag (0x08) keeps it, no flag clears it.
n=$(count '=> ')
printf '1000 5000 128\n' > /tmp/omcid-ddm
sleep 6
check "a module flag that is not about the bias raises nothing" "$(count '=> ')" "$n"
printf '1000 5000 4\n' > /tmp/omcid-ddm
need "$log" "^$(alarm 0107 8001 32 02)" 10
check "the module's bias low flag: ANI-G alarm 6 joins the standing ones"       "$(count "$(alarm 0107 8001 32 02)")" "1"
printf '1000 5000 8\n' > /tmp/omcid-ddm
sleep 3
check "the bias high flag instead: still raised, nothing new sent" "$(count '=> ')" "$((n + 1))"
printf '1000 5000 0\n' > /tmp/omcid-ddm
need "$log" "^$(alarm 0107 8001 30 03)" 10
check "no flag: alarm 6 cleared" "$(count "$(alarm 0107 8001 30 03)")" "1"
# One log line per optical alarm raised or cleared at the OLT, in the order of
# the changes above, none for SF and SD. The clear that ARC silenced has its
# line when the next bitmap, the one of SF and SD, tells the OLT of it.
check "the optical alarms sent are in the log, once each" \
      "$(sed -n 's/^event=alarm class=263 inst=32769 alarm=//p' "$log" | tr '\n' ',')" \
      "low_rx_power state=raised,low_tx_power state=raised,low_tx_power state=cleared,low_rx_power state=cleared,low_rx_power state=raised,low_rx_power state=cleared,laser_bias state=raised,laser_bias state=cleared,"

# Not O5: nothing is sent, the link goes unreported. Back in O5 the standing
# LAN-LOS is declared; the operational state that moved meanwhile is taken
# as it is, not sent.
gpon 3
sleep 2
n=$(count '=> ')
printf '0\n' > /tmp/alarms-link
sleep 3
check "outside O5 nothing is sent" "$(count '=> ')" "$n"
gpon 5
need "$log" "^$(alarm 000b 0101 80 04)" 10
check "back in O5: the standing LAN-LOS is declared" \
      "$(count "$(alarm 000b 0101 80 04)")" "1"
check "and the operational state that moved outside O5 is not an AVC" \
      "$(count "$(avc 000b 0101 0400 01)")" "1"

# MIB reset: the thresholds back to their defaults in the kernel, the
# bitmaps cleared, the sequence back to 1, the standing LAN-LOS declared
# again; and no AVC flood.
n=$(count "$(avc '')")
send 0140 4f 0002 0000 ""
check "MIB reset: the default SF and SD thresholds go to the kernel" \
      "$(grep -c '^drv 11 8 0000000400000005$' "$log")$(grep -c '^drv 11 8 0000000500000009$' "$log")" "11"
need "$log" "^$(alarm 000b 0101 80 01)" 10 2
check "MIB reset: LAN-LOS declared again, sequence 1" \
      "$(count "$(alarm 000b 0101 80 01)")" "2"
check "MIB reset: no AVC flood" "$(count "$(avc '')")" "$n"
omcid_stop "$pid"

# ------------------------------------------------------------- a respawn
# An omcid killed and started again in O5 resumes its MIB from the snapshot
# (resume-test.sh), and the alarm state goes with it: the bitmaps the OLT
# was told, the sequence number, and the table a Get All Alarms in progress
# was reading. A bitmap that starts clear would leave a standing alarm to be
# declared again with sequence 1, an alarm that cleared meanwhile never
# cleared at the OLT, and Get All Alarms Next answering a parameter error
# inside the count it just gave.
respawn_up() {   # respawn_up <log>: an instance in O5, link per /tmp/alarms-link
	: > "$1"
	$Q respond/build/omcid-drvtrace -a -d -c "$CAPS" -s 5 -g /tmp/alarms-gpon -l /tmp/alarms-link > "$1" 2>&1 &
	pid=$!
	omcid_up "$1"
}
respawn_kill() {
	kill -9 "$pid" 2>/dev/null
	wait "$pid" 2>/dev/null
}
rm -f /var/run/omcid-mib.snap /var/run/omcid-resume-decision /tmp/omcid-ddm
gpon 5
printf '1\n' > /tmp/alarms-link

# 1: the sequence number and a cleared alarm. Instance A declares LAN-LOS
# (sequence 1) and dies; the link is back when B starts.
log=/tmp/omcid-alarms-a.log
respawn_up "$log"
send 0201 44 010c 0005 01230000030000000000000000     # a Create, so a snapshot is kept
printf '0\n' > /tmp/alarms-link
need "$log" "^$(alarm 000b 0101 80 01)" 10
sleep 1
respawn_kill
printf '1\n' > /tmp/alarms-link
log=/tmp/omcid-alarms-b.log
respawn_up "$log"
check "the respawned omcid resumed" "$(grep -c 'snapshot loaded' "$log")" "1"
need "$log" "^$(alarm 000b 0101 00 02)" 10
check "the alarm that cleared while omcid was down is cleared at the OLT, sequence 2"       "$(count "$(alarm 000b 0101 00 02)")" "1"
respawn_kill

# 2: a standing alarm is not declared again, and the Get All Alarms in
# progress can be read to its end. Instance C has LAN-LOS up and the OLT has
# counted it with Get All Alarms; D resumes with the link still down.
rm -f /var/run/omcid-mib.snap /var/run/omcid-resume-decision
printf '1\n' > /tmp/alarms-link
log=/tmp/omcid-alarms-c.log
respawn_up "$log"
send 0211 44 010c 0005 01230000030000000000000000
printf '0\n' > /tmp/alarms-link
need "$log" "^$(alarm 000b 0101 80 01)" 10
send 0212 4b 0002 0000 ""
check "Get All Alarms counts the entity with an alarm" "$(answer 0212 | cut -c1-4)" "0001"
respawn_kill
log=/tmp/omcid-alarms-d.log
respawn_up "$log"
check "the second respawn resumed" "$(grep -c 'snapshot loaded' "$log")" "1"
sleep 3
check "a standing alarm is not declared again by the respawned omcid" "$(count '=> ')" "0"
send 0213 4c 0002 0000 "0000"
check "Get All Alarms Next 0 after the respawn: the PPTP port and its bitmap"       "$(answer 0213)" "000b010180$Z27"
send 0214 4c 0002 0000 "0001"
check "and past the count is still a parameter error" "$(answer 0214 | cut -c1-2)" "03"
omcid_stop "$pid"

# 3: what ARC holds back survives a respawn. ARC on, then the link goes:
# nothing is sent. The next omcid still owes it, and sends it when the OLT
# turns ARC off.
rm -f /var/run/omcid-mib.snap /var/run/omcid-resume-decision
printf '1\n' > /tmp/alarms-link
log=/tmp/omcid-alarms-f.log
respawn_up "$log"
send 0231 48 000b 0101 "001801ff"
sleep 2                 # the first evaluation takes the values as they are
printf '0\n' > /tmp/alarms-link
need "$log" "^$(avc 000b 0101 0400 01)" 10
sleep 2
check "under ARC the LAN-LOS is withheld" "$(count '=> 0000100a')" "0"
respawn_kill
log=/tmp/omcid-alarms-g.log
respawn_up "$log"
check "the third respawn resumed" "$(grep -c 'snapshot loaded' "$log")" "1"
sleep 3
check "still withheld after the respawn" "$(count '=> 0000100a')" "0"
send 0232 48 000b 0101 "00180000"
need "$log" "^$(alarm 000b 0101 80 01)" 10
check "ARC off: the withheld LAN-LOS is sent" "$(count "$(alarm 000b 0101 80 01)")" "1"
omcid_stop "$pid"

# ------------------------------------- the extended format: the same byte
# OMCC_VER 176 reported turns the extended message set on (ext-test.sh). The
# frame is the header, the contents length, and the mode as its one byte.
rm -f /var/run/omcid-mib.snap /var/run/omcid-resume-decision
printf '1\n' > /tmp/alarms-link
cp test/cfg_omcc_b0.xml /var/config/lastgood.xml
: > /var/config/omci-identity.on
log=/tmp/omcid-alarms-e.log
respawn_up "$log"
printf '0\n' > /tmp/alarms-link
need "$log" "^$(alarm 000b 0101 80 01)" 10
send 0221 48 000b 0101 "001801ff"
inject_wait "$log" "02224b0b00020000000101"
check "extended, mode 1: the entity under ARC left out" "$(answer 0222 | cut -c1-8)" "00020000"
inject_wait "$log" "02234b0b00020000000100"
check "extended, mode 0: counted" "$(answer 0223 | cut -c1-8)" "00020001"
omcid_stop "$pid"
rm -f /var/config/lastgood.xml /var/config/omci-identity.on

# ---------------------------------------------- OMCI_ETH_PORTS (odi.conf)
#
# The reported-only ports have no link: LAN-LOS stands on each, declared once,
# and the host link of port 1 does not move them. No change of their
# operational state is ever sent.
rm -f /var/run/omcid-mib.snap /var/run/omcid-resume-decision
printf 'OMCI_ETH_PORTS=3\n' > /var/config/odi.conf
gpon 5
printf '1\n' > /tmp/alarms-link
: > "$log"
$Q respond/build/omcid-drvtrace -a -d -c "$CAPS" -g /tmp/alarms-gpon -l /tmp/alarms-link > "$log" 2>&1 &
pid=$!
omcid_up "$log"
need "$log" '^=> 0000100a000b0103' 10
sleep 3
printf '0\n' > /tmp/alarms-link
need "$log" "^=> 0000100a000b0101" 10
sleep 3
printf '1\n' > /tmp/alarms-link
need "$log" "^=> 0000100a000b0101" 10 2
sleep 3
check "ports 2 and 3: LAN-LOS declared once each" \
      "$(count '=> 0000100a000b010280')$(count '=> 0000100a000b010380')" "11"
check "ports 2 and 3: never cleared" \
      "$(count '=> 0000100a000b010200')$(count '=> 0000100a000b010300')" "00"
check "ports 2 and 3: no attribute value change" \
      "$(count '=> 0000110a000b0102')$(count '=> 0000110a000b0103')" "00"
check "port 1 follows the host link" "$(count '=> 0000110a000b0101')" "2"
omcid_stop "$pid"
rm -f /var/config/odi.conf

# The key changes while omcid is down: the resumed omcid runs on the value it
# had (one port), and keeps no alarm for an entity it does not have.
rm -f /var/run/omcid-mib.snap /var/run/omcid-resume-decision
gpon 5
printf '1\n' > /tmp/alarms-link
log=/tmp/omcid-alarms-eth1.log
: > "$log"
$Q respond/build/omcid-drvtrace -a -d -c "$CAPS" -g /tmp/alarms-gpon -l /tmp/alarms-link > "$log" 2>&1 &
pid=$!
omcid_up "$log"
send 0220 44 002d 0001 "010000001400020000000000012c"
kill -9 "$pid" 2>/dev/null
wait "$pid" 2>/dev/null
printf 'OMCI_ETH_PORTS=4\n' > /var/config/odi.conf
log=/tmp/omcid-alarms-eth2.log
: > "$log"
$Q respond/build/omcid-drvtrace -a -d -c "$CAPS" -s 5 -g /tmp/alarms-gpon -l /tmp/alarms-link > "$log" 2>&1 &
pid=$!
omcid_up "$log"
check "key changed while down: resumed" "$(grep -c 'snapshot loaded' "$log")" "1"
printf '0\n' > /tmp/alarms-link
need "$log" "^=> 0000100a000b0101" 10
sleep 3
check "key changed while down: no alarm for the ports it does not run with" \
      "$(count '=> 0000100a000b010[234]')" "0"
omcid_stop "$pid"
rm -f /var/config/odi.conf

# The ARC of a cardholder covers its slot and ends only when nothing there has
# an alarm. At 2 ports one alarm stands for good, so it does not end by itself,
# and the alarms of port 1 wait until the OLT turns it off. At 1 port with a
# link it ends at once (interval 0).
for ports in 1 2; do
	rm -f /var/run/omcid-mib.snap /var/run/omcid-resume-decision
	printf 'OMCI_ETH_PORTS=%s\n' "$ports" > /var/config/odi.conf
	gpon 5
	printf '1\n' > /tmp/alarms-link
	log=/tmp/omcid-alarms-arc$ports.log
	: > "$log"
	$Q respond/build/omcid-drvtrace -a -d -c "$CAPS" -g /tmp/alarms-gpon -l /tmp/alarms-link > "$log" 2>&1 &
	pid=$!
	omcid_up "$log"
	[ "$ports" = 1 ] || need "$log" '^=> 0000100a000b0102' 10
	sleep 2
	send 0240 48 0005 0101 "01800100"
	check "ETH_PORTS=$ports: ARC set on the cardholder" "$(answer 0240 | cut -c1-2)" "00"
	if [ "$ports" = 1 ]; then
		need "$log" "^$(avc 0005 0101 0100 00)" 10
		check "ETH_PORTS=1: the cardholder ARC ends by itself" \
		      "$(count "$(avc 0005 0101 0100 00)")" "1"
	else
		sleep 3
		check "ETH_PORTS=2: the cardholder ARC does not end by itself" \
		      "$(count "$(avc 0005 0101 0100 00)")" "0"
		printf '0\n' > /tmp/alarms-link
		need "$log" "^$(avc 000b 0101 0400 01)" 10
		sleep 2
		check "ETH_PORTS=2: and the LAN-LOS of port 1 is withheld" \
		      "$(count "$(alarm 000b 0101 80 01)")$(count '=> 0000100a000b010180')" "00"
		send 0241 48 0005 0101 "01000000"
		need "$log" '^=> 0000100a000b010180' 10
		check "ETH_PORTS=2: sent when the OLT turns ARC off" \
		      "$(count '=> 0000100a000b010180')" "1"
	fi
	omcid_stop "$pid"
	rm -f /var/config/odi.conf
done

[ "$fail" -eq 0 ] || keep_log "$log" alarms-test.log
if [ "$fail" -eq 0 ]; then echo "alarms-test.sh: all checks passed"; else echo "FAILED ($fail)"; fi
exit "$fail"

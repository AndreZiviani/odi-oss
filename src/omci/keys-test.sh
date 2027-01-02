#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# The two keys that decide which entities the ONU creates for itself:
#
#   OMCI_VEIP_SLOT_ID (config store, the stock key; effective only with bit
#     0x100 of OMCI_CUSTOM_ME, as on the stock firmware): the slot of the VEIP,
#     6 unless set. The VEIP, its UNI-G and the TR-069 server are at
#     (slot << 8) | 1, the cardholder and circuit pack at 0x0100 | slot.
#   OMCI_PRIVATE_ME (odi.conf): 0 leaves out the vendor-private entities 350,
#     370 and 373, which the ONU creates by default.
#
# Each case starts omcid on a config store, asks for the entities and the MIB
# upload count (the log line of a MIB upload), and stops it.
#
# Run from src/omci, inside the toolchain image:
#   docker run --rm -v "$PWD/../..":/src -w /src/src/omci "$(../../toolchain/image.sh diag)" \
#          sh keys-test.sh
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

wait_count() {
	i=0
	while [ "$i" -lt $(( $4 * 10 )) ]; do
		[ "$(grep -c -F -- "$2" "$1")" -ge "$3" ] && return 0
		sleep 0.1
		i=$((i + 1))
	done
	return 1
}

mkdir -p /var/config /var/run
rm -f /var/run/omcid-swimage /var/run/omcid-mib.snap /var/run/omcid-resume-decision

# store <slot key> <custom me>: the config store; an empty argument leaves the
# key out.
store() {
	{
		printf '<Config Name="ROOT">\n\t<Dir Name="MIB_TABLE">\n'
		[ -n "$1" ] && printf '\t\t<Value Name="OMCI_VEIP_SLOT_ID" Value="%s"/>\n' "$1"
		[ -n "$2" ] && printf '\t\t<Value Name="OMCI_CUSTOM_ME" Value="%s"/>\n' "$2"
		printf '\t</Dir>\n</Config>\n'
	} > /var/config/lastgood.xml
}

# run <log>: omcid in the background on the current store and odi.conf, with
# the extra arguments in RUN_ARGS (words, no spaces inside one)
RUN_ARGS=
run() {
	rm -f "$1"
	# shellcheck disable=SC2086  # RUN_ARGS is a word list on purpose
	: > "$1"
	$Q respond/build/omcid -d $RUN_ARGS > "$1" 2>&1 &
	pid=$!
	wait_count "$1" "answering as" 1 20
}
stop() { kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; }

# inst <class>: the instance ids of a class, decimal, comma separated
inst() {
	$Q cli/build/omcli mib get "$1" --vendor 2>&1 | sed -n 's/^'"$1"' .* \([0-9][0-9]*\)$/\1/p' | tr '\n' ,
}
# upload <log>: the entity count a MIB upload announces
printf '0d014d0a00020000%064d00000028%08d\n' 0 0 > /tmp/keys-upload.txt
upload() {
	# Wait for one more answer than the log had, or a second upload reads
	# the first one's line before its own is written.
	_n=$(grep -c "upload records" "$1")
	$Q cli/build/omcli --inject-file /tmp/keys-upload.txt > /dev/null 2>&1
	wait_count "$1" "upload records" $((_n + 1)) 10
	sed -n 's/^-> \([0-9]*\) upload records.*/\1/p' "$1" | tail -1
}

# 0x0601 = 1537, 0x0106 = 262, 0x0e01 = 3585, 0x010e = 270.
# 0x0102 = 258, 0x0201 = 513, 0x0202 = 514, 0x0301 = 769, 0x0109 = 265,
# 0x0901 = 2305.
ga2() { $Q cli/build/omcli mib getattr "$@" 2>&1; }

# --------------------------------------------------------------- the VEIP
rm -f /var/config/odi.conf
store "" ""
run /tmp/keys-1.log
check "no key: the VEIP is in slot 6 (0x0601)" "$(inst 329)" "1537,"
check "no key: the UNI-G and the TR-069 server are at 0x0601" "$(inst 264)$(inst 340)" "257,1537,1537,"
check "no key: the circuit pack is at 0x0106" "$(inst 6)" "257,262,384,"
check "no key: and the cardholder" "$(inst 5)" "257,262,384,"
check "no key: ME 373 is created" "$(inst 373)" "0,"
base=$(upload /tmp/keys-1.log)
# 385 records. The stock firmware's own upload of this configuration (a
# decoded ISP2 session of the stock image: 205 entities) has 399: it packs the
# private entity 373 into fifteen records where one holds it.
# Without bit 64 of OMCI_CUSTOM_ME there is no CTC ONU capability entity
# (class 65529), as on the stock firmware.
check "no key: the MIB upload announces 385 records" "$base" "385"
# ONU2-G (class 257) is records 51 and 52; the second carries what the
# first has no room for -- queue, scheduler and GEM port counts, uptime,
# connectivity and QoS flexibility -- under its own mask, as the stock
# upload does. omcid used to drop all of it.
printf '0f054e0a000200000034%060d00000028%08d\n' 0 0 > /tmp/keys-next.txt
$Q cli/build/omcli --inject-file /tmp/keys-next.txt > /dev/null 2>&1
wait_count /tmp/keys-1.log "-> 0f052e0a" 1 10
check "ONU2-G's second upload record: priority queues 128, schedulers 16, mode 1, GEM ports 64" \
      "$(grep -o -- '-> 0f052e0a000200000101000007fc008010010040' /tmp/keys-1.log | head -1)" \
      "-> 0f052e0a000200000101000007fc008010010040"
stop

store 14 ""
run /tmp/keys-2.log
check "slot key without OMCI_CUSTOM_ME bit 256: the VEIP stays at 0x0601" "$(inst 329)" "1537,"
check "but the VEIP reports the key as its customized slot" \
      "$($Q cli/build/omcli mib getattr 329 1537 6)" "class 329 entity 1537 attr 6 = 0e"
stop

store 14 65792
run /tmp/keys-3.log
check "slot 14 with the bit: the VEIP is at 0x0e01" "$(inst 329)" "3585,"
check "the UNI-G and the TR-069 server follow" "$(inst 264)$(inst 340)" "257,3585,3585,"
check "the circuit pack is at 0x010e" "$(inst 6)" "257,270,384,"
check "and the cardholder" "$(inst 5)" "257,270,384,"
check "the VEIP customized slot attribute is 14" \
      "$($Q cli/build/omcli mib getattr 329 3585 6)" "class 329 entity 3585 attr 6 = 0e"
check "the circuit pack at the new slot has the VEIP card type (0x30)" \
      "$($Q cli/build/omcli mib getattr 6 270 1)" "class 6 entity 270 attr 1 = 30"
check "the MIB upload count does not change" "$(upload /tmp/keys-3.log)" "$base"
stop

for bad in 128 1 255 0 abc 300; do
	store "$bad" 65792
	run /tmp/keys-bad.log
	check "slot key $bad is ignored: the VEIP stays at 0x0601" "$(inst 329)" "1537,"
	stop
	# 255 is the stock "not set" (the factory value): no warning for it.
	if [ "$bad" = 255 ]; then
		check "slot key 255 is unset, not reported as unusable" \
		      "$(grep -c 'OMCI_VEIP_SLOT_ID ignored' /tmp/keys-bad.log)" "0"
	else
		check "slot key $bad is reported as unusable" \
		      "$(grep -q 'OMCI_VEIP_SLOT_ID ignored' /tmp/keys-bad.log && echo yes)" "yes"
	fi
done

# ---------------------------------------------------------- the private MEs
# pfr <tid> <type> <class> <inst> <contents>: a frame; pans <log> <tid>
# [bytes]: the contents of its answer, from the result byte on
pfr() { printf '%s%s0a%s%s%s%0*d00000028%08d' "$1" "$2" "$3" "$4" "$5" $((64 - ${#5})) 0 0; }
pans() { sed -n "s/^-> $2....\(.\{8\}\)\(.\{$((${3:-1} * 2))\}\).*/\2/p" "$1" | head -1; }

store "" ""
rm -f /var/config/odi.conf
run /tmp/keys-p.log
# What the OLTs of the maker that defined them read: odi-oss issue 552.
inject_wait /tmp/keys-p.log "$(pfr 0e31 49 015e 0000 0200)"
check "ME 350 attribute 7 reads 1, one byte" "$(pans /tmp/keys-p.log 0e31 5)" "0002000100"
inject_wait /tmp/keys-p.log "$(pfr 0e32 49 0175 0000 0004)"
check "ME 373 attribute 14 reads 3, one byte" "$(pans /tmp/keys-p.log 0e32 5)" "0000040300"
inject_wait /tmp/keys-p.log "$(pfr 0e33 49 0175 0000 fff8)"
check "ME 373 attributes 1 to 13 are 17 bytes" "$(pans /tmp/keys-p.log 0e33 21)" \
      "00fff80101000001010101ff808000e000c0000100"
# The ONU counts 16 attributes in 37 bytes: the last is one byte.
inject_wait /tmp/keys-p.log "$(pfr 0e3a 49 015e 0000 0001)"
check "ME 350 attribute 16 is there, one byte" "$(pans /tmp/keys-p.log 0e3a 4)" "00000100"
# What they write: one byte each, so the attribute after it must not change.
inject_wait /tmp/keys-p.log "$(pfr 0e34 48 015e 0000 200002)"
inject_wait /tmp/keys-p.log "$(pfr 0e35 49 015e 0000 f000)"
check "a Set of ME 350 attribute 3 is one byte" "$(pans /tmp/keys-p.log 0e35 7)" "00f00000020202"
inject_wait /tmp/keys-p.log "$(pfr 0e36 48 015e 0000 018007ea0c180f240600)"
inject_wait /tmp/keys-p.log "$(pfr 0e37 49 015e 0000 0180)"
check "a Set of ME 350 attributes 8 and 9 keeps date and time" \
      "$(pans /tmp/keys-p.log 0e37 11)" "00018007ea0c180f240600"
inject_wait /tmp/keys-p.log "$(pfr 0e38 48 0172 0101 400003)"
inject_wait /tmp/keys-p.log "$(pfr 0e39 49 0172 0101 c000)"
check "a Set of ME 370 attribute 2 is one byte" "$(pans /tmp/keys-p.log 0e39 5)" "00c0000003"
stop

store "" ""
printf 'OMCI_PRIVATE_ME=0\n' > /var/config/odi.conf
run /tmp/keys-4.log
check "OMCI_PRIVATE_ME=0: no ME 373" "$(inst 373)" ""
check "OMCI_PRIVATE_ME=0: no ME 350" "$(inst 350)" ""
check "OMCI_PRIVATE_ME=0: no ME 370" "$(inst 370)" ""
# 350 takes two records, 370 and 373 one each.
check "OMCI_PRIVATE_ME=0: the MIB upload announces their 4 records fewer" \
      "$(upload /tmp/keys-4.log)" "$((base - 4))"
inject_wait /tmp/keys-4.log "$(pfr 0e41 49 015e 0000 0200)"
check "OMCI_PRIVATE_ME=0: a Get of ME 350 is refused as an unknown entity" \
      "$(pans /tmp/keys-4.log 0e41)" "04"
check "OMCI_PRIVATE_ME=0: and not counted as a refusal of a modelled entity" \
      "$(grep -c '^event=rejected class=350 ' /tmp/keys-4.log)" "0"
check "OMCI_PRIVATE_ME=0: the VEIP is untouched" "$(inst 329)" "1537,"
stop

printf 'OMCI_PRIVATE_ME=0\nOMCI_FIXED_ME=350:0:7:05\n' > /var/config/odi.conf
run /tmp/keys-4.log
inject_wait /tmp/keys-4.log "$(pfr 0e42 49 015e 0000 0200)"
check "OMCI_PRIVATE_ME=0: OMCI_FIXED_ME can answer ME 350" \
      "$(pans /tmp/keys-4.log 0e42 4)" "00020005"
# The CLASS:INSTANCE form also lists the entity in the MIB upload.
check "OMCI_PRIVATE_ME=0: and the MIB upload lists that ME 350" \
      "$(upload /tmp/keys-4.log)" "$((base - 3))"
stop

# With the entities on, an entry replaces one attribute and leaves the rest.
printf 'OMCI_FIXED_ME=350:0:7:a7 350:0:5:05 370:0x0102:2:05 256:0:1:41424344\n' > /var/config/odi.conf
run /tmp/keys-f.log
inject_wait /tmp/keys-f.log "$(pfr 0e51 49 015e 0000 0600)"
check "OMCI_FIXED_ME replaces ME 350 attribute 7, attribute 6 stays" \
      "$(pans /tmp/keys-f.log 0e51 8)" "00060000000258a7"
inject_wait /tmp/keys-f.log "$(pfr 0e52 48 015e 0000 020001)"
check "a Set of the replaced attribute succeeds" "$(pans /tmp/keys-f.log 0e52)" "00"
inject_wait /tmp/keys-f.log "$(pfr 0e53 49 015e 0000 0200)"
check "and the OLT still reads the fixed value" "$(pans /tmp/keys-f.log 0e53 4)" "000200a7"
check "the MIB upload has no record more or less" "$(upload /tmp/keys-f.log)" "$base"
# The upload lists 350 (two records), 370, 373 and one more at the end.
inject_wait /tmp/keys-f.log "$(pfr 0e54 4e 0002 0000 "$(printf '%04x' $((base - 5)))")"
check "the upload record of ME 350 has the fixed value" \
      "$(sed -n 's/^-> 0e542e0a00020000\(.\{36\}\).*/\1/p' /tmp/keys-f.log | head -1)" \
      "015e0000fff800020102000000000258a700"
check "an entry of the wrong size is ignored, and named" \
      "$(grep -c '^OMCI_FIXED_ME: ME 350 attribute 5 ignored, it is 2 byte(s) and the entry has 1$' /tmp/keys-f.log)" "1"
check "so is one for an instance the ONU does not have" \
      "$(grep -c '^OMCI_FIXED_ME: ME 370 instance 258 ignored' /tmp/keys-f.log)" "1"
check "and one for a class of the standard" \
      "$(grep -c '^OMCI_FIXED_ME: ME 256 ignored, omcid has its own$' /tmp/keys-f.log)" "1"
check "one entry is in use" "$(sed -n 's/^fixed entities: \([0-9]*\) .*/\1/p' /tmp/keys-f.log)" "1"
got=$($Q cli/build/omcli frames 2>&1 | grep -c '0e53290a015e0000000200a7')
check "omcli frames hides the fixed value" "$got" "0"
got=$($Q cli/build/omcli frames --full 2>&1 | grep -c '0e53290a015e0000000200a7')
check "omcli frames --full shows it" "$got" "1"
stop

# The CLASS:HEX form takes the place of the whole class.
printf 'OMCI_FIXED_ME=373:0xb1b2\n' > /var/config/odi.conf
run /tmp/keys-g.log
check "OMCI_FIXED_ME=373:HEX: omcid has no ME 373 of its own" "$(inst 373)" ""
check "the other two stay" "$(inst 350)$(inst 370)" "0,257,"
inject_wait /tmp/keys-g.log "$(pfr 0e55 49 0175 0000 c000)"
check "a Get of ME 373 answers the bytes given" "$(pans /tmp/keys-g.log 0e55 5)" "00c000b1b2"
check "and it is not in the MIB upload" "$(upload /tmp/keys-g.log)" "$((base - 1))"
got=$($Q cli/build/omcli frames 2>&1 | grep -c '0e55290a0175000000c000b1b2')
check "omcli frames hides those bytes" "$got" "0"
stop

# A SIGHUP adds, changes and removes an entry, in both forms. get7 is a Get of
# ME 350 attribute 7, get373 one of the first two attributes of ME 373; each
# waits for the reload that the new file needs.
rm -f /var/config/odi.conf
run /tmp/keys-h.log
hup() {   # hup <odi.conf line>
	_n=$(grep -c 'event=reload_done' /tmp/keys-h.log)
	printf '%s\n' "$1" > /var/config/odi.conf
	kill -HUP "$pid"
	wait_count /tmp/keys-h.log 'event=reload_done' $((_n + 1)) 30
}
get7() { inject_wait /tmp/keys-h.log "$(pfr "$1" 49 015e 0000 0200)"; pans /tmp/keys-h.log "$1" 4; }
get373() { inject_wait /tmp/keys-h.log "$(pfr "$1" 49 0175 0000 c000)"; pans /tmp/keys-h.log "$1" 5; }
hup 'OMCI_FIXED_ME=350:0:7:a7'
check "SIGHUP adds an entry: it is read" "$(get7 0e57)" "000200a7"
check "and logged" "$(grep -c '^fixed entities: 1 ' /tmp/keys-h.log)" "1"
hup 'OMCI_FIXED_ME=350:0:7:a8 373:0xb1b2'
check "SIGHUP changes it: the new value" "$(get7 0e58)" "000200a8"
check "SIGHUP adds a whole class: its bytes" "$(get373 0e59)" "00c000b1b2"
check "and omcid has no ME 373 of its own" "$(inst 373)" ""
hup ''
check "SIGHUP removes both: the built-in value" "$(get7 0e5a)" "00020001"
check "and the entity of ME 373 is back" "$(inst 373)" "0,"
stop
rm -f /var/config/odi.conf

for v in 1 "" yes; do
	printf 'OMCI_PRIVATE_ME=%s\n' "$v" > /var/config/odi.conf
	run /tmp/keys-5.log
	check "OMCI_PRIVATE_ME=$v: the three entities are created" \
	      "$(inst 350)$(inst 370)$(inst 373)" "0,257,0,"
	stop
done

# ------------------------------------------------------------ no VEIP at all
store "" ""
printf 'OMCI_VEIP=0\n' > /var/config/odi.conf
run /tmp/keys-6.log
check "OMCI_VEIP=0: no VEIP" "$(inst 329)" ""
check "OMCI_VEIP=0: no TR-069 server" "$(inst 340)" ""
check "OMCI_VEIP=0: the UNI-G of the PPTP Ethernet UNI stays" "$(inst 264)" "257,"
check "OMCI_VEIP=0: the cardholder and circuit pack of the VEIP slot are gone" \
      "$(inst 5)$(inst 6)" "257,384,257,384,"
check "OMCI_VEIP=0: the PPTP Ethernet UNI stays" "$(inst 11)" "257,"
# Cardholder 2 records, circuit pack 4, VEIP 3, UNI-G 1, TR-069 server 1.
check "OMCI_VEIP=0: the MIB upload announces the 11 records of five entities fewer" \
      "$(upload /tmp/keys-6.log)" "$((base - 11))"
stop
store 14 65792
run /tmp/keys-7.log
check "OMCI_VEIP=0 with a slot key: still no VEIP" "$(inst 329)" ""
stop
store "" ""
for v in 1 ""; do
	printf 'OMCI_VEIP=%s\n' "$v" > /var/config/odi.conf
	run /tmp/keys-8.log
	check "OMCI_VEIP=$v: the VEIP is created" "$(inst 329)" "1537,"
	stop
done

# ------------------------------------------------------------ phone ports
# OMCI_POTS_PORTS (odi.conf) puts a POTS circuit pack in the first free slot
# (OMCI_POTS_SLOT_ID names another): a cardholder and a circuit pack at
# 0x0100 | slot, and per port a PPTP POTS UNI, its UNI-G and its VoIP line
# status at slot << 8 | port, and the VoIP config data 0. At 0, or absent,
# the MIB upload is the stock one, record for record.
#
# upl_dump <log> <file>: every record of a MIB upload, one answer line
# each, in order, without the trailer and with the ONU2-G uptime (the only
# value that moves between two runs, and the CRC with it) blanked. All the
# Nexts go in one omcli process.
upl_dump() {
	_n=$(upload "$1")
	{
		printf '0e014d0a00020000%064d00000028%08d\n' 0 0
		_s=0
		while [ "$_s" -lt "$_n" ]; do
			printf '%04x4e0a00020000%04x%060d00000028%08d\n' $((0x1000 + _s)) "$_s" 0 0
			_s=$((_s + 1))
		done
	} > /tmp/keys-upl.txt
	_have=$(grep -c -- '^-> ....2e0a' "$1")
	$Q cli/build/omcli --inject-file /tmp/keys-upl.txt > /dev/null 2>&1
	wait_count "$1" "2e0a00020000" $((_have + _n)) 30
	grep -- '^-> ....2e0a' "$1" | tail -n "$_n" | cut -c1-83 |
		sed 's/^\(-> ....2e0a000200000101000007fc.\{12\}\).\{8\}/\1uptime--/' > "$2"
}
UPL=../../test/fixtures/omci-upload-default.txt
store "" ""
rm -f /var/config/odi.conf
run /tmp/keys-p0.log
upl_dump /tmp/keys-p0.log /tmp/keys-upl-none.txt
stop
if [ "${UPDATE:-0}" = 1 ]; then
	cp /tmp/keys-upl-none.txt "$UPL"
	echo "updated $UPL ($(wc -l < "$UPL") records)"
fi
check "no key: the MIB upload is the golden, record for record ($(wc -l < "$UPL") records)" \
      "$(cmp -s "$UPL" /tmp/keys-upl-none.txt && echo same)" "same"
printf 'OMCI_POTS_PORTS=0\n' > /var/config/odi.conf
run /tmp/keys-p1.log
upl_dump /tmp/keys-p1.log /tmp/keys-upl-0.txt
check "OMCI_POTS_PORTS=0: the MIB upload is the same golden, byte for byte" \
      "$(cmp -s "$UPL" /tmp/keys-upl-0.txt && echo same)" "same"
check "OMCI_POTS_PORTS=0: no phone entity" "$(inst 53)$(inst 141)$(inst 138)" ""
check "OMCI_POTS_PORTS=0: no slot 2" "$(inst 5)" "257,262,384,"
stop

printf 'OMCI_POTS_PORTS=2\n' > /var/config/odi.conf
run /tmp/keys-p2.log
check "OMCI_POTS_PORTS=2: a cardholder and circuit pack in slot 2, the first free" \
      "$(inst 5)$(inst 6)" "257,258,262,384,257,258,262,384,"
check "OMCI_POTS_PORTS=2: two POTS UNIs, 0x0201 and 0x0202" "$(inst 53)" "513,514,"
check "OMCI_POTS_PORTS=2: each with its UNI-G" "$(inst 264)" "257,513,514,1537,"
check "OMCI_POTS_PORTS=2: and its VoIP line status" "$(inst 141)" "513,514,"
check "OMCI_POTS_PORTS=2: one VoIP config data" "$(inst 138)" "0,"
check "OMCI_POTS_PORTS=2: the circuit pack is type 32 (POTS) with two ports" \
      "$(ga2 6 258 1)$(ga2 6 258 2)" "class 6 entity 258 attr 1 = 20class 6 entity 258 attr 2 = 02"
check "OMCI_POTS_PORTS=2: the start-up line names the slot" \
      "$(grep -c '^phone: 2 POTS port(s) in slot 2' /tmp/keys-p2.log)" "1"
upl_dump /tmp/keys-p2.log /tmp/keys-upl-2.txt
check "OMCI_POTS_PORTS=2: the stock records come first, unchanged" \
      "$(head -n "$(wc -l < "$UPL")" /tmp/keys-upl-2.txt | cmp -s "$UPL" - && echo same)" "same"
# Cardholder 2 records, circuit pack 4; per port the POTS UNI 1, its UNI-G
# 1, its line status 4; the VoIP config data 2.
check "OMCI_POTS_PORTS=2: then the 20 records of the phone entities, in order" \
      "$(tail -n +"$(( $(wc -l < "$UPL") + 1 ))" /tmp/keys-upl-2.txt | cut -c20-27 | tr '\n' ' ')" \
      "00050102 00050102 00060102 00060102 00060102 00060102 00350201 01080201 008d0201 008d0201 008d0201 008d0201 00350202 01080202 008d0202 008d0202 008d0202 008d0202 008a0000 008a0000 "
stop

printf 'OMCI_POTS_PORTS=1\n' > /var/config/odi.conf
run /tmp/keys-p3.log
check "OMCI_POTS_PORTS=1: one POTS UNI" "$(inst 53)" "513,"
check "OMCI_POTS_PORTS=1: the upload grows by 14 records" "$(upload /tmp/keys-p3.log)" "$((base + 14))"
stop

# The slot: away from the VEIP's, and the key when it names a free one.
store 2 65792
run /tmp/keys-p4.log
check "VEIP in slot 2: the phone ports take slot 3" "$(inst 53)" "769,"
stop
store 2 ""
run /tmp/keys-p5.log
check "a VEIP key of 2 not in force still keeps slot 2 for it: slot 3" "$(inst 53)" "769,"
stop
store "" ""
printf 'OMCI_POTS_PORTS=1\nOMCI_POTS_SLOT_ID=9\n' > /var/config/odi.conf
run /tmp/keys-p6.log
check "OMCI_POTS_SLOT_ID=9: the pack at 0x0109, the port at 0x0901" \
      "$(inst 6)$(inst 53)" "257,262,265,384,2305,"
stop
for bad in 1 6 128 255 0 abc; do
	printf 'OMCI_POTS_PORTS=1\nOMCI_POTS_SLOT_ID=%s\n' "$bad" > /var/config/odi.conf
	run /tmp/keys-pbad.log
	check "OMCI_POTS_SLOT_ID=$bad is ignored: the first free slot, 2" "$(inst 53)" "513,"
	check "and reported" "$(grep -c 'OMCI_POTS_SLOT_ID ignored' /tmp/keys-pbad.log)" "1"
	stop
done
rm -f /var/config/odi.conf

# ---------------------------------------------- OMCI_ETH_PORTS (odi.conf)
#
# Absent, 1 or out of range: the stock MIB upload, record for record. 2 to 4:
# the entities of port 1 again at 0x0102 up, with their eight downstream
# queues each (0x0010 up), after everything else; the cardholder and circuit
# pack of slot 1 count the ports.
for v in 1 0 5 22 abc ""; do
	printf 'OMCI_ETH_PORTS=%s\n' "$v" > /var/config/odi.conf
	run /tmp/keys-e0.log
	upl_dump /tmp/keys-e0.log /tmp/keys-upl-e0.txt
	check "OMCI_ETH_PORTS=$v: the MIB upload is the golden, byte for byte" \
	      "$(cmp -s "$UPL" /tmp/keys-upl-e0.txt && echo same)" "same"
	check "OMCI_ETH_PORTS=$v: one Ethernet UNI, no start-up line" \
	      "$(inst 11)$(grep -c '^ethernet:' /tmp/keys-e0.log)" "257,0"
	stop
done
printf 'OMCI_ETH_PORTS=1\n' > /var/config/odi.conf
run /tmp/keys-e1.log
q1=$(inst 277 | tr , '\n' | grep -c .)
unig1=$(inst 264)
me370=$(inst 370)
stop
printf 'OMCI_ETH_PORTS=4\n' > /var/config/odi.conf
run /tmp/keys-e4.log
check "OMCI_ETH_PORTS=4: four PPTP Ethernet UNIs" "$(inst 11)" "257,258,259,260,"
check "OMCI_ETH_PORTS=4: each with its UNI-G" "$(inst 264)" "257,258,259,260,${unig1#257,}"
check "OMCI_ETH_PORTS=4: ME 370 where port 1 has it" "$(inst 370)" \
      "$([ -n "$me370" ] && echo 257,258,259,260,)"
check "OMCI_ETH_PORTS=4: 24 downstream queues more" \
      "$(inst 277 | tr , '\n' | grep -c .)" "$((q1 + 24))"
check "OMCI_ETH_PORTS=4: queues 0x0010 to 0x0027 among them" \
      "$(inst 277 | tr , '\n' | awk '$1 >= 16 && $1 <= 39' | grep -c .)" "24"
check "OMCI_ETH_PORTS=4: queue 0x0010 is on port 2, priority 7" \
      "$(ga2 277 16 6)" "class 277 entity 16 attr 6 = 01020007"
check "OMCI_ETH_PORTS=4: queue 0x0027 is on port 4, priority 0" \
      "$(ga2 277 39 6)" "class 277 entity 39 attr 6 = 01040000"
check "OMCI_ETH_PORTS=4: queue 0x0000 stays on port 1" \
      "$(ga2 277 0 6)" "class 277 entity 0 attr 6 = 01010007"
check "OMCI_ETH_PORTS=4: the cardholder expects four ports" \
      "$(ga2 5 257 3)" "class 5 entity 257 attr 3 = 04"
check "OMCI_ETH_PORTS=4: the circuit pack has four, and 32 queues" \
      "$(ga2 6 257 2)$(ga2 6 257 12)" "class 6 entity 257 attr 2 = 04class 6 entity 257 attr 12 = 20"
check "OMCI_ETH_PORTS=4: port 2 is disabled, with no duplex and speed" \
      "$(ga2 11 258 6)$(ga2 11 258 7)" "class 11 entity 258 attr 6 = 01class 11 entity 258 attr 7 = 00"
check "OMCI_ETH_PORTS=4: and answers what port 1 does to the expected type" \
      "$(ga2 11 258 2 | sed 's/258/257/')" "$(ga2 11 257 2)"
check "OMCI_ETH_PORTS=4: the start-up line says how many" \
      "$(grep -c '^ethernet: 4 ports reported' /tmp/keys-e4.log)" "1"
upl_dump /tmp/keys-e4.log /tmp/keys-upl-e4.txt
# Records of the golden whose class and instance do not count ports.
slot1='^.\{19\}000[56]0101'
check "OMCI_ETH_PORTS=4: the stock records keep their order and bytes" \
      "$(grep -v "$slot1" "$UPL" | cut -c14- > /tmp/keys-e-a.txt
         grep -v "$slot1" /tmp/keys-upl-e4.txt | cut -c14- |
		awk 'NR==FNR { w[$0] = 1; next } $0 in w' /tmp/keys-e-a.txt - | cmp -s /tmp/keys-e-a.txt - && echo same)" "same"
check "OMCI_ETH_PORTS=4: the new records are of ports 2 to 4 and queues 0x10 up" \
      "$(cut -c14- "$UPL" > /tmp/keys-e-b.txt
         grep -v "$slot1" /tmp/keys-upl-e4.txt | cut -c14- |
		grep -vxF -f /tmp/keys-e-b.txt | cut -c7-14 |
		grep -vcE '^(000b|0108|0172|00f2|00fd|00ff)010[234]$|^011500[12][0-9a-f]$')" "0"
stop
printf 'OMCI_ETH_PORTS=2\nOMCI_PRIVATE_ME=0\n' > /var/config/odi.conf
run /tmp/keys-e2.log
check "OMCI_ETH_PORTS=2 with OMCI_PRIVATE_ME=0: two UNIs, no ME 370" \
      "$(inst 11)$(inst 370)" "257,258,"
stop
rm -f /var/config/odi.conf

# The tables the ONU keeps for each MAC bridge port (classes 49, 50 and 79)
# are created when the OLT creates the port, each at the port's entity id,
# and go with it; a decoded stock MIB after provisioning has them under every
# port, and the stock upload after a reset has none. 0e70 creates class 47
# instance 7 (bridge 1, port 7, type 3, pointer 1), 0e71 deletes it.
store "" ""
rm -f /var/config/odi.conf
run /tmp/keys-9.log
check "no bridge port yet: no class 49, 50 or 79" "$(inst 49)$(inst 50)$(inst 79)" ""
base=$(upload /tmp/keys-9.log)
printf '0e70440a002f0007%s%052d00000028%08d\n' 000107030001 0 0 > /tmp/keys-bp-create.txt
$Q cli/build/omcli --inject-file /tmp/keys-bp-create.txt > /dev/null 2>&1
wait_count /tmp/keys-9.log "created" 1 10
check "a Create of class 47 creates its filter table (49)" "$(inst 49)" "7,"
check "and its bridge table (50)" "$(inst 50)" "7,"
check "and its filter preassign table (79)" "$(inst 79)" "7,"
# One record for the port, one each for the three tables: 49 and 50 hold
# only a table attribute (no upload attribute, an empty mask), 79 ten bytes.
check "the next MIB upload lists the port and its three tables (4 records)" \
      "$(upload /tmp/keys-9.log)" "$((base + 4))"
printf '0e71460a002f0007%064d00000028%08d\n' 0 0 > /tmp/keys-bp-delete.txt
$Q cli/build/omcli --inject-file /tmp/keys-bp-delete.txt > /dev/null 2>&1
wait_count /tmp/keys-9.log "deleted" 1 10
check "a Delete of the port takes the three tables with it" \
      "$(inst 47)$(inst 49)$(inst 50)$(inst 79)" ""
stop

# The MAC bridge configuration data (class 46) is the ONU's own: created with
# each MAC bridge service profile (45) at the same entity id, deleted with it,
# read-only for the OLT, every value derived. The stock image has no such
# entity, so the expectations are G.988's (9.3.2) and the derivation in
# attr_value. 0e80 creates class 45 instance 1 (spanning tree 0, learning 1,
# ATM 0, priority 0x8000, max age 0x1400, hello 0x0200, forward delay 0x0f00,
# discard 0), 0e72 and 0e73 create ports 8 and 9 of bridge 1, 0e74 a port of
# bridge 2.
store "" ""
rm -f /var/config/odi.conf /var/run/omcid-mib.snap
printf '02:11:22:33:44:55\n' > /tmp/keys-mac
# The same -g for both runs: a snapshot of another serial is not resumed.
printf 'state 5 (O5)\nonu_id 26\nsn 4f44495400000001\neqd multiframe 0 inframe 0\nploam ds_rx 0 us_tx 0\nalloc_ids 5 282 794 1050 1306 538\n' > /tmp/keys-gpon
RUN_ARGS="-m /tmp/keys-mac -g /tmp/keys-gpon"
run /tmp/keys-10.log
check "no bridge profile yet: no class 46" "$(inst 46)" ""
base=$(upload /tmp/keys-10.log)
printf '0e80440a002d0001%s%030d00000028%08d\n' 0001008000140002000f00000000000000 0 0 > /tmp/keys-bs-create.txt
$Q cli/build/omcli --inject-file /tmp/keys-bs-create.txt > /dev/null 2>&1
wait_count /tmp/keys-10.log "created" 1 10
check "a Create of class 45 creates class 46 at the same id" "$(inst 46)" "1,"
ga() { $Q cli/build/omcli mib getattr 46 1 "$1"; }
check "bridge MAC address is the stick's" "$(ga 1)" "class 46 entity 1 attr 1 = 021122334455"
check "bridge priority is the profile's" "$(ga 2)" "class 46 entity 1 attr 2 = 8000"
check "designated root is the priority and the bridge MAC (we are root)" "$(ga 3)" \
      "class 46 entity 1 attr 3 = 8000021122334455"
check "root path cost is 0" "$(ga 4)" "class 46 entity 1 attr 4 = 00000000"
check "no ports yet" "$(ga 5)" "class 46 entity 1 attr 5 = 00"
check "root port number is 0" "$(ga 6)" "class 46 entity 1 attr 6 = 0000"
check "hello time is the profile's" "$(ga 7)" "class 46 entity 1 attr 7 = 0200"
check "forward delay is the profile's" "$(ga 8)" "class 46 entity 1 attr 8 = 0f00"
# One record for the profile and two for class 46: its upload attributes are
# 27 bytes, one more than a record holds.
check "the next MIB upload lists the profile and the class 46 (3 records)" \
      "$(upload /tmp/keys-10.log)" "$((base + 3))"
# A Get from the OLT answers the six-byte address in the Get itself, not
# through Get-Next as a vendor OCTETS attribute would.
printf '1001490a002e0001%s%060d00000028%08d\n' 8000 0 0 > /tmp/keys-bs-get.txt
$Q cli/build/omcli --inject-file /tmp/keys-bs-get.txt > /dev/null 2>&1
wait_count /tmp/keys-10.log "ok, mask 8000, 6 bytes" 1 10
check "an OLT Get of the bridge MAC address is answered whole" \
      "$(grep -c 'ok, mask 8000, 6 bytes' /tmp/keys-10.log)" "1"
# Ports of bridge 1 are counted live; a port of another bridge is not.
for p in 0e72440a002f0008:000108030001 0e73440a002f0009:000109030001 0e74440a002f000a:00020a030001; do
	printf '%s%052d00000028%08d\n' "${p%%:*}${p##*:}" 0 0 > /tmp/keys-bp.txt
	$Q cli/build/omcli --inject-file /tmp/keys-bp.txt > /dev/null 2>&1
done
wait_count /tmp/keys-10.log "created" 4 10
check "the port count follows the class 47 ports of the bridge" "$(ga 5)" "class 46 entity 1 attr 5 = 02"
printf '0e75460a002f0008%064d00000028%08d\n' 0 0 > /tmp/keys-bp-delete.txt
$Q cli/build/omcli --inject-file /tmp/keys-bp-delete.txt > /dev/null 2>&1
wait_count /tmp/keys-10.log "deleted" 1 10
check "and a Delete of a port lowers it" "$(ga 5)" "class 46 entity 1 attr 5 = 01"
# Set the profile's priority (attribute 4, mask 0x1000) to 0x4000: the derived
# values follow without any Set of class 46.
printf '0e76480a002d0001%s%056d00000028%08d\n' 10004000 0 0 > /tmp/keys-bs-set.txt
$Q cli/build/omcli --inject-file /tmp/keys-bs-set.txt > /dev/null 2>&1
wait_count /tmp/keys-10.log "set mask 1000" 1 10
check "a Set of the profile priority moves the bridge priority" "$(ga 2)" "class 46 entity 1 attr 2 = 4000"
check "and the designated root" "$(ga 3)" "class 46 entity 1 attr 3 = 4000021122334455"
# The OLT cannot change it: Set, Create and Delete of class 46 are refused,
# the entity is untouched and no row is added.
printf '0e77480a002e0001%s%060d00000028%08d\n' 4000 0 0 > /tmp/keys-me46-set.txt
printf '0e78440a002e0005%064d00000028%08d\n' 0 0 > /tmp/keys-me46-create.txt
printf '0e79460a002e0001%064d00000028%08d\n' 0 0 > /tmp/keys-me46-delete.txt
for f in set create delete; do
	$Q cli/build/omcli --inject-file /tmp/keys-me46-$f.txt > /dev/null 2>&1
done
wait_count /tmp/keys-10.log "-> not supported (the ONU creates it" 3 10
check "an OLT Set, Create and Delete of class 46 are refused" \
      "$(grep -c -- '-> not supported (the ONU creates it' /tmp/keys-10.log)" "3"
check "no class 46 added by the Create, none lost to the Delete" "$(inst 46)" "1,"
check "the refused Set did not write" "$(ga 2)" "class 46 entity 1 attr 2 = 4000"
# A respawned omcid resumes with it: the row is in the snapshot. Killed, not
# stopped, as a crash is (a clean exit is not what a respawn follows).
kill -9 "$pid" 2>/dev/null; wait "$pid" 2>/dev/null
RUN_ARGS="-m /tmp/keys-mac -g /tmp/keys-gpon -s 5"
run /tmp/keys-10b.log
check "the respawn resumed" "$(grep -c 'snapshot loaded' /tmp/keys-10b.log)" "1"
check "class 46 is there after the resume" "$(inst 46)" "1,"
check "with the derived values (port 9 is the one left on bridge 1)" "$(ga 5)" "class 46 entity 1 attr 5 = 01"
# Deleting the profile removes it.
printf '0e7a460a002d0001%064d00000028%08d\n' 0 0 > /tmp/keys-bs-delete.txt
$Q cli/build/omcli --inject-file /tmp/keys-bs-delete.txt > /dev/null 2>&1
wait_count /tmp/keys-10b.log "deleted" 1 10
check "a Delete of class 45 takes class 46 with it" "$(inst 45)$(inst 46)" ""
stop
RUN_ARGS=

# A PPTP-only ONU still builds its bridge. ISP1 session (a PPTP Ethernet UNI
# port and a VEIP port) against the traced daemon, once whole with the VEIP
# and once without the Create of the VEIP port (the OLT of a PPTP-only ONU
# makes none), with and without OMCI_VEIP=0: the connections of the PPTP port
# are built either way.
CAPS=020000ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00000000000000010000000300000002ffffffff000000000000001000000040000000800000000800000000000000100000000f00000440
FIX=../../test/fixtures
printf 'state 5 (O5)\nonu_id 26\nsn 4f44495400000001\neqd multiframe 0 inframe 0\nploam ds_rx 0 us_tx 0\nalloc_ids 5 282 794 1050 1306 538\n' > /tmp/keys-gpon
# the session without the bridge port whose termination point is the VEIP
# (class 47, termination point type 11)
awk '!(substr($0, 9, 4) == "002f" && substr($0, 23, 2) == "0b")' "$FIX/omci-session-isp1.txt" > /tmp/keys-session-pptp.txt
bdg() {   # bdg <session> <odi.conf text> <log>: the bridge connections the session builds
	cp "$FIX/omci-store-isp1.xml" /var/config/lastgood.xml
	printf '%s' "$2" > /var/config/odi.conf
	: > "$3"
	$Q respond/build/omcid-drvtrace -a -w 6 -c "$CAPS" -g /tmp/keys-gpon > "$3" 2>&1 &
	pid=$!
	omcid_up "$3"
	$Q cli/build/omcli --inject-file "$1" > /dev/null 2>&1
	settled "$3"
	omcid_stop "$pid"
	# one line per ingress and GEM port a rebuild plans: the VEIP port is
	# merged into the service of the UNI one, so it adds no cmd 51
	grep -c '\] bdgconn ingress .* planned$' "$3"
}
whole=$(bdg "$FIX/omci-session-isp1.txt" "" /tmp/keys-b1.log)
pptp=$(bdg /tmp/keys-session-pptp.txt "" /tmp/keys-b2.log)
pptp_nov=$(bdg /tmp/keys-session-pptp.txt 'OMCI_VEIP=0
' /tmp/keys-b3.log)
if [ "$pptp" -gt 0 ] && [ "$pptp" -lt "$whole" ] && [ "$pptp_nov" = "$pptp" ]; then
	echo "ok    PPTP only: $pptp_nov bridge connections built with OMCI_VEIP=0, the same as with the VEIP present ($whole with the VEIP port)"
else
	echo "FAIL  PPTP only: $pptp_nov connections with OMCI_VEIP=0, $pptp with the VEIP present, $whole with the VEIP port"
	fail=$((fail + 1))
fi
rm -f /var/config/odi.conf

if [ "$fail" -ne 0 ]; then
	echo "$fail check(s) FAILED"
	exit 1
fi
echo "all checks passed"

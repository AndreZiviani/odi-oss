#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-FileCopyrightText: 2026 e3v3se-dev
# SPDX-License-Identifier: GPL-2.0-or-later

# The extended OMCI message set (G.988 Annex A, respond/extmsg.c), which the
# OMCC version reported turns on: what a baseline-only version does (the drop,
# counted), and with 0xb0 every message type this daemon answers, in the format it
# arrived in, with the extended layouts checked byte for byte against the
# shapes of OpenOMCI's omci-lib-go (its *_test.go vectors are frames from
# real OLTs and ONUs). The baseline path runs between the extended ones in
# the same session and stays baseline.
#
# What is checked: an extended Get answers every asked attribute in one
# message where the baseline splits at 25 bytes; Create/Set/Delete,
# MIB reset/upload/upload-next (several entities packed per answer),
# Get all alarms (+next), Sync time, Reboot, Test, the software download
# (one long, unpadded section), malformed lengths and a bad
# CRC (dropped and counted), a repeated extended Set (answered from the
# retransmission cache), and the frames export of a whole extended frame
# (masked and --full).
#
# Run from src/omci, inside the toolchain image (make test-omci-ext):
#   docker run --rm -v "$PWD/../..":/src -w /src/src/omci "$(../../toolchain/image.sh diag)" \
#          sh ext-test.sh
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

log=/tmp/omcid-ext.log
run() {
	rm -f "$log"
	: > "$log"
	$Q respond/build/omcid -d > "$log" 2>&1 &
	pid=$!
	wait_count "$log" "answering as" 1 20
}
stop() { kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; }

# omcc <decimal>: OMCC_VER in the config store, reported (omci-identity.on).
SW=/var/config/omci-identity.on
omcc() {
	sed "s/Value=\"176\"/Value=\"$1\"/" test/cfg_omcc_b0.xml > /var/config/lastgood.xml
	: > "$SW"
}

# answer <tci>: the logged answer to a transaction id, from the byte after
# the time column: omcid logs `-> ` and then the whole frame.
answer() {
	grep -- "^-> $1" "$log" | tail -1 | cut -c4-
}

# inj <frame hex>: inject one frame and wait for omcid to have handled it
# (inject_wait in testlib.sh: the answer, when one is asked for, and the
# omcli reply behind it). An extended frame is header and contents, the CRC
# is filled in by omcli --inject.
inj() {
	inject_wait "$log" "$1"
}

# inj_drop <frame hex>: inject a frame omcid must drop and wait for it to be
# handled: there is no answer to wait for, so a baseline Get of ONT data is
# sent behind it, and omcid takes the queue in order.
SYNC=0
inj_drop() {
	$Q cli/build/omcli --inject "$1" > /dev/null 2>&1
	SYNC=$((SYNC + 1))
	inject_wait "$log" "$(printf 'e%03x490a%s%s%s%060d00000028%08d' "$SYNC" 0100 0000 8000 0 0)"
}

# -------------------------------------------------- a baseline-only version
# No OMCC_VER reported: 0x80.
rm -f /var/config/odi.conf /var/config/lastgood.xml "$SW"
run
# Extended Get of ONU2-G, the vector from omci-lib-go's own tests. It is 16
# bytes: shorter than a baseline frame, so it is the length check that drops
# it, in the order the daemon has always used.
inj_drop 035e490b010100000002fffc
# A 48-byte frame with the extended device id reaches the identifier check,
# as it always has (omcli fills the trailer and CRC in).
inj_drop "$(printf '035e490b01010000fffc%060d00000028%08d' 0 0 | sed 's/^\(....49\)0b/\10b/')"
check "0x80: the extended frames are answered nothing" \
      "$(grep -c '^-> 035e' "$log")" "0"
check "0x80: and counted as a device-identifier drop" \
      "$(grep -c 'event=rx_reject reason=devid .* devid=11' "$log")" "1"
check "0x80: omcli state shows a length drop and the devid drop" \
      "$($Q cli/build/omcli state 2>&1 | grep -a '^rx dropped')" \
      "rx dropped : length 1  devid 1  crc 0  (trailer odd, answered: 0)"
check "0x80: no extended startup line" \
      "$(grep -c 'extended message set: accepted' "$log")" "0"
# A baseline Get asking the same attributes still splits at 25 bytes.
inj "$(printf '035e490a01010000fffc%060d00000028%08d' 0 0)"
check "0x80: the baseline Get is answered, and splits at 25 bytes" \
      "$(answer 035e | cut -c17-18)/$(answer 035e | cut -c19-22)/$(printf '%s' "$(answer 035e)" | wc -c)" \
      "09/f800/96"
stop

# Which versions offer the extended set: G.988 9.1.2 has 0x96 and 0xb0 to 0xb4
# with it, and 0x86 and 0xa0 to 0xa3 without. 176 stored but not reported (no
# omci-identity.on) is 0x80 on the wire, so it stays off too.
for v in 134:0 150:1 160:0 163:0 176:1 180:1; do
	omcc "${v%:*}"
	run
	inj_drop 035e490b010100000002fffc
	check "OMCC_VER ${v%:*}: extended Get answered ${v#*:} time(s)" \
	      "$(grep -c '^-> 035e290b' "$log")/$(grep -c 'extended message set: accepted' "$log")" "${v#*:}/${v#*:}"
	stop
done
omcc 176
rm -f "$SW"
run
inj_drop 035e490b010100000002fffc
check "OMCC_VER 176 stored, identity switch off: dropped, as 0x80 is reported" \
      "$(grep -c '^-> 035e' "$log")/$(grep -c 'extended message set: accepted' "$log")" "0/0"
stop

# ------------------------------------------- classes omcid does not model
# 350 and 373 are modelled as the private entities the ONU creates, 352 is
# not. The keys that change what an unknown class gets work in this format.
omcc 176
run
for m in 'd965480b015e00000003200002:000100' 'd96b440b016000010000:000104' \
	 'd967490b01600001000280 00:000704000000000000' \
	 'd968490b015e000000022000:00080020000000000002'; do
	inj "$(printf '%s' "${m%:*}" | tr -d ' ')"
	check "a private or unknown class, no key set: ${m%:*}" \
	      "$(answer "$(printf '%s' "$m" | cut -c1-4)" | cut -c17-$((16 + $(printf '%s' "${m#*:}" | wc -c))))" "${m#*:}"
done
stop
printf 'OMCI_UNKNOWN_ME_OK=1\nOMCI_PRIVATE_ME=0\n' > /var/config/odi.conf
run
for m in 'd965480b015e00000003200002:000100' 'd96b440b016000010000:000100' \
	 'd96c460b016000010000:000100' 'd967490b016000010002 8000:000700000000000000'; do
	inj "$(printf '%s' "${m%:*}" | tr -d ' ')"
	check "OMCI_UNKNOWN_ME_OK=1: ${m%:*}" \
	      "$(answer "$(printf '%s' "$m" | cut -c1-4)" | cut -c17-$((16 + $(printf '%s' "${m#*:}" | wc -c))))" "${m#*:}"
done
stop
printf 'OMCI_FIXED_ME=352:0x0011aa\n' > /var/config/odi.conf
run
inj d967490b0160000100028000
check "OMCI_FIXED_ME: a Get of the class has the bytes behind the three masks" \
      "$(answer d967 | cut -c17-40)" "000a008000000000000011aa"
stop
rm -f /var/config/odi.conf

# -------------------------------------------------------- 0xb0, the full set
omcc 176
run
check "0xb0: the startup says so" \
      "$(grep -c 'extended message set: accepted (OMCC_VER 176,' "$log")" "1"

# ------------------------------------------------------- Get, long in one
# ONU2-G (257) attributes 1-14, 42 bytes: the baseline answer is result 9
# with the first 25 and the rest named in the failed mask; the extended one
# carries all of them.
inj 035e490b010100000002fffc
a=$(answer 035e)
check "ext Get: the answer is extended, AK set, device id 0x0b" \
      "$(printf '%s' "$a" | cut -c5-8)" "290b"
check "ext Get: class and instance echoed" \
      "$(printf '%s' "$a" | cut -c9-16)" "01010000"
check "ext Get: the contents length is 49 (result, mask, two masks, 42 values)" \
      "$(printf '%s' "$a" | cut -c17-20)" "0031"
check "ext Get: result 0, the asked mask answered, no masks set" \
      "$(printf '%s' "$a" | cut -c21-34)" "00fffc00000000"
check "ext Get: 42 bytes of values follow, the frame is 63 bytes" \
      "$(printf '%s' "$a" | wc -c)" "126"
check "ext Get: the request is logged as extended" \
      "$(grep -c '^<- get .*\[ext\]$' "$log")" "1"

# -------------------------------------------------------------- Get next
# Class 309 (ACL) instance 1, two 24-byte rows, one extended Set each: a
# Set names one row of a table (G.988 A.2.5). Its attribute 2 is
# a table: the Get reports the length, the Get-Next walks it, and the
# extended chunk is the whole table in one answer.
padrow() {
	_r=$1
	while [ "${#_r}" -lt 48 ]; do _r="${_r}0"; done
	printf '%s' "$_r"
}
# The stored row (control word 00: what a Get reads back), and the same row
# as a Set writes it: control word 4000 says "write", the key and the data
# follow (tables-test.sh builds its rows the same way).
R1=$(padrow 000100fa0064e0000001e00000ff)
R2=$(padrow 000200fa0064e0000002e00000ff)
W1="4001${R1#????}"
W2="4002${R2#????}"
inj "0101440b013501000000"                      # Create 309/1, no values
check "ext Create: result 0 in a one-byte answer" \
      "$(answer 0101 | cut -c17-22)" "000100"
inj "0102480b01350100001a0200$W1"
# The second has 24 bytes past its row, which would read as a third one.
inj "0106480b0135010000320200$W2$(padrow 4003)"
check "ext Set: one row a message, what follows it is ignored" \
      "$(answer 0106 | cut -c17-22)" "000100"
check "ext Set: the first row stored" \
      "$(answer 0102 | cut -c17-22)" "000100"
check "ext Set: the log names the mask" \
      "$(grep -c '^-> set mask 0200' "$log")" "2"
inj "0103490b0135010000020200"
check "ext Get of the table: result 0, mask 0200, no error masks, 48 bytes of table" \
      "$(answer 0103 | cut -c17-42)" "000b0002000000000000000030"
inj "01045a0b01350100000402000000"
check "ext Get-Next: one chunk carries the whole 48-byte table" \
      "$(answer 0104 | cut -c17-22)/$(answer 0104 | cut -c23-122)" \
      "003300/0200${R2}${R1}"

# A baseline Get next of the table that Get primed takes baseline chunks: 29
# bytes and then the other 19, nothing cut off.
for s in 0 1; do
	inj "$(printf '0107%s0a013501000200000%d%056d00000028%08d' 5a "$s" 0 0 | sed "s/^0107/010$((7 + s))/")"
done
check "baseline Get next after an extended Get: the table in two chunks" \
      "$(answer 0107 | cut -c17-22)$(answer 0107 | cut -c23-80)/$(answer 0108 | cut -c17-22)$(answer 0108 | cut -c23-60)" \
      "000200$(printf '%s' "$R2$R1" | cut -c1-58)/000200$(printf '%s' "$R2$R1" | cut -c59-96)"

# ------------------------------------------------------ the baseline frame
# A baseline Get in the same session is still baseline: 48 bytes, no [ext].
inj "$(printf '0105490a01010000fffc%060d00000028%08d' 0 0)"
a=$(answer 0105)
check "baseline Get in the same session: 48 bytes, device id 0x0a" \
      "$(printf '%s' "$a" | cut -c5-8)/$(printf '%s' "$a" | wc -c)" "290a/96"
check "baseline Get: result 9, split at 25 bytes (as under 0x80)" \
      "$(printf '%s' "$a" | cut -c17-22)" "09f800"
check "baseline Get: not logged as extended" \
      "$(grep -c '^<- get .*tci 261 ' "$log")" "1"

# --------------------------------------------------------------- Set, long
# Large string (157) instance 1: a Create with nothing, then one extended
# Set carrying all four 26-byte parts (104 bytes; a baseline Set carries
# one).
inj 0110440b009d01000000
inj "0111480b009d0100006a7800$(printf '%052d%052d%052d%052d' 0 0 0 0)"
check "ext Set of 104 bytes in one message: stored" \
      "$(answer 0111 | cut -c17-22)" "000100"
inj "0112490b009d010000027800"
check "ext Get: the four parts come back in one answer, 100 value bytes" \
      "$(answer 0112 | cut -c17-20)/$(answer 0112 | cut -c35-38)" "006b/0000"

# --------------------------------------------------------------- Set table
# Message type 29, which only the extended set has: the mask of one table and
# as many rows as the message holds. A row does what it does in a Set of one
# row: add, replace the row with the same filter, or delete it (all ones).
# The contents of an instance of class 171, by a Get and one Get next (which
# holds the first 1963 bytes).
table171() {   # table171 <tci of the Get, 3 digits> <instance>
	inj "${1}0490b00ab${2}00020400"
	inj "${1}15a0b00ab${2}000404000000"
	answer "${1}1" | sed 's/^.\{26\}//; s/.\{8\}$//'
}
sync_now() {   # sync_now <tci>: MIB data sync, as the OLT reads it
	inj "${1}490b0002000000028000"
	echo $((0x$(answer "$1" | cut -c35-36)))
}
TA=f8000000f8000000000f000000000320
TB=f800000080fa8000400f000000080fa4
TC=f8000000812c0000400f0000000812c4
TA2=f8000000f8000000000f000000000640
TBDEL=f800000080fa8000ffffffffffffffff
inj 0501440b00ab00010003020101
s0=$(sync_now 0502)
inj "05035d0b00ab000100320400$TA$TB$TC"
check "Set table: three rows in one message, result 0 in a one-byte answer" \
      "$(answer 0503 | cut -c5-22)/$(grep -c '^-> set mask 0400, 3 row(s)$' "$log")" \
      "3d0b00ab0001000100/1"
check "Set table: one change of the MIB, not one a row" "$(($(sync_now 0504) - s0))" "1"
check "Set table: the three rows are in the table" "$(table171 051 0001)" "$TC$TB$TA"
inj "05035d0b00ab000100320400$TA$TB$TC"
check "Set table: a repeat is answered from the cache and changes nothing" \
      "$(grep -c 'retransmission, answer repeated' "$log")/$(($(sync_now 0505) - s0))" "1/1"
inj "05065d0b00ab000100220400$TBDEL$TA2"
check "Set table: a delete row and a replacement in one message" \
      "$(answer 0506 | cut -c17-22)/$(table171 052 0001)" "000100/$TC$TA2"
s0=$(sync_now 0507)
inj "05085d0b00ab000100130c0000$TA"
inj "05095d0b00ab000100030800""00"
inj "050a5d0b00ab000100220000$TA$TB"
inj "050b5d0b00ab000100110400${TA%??}"
inj 050c5d0b00ab00010000
check "Set table: two attributes, one that is no table, none, half a row, no mask: parameter error" \
      "$(for t in 0508 0509 050a 050b 050c; do answer $t | cut -c17-22; done | tr '\n' ' ')" \
      "000103 000103 000103 000103 000103 "
check "and nothing of them is stored or counted" \
      "$(table171 053 0001)/$(($(sync_now 050d) - s0))" "$TC$TA2/0"
inj 05175d0b00ab000700020400
check "Set table with no row: parameter error, and no instance added" \
      "$(answer 0517 | cut -c17-22)/$(($(sync_now 0518) - s0))" "000103/0"
inj "050e5d0b015f000100120400$TA"
check "Set table of a class omcid does not have: unknown entity" \
      "$(answer 050e | cut -c17-22)" "000104"
# The store holds 255 rows in all. Two messages of 100 fit; a third does not,
# and none of its rows is kept, nor the instance it would have added.
rows() { i=0; while [ "$i" -lt 100 ]; do printf 'f8000000%04x0000400f000000080fa4' $((0x8000 + $1 * 100 + i)); i=$((i + 1)); done; }
inj "050f5d0b00ab000206420400$(rows 0)"
inj "05105d0b00ab000206420400$(rows 1)"
s0=$(sync_now 0511)
before=$(table171 054 0002)
inj "05125d0b00ab000206420400$(rows 2)"
inj "05135d0b00ab000306420400$(rows 2)"
check "Set table past the room of the MIB: processing error, twice" \
      "$(answer 050f | cut -c17-22)$(answer 0510 | cut -c17-22)/$(answer 0512 | cut -c17-22)$(answer 0513 | cut -c17-22)" \
      "000100000100/000101000101"
check "and the table is as it was, all 200 rows, and nothing counted" \
      "$([ "$(table171 055 0002)" = "$before" ] && echo same) $((0x$(answer 0550 | cut -c35-42))) $(($(sync_now 0514) - s0))" "same 3200 0"
inj 0515440b00ab00030003020101
check "and the instance of the refused one is free for a Create" "$(answer 0515 | cut -c17-22)" "000100"
# The class of a password: what the message carried is masked in the export.
inj "05165d0b009d010000044000ffee"
check "Set table: a class with secrets is masked in omcli frames" \
      "$($Q cli/build/omcli frames 2>&1 | grep -c -- '05165d0b009d010000044000ffee')/$($Q cli/build/omcli frames --full 2>&1 | grep -c -- '05165d0b009d010000044000ffee')" "0/1"
check "Set table is not an unknown message type" "$(grep -c '^event=unknown_msg type=29' "$log")" "0"

# ------------------------------------------------------- MIB reset/upload
inj 01134f0b000200000000
check "ext MIB reset: result 0" "$(answer 0113 | cut -c17-22)" "000100"
inj 01144d0b000200000000
n=$(grep '^-> [0-9]* upload records' "$log" | tail -1 | sed 's/^-> \([0-9]*\) upload records.*/\1/')
check "ext MIB upload: all 385 records" "$n" "385"
# The count announced is of the Next commands, and each takes one packed
# answer: the OLT asks for 0, 1, 2 ... up to it.
cmds=$((0x$(answer 0114 | cut -c21-24)))
check "ext MIB upload: the count announced is of packed answers" \
      "$(test "$cmds" -gt 1 && test "$cmds" -lt 20 && echo yes)" "yes"

# records <contents hex>: the entity blocks of a packed answer, walked by
# their own lengths (the values alone: class, instance and mask are not
# counted), one line each in the 32 bytes a baseline Next answers with.
records() {
	awk -v s="$1" '
	function hex(h,   i, v) {
		for (i = 1; i <= length(h); i++)
			v = v * 16 + index("123456789abcdef", substr(h, i, 1))
		return v
	}
	BEGIN {
		while (length(s) >= 16) {
			n = 12 + 2 * hex(substr(s, 1, 4))
			if (length(s) < 4 + n || n > 64) { print "bad length"; exit }
			r = substr(s, 5, n)
			while (length(r) < 64) r = r "00"
			print r
			s = substr(s, 5 + n)
		}
		if (length(s)) print "left over"
	}'
}
: > /tmp/ext-records
i=0
while [ "$i" -lt "$cmds" ] && [ "$i" -lt 40 ]; do
	tci=$(printf '1e%02x' "$i")
	inj "${tci}4e0b000200000002$(printf %04x "$i")"
	a=$(answer "$tci")
	records "$(printf '%s' "$a" | cut -c21-$((20 + 2 * 0x$(printf '%s' "$a" | cut -c17-20))))" \
		>> /tmp/ext-records
	i=$((i + 1))
done
inj "1eff4e0b000200000002$(printf %04x "$cmds")"
check "ext upload-next: past the last answer the contents are empty" \
      "$(answer 1eff | cut -c9-20)/$(printf "%s" "$(answer 1eff)" | wc -c)" "000200000000/28"
check "ext upload-next: the last answer closes the upload" \
      "$(grep -c 'event=mib_upload_end entities=385 ' "$log")" "1"
# omcli state names the identity attributes the upload gave the OLT: read from
# every block of a packed answer.
check "ext upload-next: the identity attributes given are recorded" \
      "$($Q cli/build/omcli state 2>&1 | grep -a '^olt read' | sed 's/.* upload=//')" \
      "serial,vendor_id,equipment_id,product_code,hw_version,sw_version,omcc_version,loid,loid_password"
# The same upload read with baseline Nexts: the same records, in order. ONU2-G
# holds the uptime, which moves between the two, so it is left out.
i=0
while [ "$i" -lt "$n" ]; do
	printf '%04x4e0a00020000%04x%060d0000002800000000\n' $((0x2000 + i)) "$i" 0
	i=$((i + 1))
done > /tmp/ext-baseline
$Q cli/build/omcli --inject-file /tmp/ext-baseline > /dev/null 2>&1
sync_send "$log"
sed -n 's/^-> 2[01]..2e0a00020000\(.\{64\}\).*/\1/p' "$log" > /tmp/ext-baseline
sed -i 's/^\(0101000007fc.\{12\}\).\{8\}/\1--------/' /tmp/ext-records /tmp/ext-baseline
check "a baseline upload of the same MIB is one record a command" \
      "$(wc -l < /tmp/ext-baseline | tr -d ' ')" "$n"
check "ext upload-next: the packed answers hold the same records, each once, in order" \
      "$(cmp /tmp/ext-records /tmp/ext-baseline 2>&1 && echo same)" "same"

# ------------------------------------------------- refusals, whole answers
# A refused Get still has its three masks and a refused Get next its one: an
# extended answer is not padded like a baseline one, so a lone result code
# would be a truncated frame to the OLT.
inj 0118490bfff0000000028000
check "ext Get of an unknown class: result 4 and three empty masks" \
      "$(answer 0118 | cut -c17-34)" "000704000000000000"
inj 01195a0b01000000000480000000
check "ext Get next for a table no Get asked for: result 3 and an empty mask" \
      "$(answer 0119 | cut -c17-26)" "0003030000"

# Messages a real OLT sends in this format: the attributes it has no value for
# are not there.
inj 890b440b0128010100020007
check "a real OLT: Create of class 296" "$(answer 890b | cut -c5-22)" "240b01280101000100"
inj da17440b010c0002000b02f0800103800100000000
check "a real OLT: Create of a GEM port CTP without its last attributes" \
      "$(answer da17 | cut -c5-22)" "240b010c0002000100"
inj 011b490b010c00020002fa00
check "and the six it does carry are held as they came" \
      "$(answer 011b | cut -c17-56)" "001200fa000000000002f0800103800100000000"
inj 8907440b0124010400020013
check "a real OLT: Create of class 292" "$(answer 8907 | cut -c5-22)" "240b01240104000100"
inj d965480b015e00000003200002
check "a real OLT: Set of class 350" "$(answer d965 | cut -c5-22)" "280b015e0000000100"

# Create of ANI-G, which the ONU makes itself: ignored and answered success, with
# no execution mask, as any extended Create that is not a parameter error.
inj "011a440b01078001000100"
check "ext Create of an entity the ONU creates: result 0 alone" \
      "$(answer 011a | cut -c17-22)" "000100"

# ---------------------------------------------- alarms, sync time, reboot
inj 01204b0b00020000000100
check "ext Get all alarms: count in a two-byte answer" \
      "$(answer 0120 | cut -c17-22)" "000200"
inj 01214c0b0002000000020001
check "ext Get all alarms next with no alarms: empty contents" \
      "$(answer 0121 | cut -c17-20)/$(printf "%s" "$(answer 0121)" | wc -c)" "0000/28"
inj "0122580b01000000000707e20c0101301b"
check "ext Sync time: result 0, no offset" "$(answer 0122 | cut -c17-24)" "00020000"
inj 0123590b01000000000100
check "ext Reboot of ONU-G (not accepted by policy): result 2" \
      "$(answer 0123 | cut -c17-22)" "000102"
check "ext Reboot: the daemon is still there" \
      "$($Q cli/build/omcli state 2>&1 | grep -c '^onu state')" "1"

# ------------------------------------------------------------------- Test
inj "0124520b01078001000100"
check "ext Test of ANI-G: the response is extended, result 0" \
      "$(answer 0124 | cut -c5-8)/$(answer 0124 | cut -c17-22)" "320b/000100"
check "ext Test: the Test Result is still baseline (autonomous, by policy)" \
      "$(grep -c '^-> test result: ' "$log")/$(grep -c '^-> [0-9a-f]*1b0b' "$log")" "1/0"

# ------------------------------------------------------- software download
# A 100-byte image (0x00 to 0x63), its CRC-32 the same the swdl suite uses
# (ITC-T I.363.5: f2653e82), in ONE extended window of ONE 100-byte section:
# an extended section is not padded to a fixed width.
inj "0130530b0007000100080000000064010001"
check "ext Start: result 0, the window granted, zero instances" \
      "$(answer 0130 | cut -c17-24)" "00030000"
data=$(python3 -c "print(''.join('%02x' % i for i in range(100)))")
inj "0131540b00070001006500$data"
check "ext Download section: 100 bytes accepted, result 0" \
      "$(answer 0131 | cut -c17-24)" "00020000"
inj "0132550b00070001000bf2653e8200000064010001"
check "ext End: CRC matches, result 0" "$(answer 0132 | cut -c17-24)" "00020000"
check "ext End: the log says the image is discarded" \
      "$(grep -c 'crc olt f2653e82 ours f2653e82: ok; the image is discarded' "$log")" "1"
# ------------------------------------- a download in two formats at once
# The buffer of an extended download is 16 sections of 1965 bytes, and the
# section number of a baseline frame goes to 255: one past the window granted
# is refused, not written behind the buffer. The same image in baseline
# sections of the extended download is then taken, each at its 31 bytes.
bsec() {
	inj "$(printf '%s%s0a00070001%s%-62.62s00000028%08d' "$1" "$2" "$3" "$4" 0 | tr ' ' 0)"
}
# A baseline download first: 100 bytes do not fit a section of 31, and cutting
# them would only show as a bad CRC at the End.
bsec 0144 53 03 00000064010001
check "baseline Start: accepted" "$(answer 0144 | cut -c17-20)" "0003"
inj "0145540b00070001006500$data"
check "a long extended section of a baseline download: refused" \
      "$(answer 0145 | cut -c17-24)" "00020100"
# Then the extended one.
inj "0140530b000700010008ff00000064010001"
check "ext Start asking for 256 sections: 16 granted" \
      "$(answer 0140 | cut -c17-24)" "0003000f"
bsec 0141 54 ff "$data"
check "a baseline section past the window of an extended download: refused" \
      "$(answer 0141 | cut -c17-20)" "01ff"
for s in 0 1 2; do
	$Q cli/build/omcli --inject "$(printf '020%d140a000700010%d%s0000002800000000' "$s" "$s" \
		"$(printf '%s' "$data" | cut -c$((s * 62 + 1))-$((s * 62 + 62)))")" > /dev/null 2>&1
done
bsec 0142 54 03 "$(printf '%s' "$data" | cut -c187-)"
check "baseline sections of an extended download: the window closes" \
      "$(answer 0142 | cut -c17-20)" "0003"
inj "0143550b00070001000bf2653e8200000064010001"
check "and its CRC matches" "$(answer 0143 | cut -c17-24)" "00020000"
inj 0133560b00070001000100
check "ext Activate image 0: reported only" "$(answer 0133 | cut -c17-22)" "000100"

# ------------------------------------------------- a repeat, from the cache
inj "0134480b010000000003020080"
inj "0134480b010000000003020080"
check "a repeated extended Set: answered twice, with the same frame" \
      "$(grep -c '^-> 0134280b' "$log")/$(grep '^-> 0134280b' "$log" | sort -u | wc -l)" "2/1"
check "the repeat is logged as one (and the one of Set table, above)" \
      "$(grep -c 'retransmission, answer repeated' "$log")" "2"

# The same id and first bytes with more behind them is another request: the
# instance is there by then.
inj 0150440b01aa000300080000000000000005
inj 0150440b01aa0003001000000000000000050000000000000006
check "a longer Create with the same id is no repeat: instance exists" \
      "$(answer 0150 | cut -c17-22)" "000107"

# A request longer than any baseline one: Set of every attribute of class 148,
# 103 bytes of contents, with whatever follows the checksum ignored.
inj 0151440b009400010000
long="0152480b009400010067f80001$(printf '61%.0s' 1 2 3 4 5)$(printf '%0190d' 0)"
inj "$long"
check "a Set of 103 bytes is taken whole" "$(answer 0152 | cut -c1-22)" "0152280b00940001000100"

# The stick writes over the last four bytes of a received frame, so the checksum
# of a message that fills the frame is lost: taken all the same. One that ends
# before those four bytes still has its checksum, and a wrong one is dropped.
body="$(printf '61%.0s' 1 2 3 4 5)$(printf '%0190d' 0)"
$Q cli/build/omcli --inject-raw "0153480b009400010067f80001${body}cd24b0ed" > /dev/null 2>&1
inj 0154440b009400020000
check "a message that fills the frame is taken without its checksum" \
      "$(answer 0153 | cut -c1-22)" "0153280b00940001000100"

# ------------------------------------------------------------- malformed
# A good frame with its CRC broken: dropped, counted as crc.
inj_drop_raw() {
	$Q cli/build/omcli --inject-raw "$1" > /dev/null 2>&1
	SYNC=$((SYNC + 1))
	inject_wait "$log" "$(printf 'e%03x490a%s%s%s%060d00000028%08d' "$SYNC" 0100 0000 8000 0 0)"
}
inj_drop_raw 035e490b010100000002fffcdeadbeef
# Declared length past the frame.
inj_drop_raw 035e490b01010000ffff00000000
# 52 bytes of message in a frame of 56: the checksum is there, and wrong.
inj_drop_raw "0155480b009400010026f80001$(printf '%070d' 0)deadbeefcd24b0ed"
# A device id that is neither format (short, so the length check comes first,
# as it always has).
inj_drop_raw 035e490c010100000002fffc00000000
check "the malformed frames are counted per reason: two lengths, two CRC" \
      "$($Q cli/build/omcli state 2>&1 | grep -a '^rx dropped')" \
      "rx dropped : length 2  devid 0  crc 2  (trailer odd, answered: 0)"

# --------------------------------------------------------------- the export
inj 0203490b010100000002fffc
a=$(answer 0203)
full=$($Q cli/build/omcli frames --full 2>&1 | grep -- '-> 0203290b' | tail -1)
check "omcli frames --full carries the whole extended answer" \
      "$(printf '%s' "$full" | sed 's/^[0-9.]* -> //' | wc -c)" \
      "$(printf '%s' "$a" | wc -c)"
# ONU-G (256) attributes 10 and 11 are masked by identity (the logical ONU id
# and password): an extended Get of them shows eeee in the masked list and
# the stored bytes under --full.
inj "0204490b0100000000020060"
masked=$($Q cli/build/omcli frames 2>&1 | grep -- '-> 0204290b' | tail -1 | sed 's/^[0-9.]* -> //')
check "omcli frames masks the identity attributes of an extended answer" \
      "$(printf '%s' "$masked" | cut -c35-42)" "eeeeeeee"
check "and the masked answer's CRC is removed" \
      "$(printf '%s' "$masked" | rev | cut -c1-8 | rev)" "00000000"
full2=$($Q cli/build/omcli frames --full 2>&1 | grep -- '-> 0204290b' | tail -1 | sed 's/^[0-9.]* -> //')
check "omcli frames --full keeps the values and the CRC" \
      "$(printf '%s' "$full2" | cut -c35-42)" "00000000"
check "omcli frames --full: the CRC is there" \
      "$(test "$(printf '%s' "$full2" | rev | cut -c1-8 | rev)" != "00000000" && echo yes)" "yes"

# ------------------------------------------------ SIGHUP: the version changed
# OMCC_VER is an identity key: SIGHUP re-reads it and re-registers, so the OLT
# learns the new version, and the extended set goes off and on with it.
omcc 160
kill -HUP "$pid"
wait_count "$log" 'event=reload changed=identity' 1 10
check "SIGHUP: OMCC_VER 160 re-registers" \
      "$(grep -c 'event=reload changed=identity action=reregister keys=OMCC_VER' "$log")" "1"
inj_drop 0205490b010100000002fffc
check "SIGHUP: under a 0xa_ version the extended frame is dropped" \
      "$(grep -c '^-> 0205' "$log")" "0"
omcc 176
kill -HUP "$pid"
wait_count "$log" 'event=reload changed=identity' 2 10
inj 0206490b010100000002fffc
check "SIGHUP: back under 0xb0, the extended Get is answered" \
      "$(answer 0206 | cut -c17-20)" "0031"

stop

# ----------------------------------------------- own line settings, end to end
# ODI_OWN_LINE=1, set with the real flash script: OMCC_VER and the VLAN keys
# are kept in odi.conf, the XML stays byte for byte as it was, and omcid
# answers the OLT with the own version.
FLASH=../../rootfs/skeleton/etc/scripts/flash
fl() { TMPDIR_=/tmp sh "$FLASH" "$@" > /dev/null; }
rm -f /var/config/odi.conf /var/run/omcid-mib.snap
omcc 128
cp /var/config/lastgood.xml /tmp/lastgood.was
fl set ODI_OWN_LINE 1
fl set OMCC_VER 176
fl set VLAN_CFG_TYPE 1 VLAN_MANU_MODE 1 VLAN_MANU_TAG_VID 77 VLAN_MANU_TAG_PRI 0
check "own line: lastgood.xml is byte for byte unchanged" \
      "$(cmp -s /var/config/lastgood.xml /tmp/lastgood.was && echo same)" "same"
run
check "own line: the startup takes the own version" \
      "$(grep -c 'extended message set: accepted (OMCC_VER 176,' "$log")" "1"
inj 0e01490b010100000002fffc
check "own line: the extended Get is answered" "$(answer 0e01 | cut -c17-20)" "0031"
# A baseline Get of ONU2-G attribute 2 (mask 0x4000): OMCC version.
inj "$(printf '0e02490a01010000%s%060d00000028%08d' 4000 0 0)"
check "own line: ONU2-G answers OMCC version 0xb0" "$(answer 0e02 | cut -c17-24)" "004000b0"
check "own line: the manual VLAN is the own one" \
      "$($Q cli/build/omcli vlan 2>&1 | grep -a '^manual tag')" "manual tag  applied: vid 77 pri 0"
# Off: the store values apply again, as a normal settings change.
fl set ODI_OWN_LINE 0
kill -HUP "$pid"
wait_count "$log" 'event=reload changed=identity' 1 10
check "own line off: SIGHUP re-registers with the version of the store" \
      "$(grep -c 'event=reload changed=identity action=reregister keys=OMCC_VER' "$log")" "1"
inj "$(printf '0e03490a01010000%s%060d00000028%08d' 4000 0 0)"
check "own line off: ONU2-G answers 0x80" "$(answer 0e03 | cut -c17-24)" "00400080"
stop
rm -f /var/config/odi.conf /tmp/lastgood.was
omcc 176

# ------------------------------------------------------ alarms, two in one
# The host link down and the received power low (omcid-drvtrace, as in
# alarms-test.sh): two entities with an alarm, one packed answer. The count
# announced is of the entities, so 2 (G.988 A.2.10), unlike a MIB upload.
CAPS=020000ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00000000000000010000000300000002ffffffff000000000000001000000040000000800000000800000000000000100000000f00000440
printf 'state 5 (O5)\nonu_id 1\nsn 4f44495400000001\nalloc_ids 0\n' > /tmp/ext-gpon
printf '0\n' > /tmp/ext-link
printf '5 5000\n' > /tmp/omcid-ddm
rm -f /var/run/omcid-mib.snap
mv "$log" "$log.1"
: > "$log"
$Q respond/build/omcid-drvtrace -a -d -c "$CAPS" -g /tmp/ext-gpon -l /tmp/ext-link > "$log" 2>&1 &
pid=$!
omcid_up "$log"
need "$log" '^=> 0000100a000b010180' 10
need "$log" '^=> 0000100a0107800180' 10
inj 03014b0b00020000000100
check "ext Get all alarms: the count is of the two entities" \
      "$(answer 0301 | cut -c17-24)/$(grep -c '^-> 2 entities with alarms' "$log")" "00020002/1"
inj 03024c0b0002000000020000
check "ext Get all alarms next 0: both records, 32 bytes each" \
      "$(answer 0302 | cut -c17-20)/$(answer 0302 | cut -c21-148 | fold -w 64 | cut -c1-10 | sort | tr '\n' ' ')" \
      "0040/000b010180 0107800180 "
inj 03034c0b0002000000020001
check "ext Get all alarms next 1: past the end" \
      "$(answer 0303 | cut -c17-20)/$(printf "%s" "$(answer 0303)" | wc -c)" "0000/28"
stop
rm -f /tmp/omcid-ddm
cat "$log.1" "$log" > "$log.2" && mv "$log.2" "$log"
rm -f /var/config/lastgood.xml "$SW"
# ------------------------------------------------ OMCI_ONU2G_CAPS (odi.conf)
# The five capability numbers of ONU2-G an owner may claim: what a Get and the
# MIB upload answer, baseline and extended, and nothing else. Attributes 6, 7,
# 9, 11 and 13 (mask 06a8).
ODI=/var/config/odi.conf
DEF=0080100040007f003b
CLAIM=0040020020007d0018
ALL='queues=64 schedulers=2 gem=32 connectivity=0x7d qos=0x18'
T=0
# gets: the five values in a baseline and in an extended Get.
gets() {
	T=$((T + 1))
	inj "$(printf '%04x490a01010000%s%060d00000028%08d' $((0x3000 + T)) 06a8 0 0)"
	_b=$(answer "$(printf '%04x' $((0x3000 + T)))" | cut -c23-40)
	T=$((T + 1))
	inj "$(printf '%04x490b01010000000206a8' $((0x3000 + T)))"
	echo "$_b $(answer "$(printf '%04x' $((0x3000 + T)))" | cut -c35-52)"
}
# uploads: the ONU2-G record of attributes 6 to 14 in an extended upload and in
# a baseline one, the uptime blanked, and the record count of the upload.
uploads() {
	T=$((T + 1))
	inj "$(printf '%04x4d0b000200000000' $((0x3000 + T)))"
	_cmds=$((0x$(answer "$(printf '%04x' $((0x3000 + T)))" | cut -c21-24)))
	: > /tmp/caps-records
	_i=0
	while [ "$_i" -lt "$_cmds" ] && [ "$_i" -lt 40 ]; do
		T=$((T + 1))
		inj "$(printf '%04x4e0b000200000002%04x' $((0x3000 + T)) "$_i")"
		_a=$(answer "$(printf '%04x' $((0x3000 + T)))")
		records "$(printf '%s' "$_a" | cut -c21-$((20 + 2 * 0x$(printf '%s' "$_a" | cut -c17-20))))" \
			>> /tmp/caps-records
		_i=$((_i + 1))
	done
	_seq=$(($(grep -n '^0101000007fc' /tmp/caps-records | cut -d: -f1) - 1))
	_ext=$(grep '^0101000007fc' /tmp/caps-records)
	T=$((T + 1))
	inj "$(printf '%04x4d0a00020000%064d00000028%08d' $((0x3000 + T)) 0 0)"
	T=$((T + 1))
	inj "$(printf '%04x4e0a00020000%04x%060d00000028%08d' $((0x3000 + T)) "$_seq" 0 0)"
	_base=$(answer "$(printf '%04x' $((0x3000 + T)))" | cut -c17-80)
	for _r in "$_ext" "$_base"; do
		printf '%s ' "$(printf '%s' "$_r" | sed 's/^\(.\{24\}\).\{8\}/\1--------/' | cut -c1-46)"
	done
	echo "$(wc -l < /tmp/caps-records | tr -d ' ')"
}
REC_DEF=0101000007fc008010010040--------007f00003b0001
REC_CLAIM=0101000007fc004002010020--------007d0000180001
caps() { printf 'OMCI_ONU2G_CAPS=%s\n' "$1" > "$ODI"; }
ignored() { grep -c 'OMCI_ONU2G_CAPS ignored' "$log"; }

rm -f /var/run/omcid-mib.snap /var/run/omcid-resume-decision "$ODI"
omcc 176
run
check "caps unset: Get answers the defaults, both formats" "$(gets)" "$DEF $DEF"
check "caps unset: the upload too, both formats" "$(uploads)" "$REC_DEF $REC_DEF 385"
check "caps unset: nothing logged, nothing in omcli ident" \
      "$(grep -c 'OMCI_ONU2G_CAPS' "$log")$($Q cli/build/omcli ident 2>&1 | grep -c '^onu2g')" "00"

caps "$ALL"
n=0
kill -HUP "$pid"
wait_count "$log" 'event=reload changed=identity' $((n += 1)) 10
check "caps set: SIGHUP re-registers" \
      "$(grep -c 'event=reload changed=identity action=reregister keys=OMCI_ONU2G_CAPS$' "$log")" "1"
check "caps set: and says what is claimed" \
      "$(grep -c 'claimed (OMCI_ONU2G_CAPS, experimental): queues=64 schedulers=2 gem=32 connectivity=0x7d qos=0x18, the limits' "$log")" "1"
check "caps set: Get answers them, both formats" "$(gets)" "$CLAIM $CLAIM"
check "caps set: the upload too, both formats, with as many records" \
      "$(uploads)" "$REC_CLAIM $REC_CLAIM 385"
check "caps set: omcli ident shows them" \
      "$($Q cli/build/omcli ident 2>&1 | grep '^onu2g')" \
      "onu2g caps  queues=64 schedulers=2 gem=32 connectivity=0x7d qos=0x18"

# The limits stay: gem=1 and queues=0 claimed, two GEM ports are created and
# the last upstream queue is still there.
caps 'queues=0 gem=1'
kill -HUP "$pid"
wait_count "$log" 'event=reload changed=identity' $((n += 1)) 10
inj 3f01440b010c0002000b02f0800103800100000000
inj 3f02440b010c0003000b02f1800103800100000000
check "claimed gem=1: a second GEM port CTP is still created" \
      "$(answer 3f01 | cut -c17-22)$(answer 3f02 | cut -c17-22)" "000100000100"
inj "$(printf '3f03490a0115807f8000%060d00000028%08d' 0 0)"
check "claimed queues=0: upstream queue 0x807f still answers" \
      "$(answer 3f03 | cut -c17-18)" "00"
check "a part alone: only those two change" "$(gets)" \
      "0000100001007f003b 0000100001007f003b"

# Saved while omcid is down. A resumed omcid answers the claim the ONU was told
# until the next apply, as for every identity key.
o5() {
	: > "$log"
	$Q respond/build/omcid-drvtrace -a -d -s 5 -c "$CAPS" -g /tmp/ext-gpon -l /tmp/ext-link > "$log" 2>&1 &
	pid=$!
	omcid_up "$log"
}
get9() { inj "$(printf '%s490a01010000%s%060d00000028%08d' "$1" 06a8 0 0)"; answer "$1" | cut -c23-40; }
stop
rm -f /var/run/omcid-mib.snap /var/run/omcid-resume-decision
caps 'gem=32'
o5
inj 3f20440b010c0002000b02f0800103800100000000
kill -9 "$pid"; wait "$pid" 2>/dev/null
caps 'gem=8'
o5
check "resumed after a changed key: it did resume" \
      "$(grep -c 'snapshot loaded, resuming without re-registration' "$log")" "1"
check "resumed after a changed key: still the claim the OLT was told" "$(get9 3f21)" "0080100020007f003b"
check "resumed after a changed key: omcli ident names it" \
      "$($Q cli/build/omcli ident 2>&1 | grep '^not applied')" "not applied OMCI_ONU2G_CAPS (apply.sh omci)"
check "resumed after a changed key: the start-up line says the claim in force" \
      "$(grep 'capabilities claimed' "$log" | sed 's/.*experimental): \([^,]*\),.*/\1/')" "gem=32"
caps 'gem=32,qos=24'
stop
rm -f /var/run/omcid-mib.snap
run
check "restart without a snapshot: the stored claim, commas and decimal" \
      "$(gets)" "0080100020007f0018 0080100020007f0018"

n=0
for bad in 'queues=65536' 'schedulers=256' 'gem=' 'gem=x' 'gem=0x10000' 'gem' \
	   'speed=1' 'gem=1 gem=2' 'gem=32 qos=0x' 'queue=64' 'queues=-1' \
	   "$(printf 'gem=32 %0130d' 0)"; do
	caps "$ALL"
	kill -HUP "$pid"
	wait_count "$log" 'event=reload_done' $((n += 1)) 10
	before=$(ignored)
	caps "$bad"
	kill -HUP "$pid"
	wait_count "$log" 'event=reload_done' $((n += 1)) 10
	check "ignored whole, said once: $bad" "$(($(ignored) - before)) $(gets)" "1 $DEF $DEF"
done

# apply.sh omci-live defers a re-registration, and a bad value is one when a
# claim is running: nothing says the defaults are reported until they are.
caps "$ALL"
kill -HUP "$pid"
wait_count "$log" 'event=reload_done' $((n += 1)) 10
before=$(ignored)
echo "live $pid" > /var/run/omcid-reregister.confirm
caps 'gem=x'
kill -HUP "$pid"
wait_count "$log" 'event=reload_done' $((n += 1)) 10
check "bad value deferred: the claim is still answered, nothing said yet" \
      "$(($(ignored) - before)) $(gets)" "0 $CLAIM $CLAIM"
kill -HUP "$pid"
wait_count "$log" 'event=reload_done' $((n += 1)) 10
check "bad value applied: the defaults, said once" \
      "$(($(ignored) - before)) $(gets)" "1 $DEF $DEF"
stop
: > "$log"
run
check "ignored at start: one line" "$(ignored)" "1"

rm -f "$SW"
caps "$ALL"
stop
run
# With the switch off the version is 0x80, so there is no extended format.
inj "$(printf '3f10490a01010000%s%060d00000028%08d' 06a8 0 0)"
check "switch off: the defaults" "$(answer 3f10 | cut -c23-40)" "$DEF"
check "switch off: omcli ident says not reported" \
      "$($Q cli/build/omcli ident 2>&1 | grep -c '^onu2g caps .*qos=0x18 (not reported)$')" "1"
check "switch off: no claim logged" "$(grep -c 'capabilities claimed' "$log")" "0"
caps 'gem=8'
kill -HUP "$pid"
wait_count "$log" 'event=reload_done' 1 10
check "switch off: a changed claim is not a change" \
      "$(grep -c 'event=reload changed=none action=none' "$log")" "1"
stop
rm -f "$ODI" /var/config/lastgood.xml
[ "$fail" -eq 0 ] || keep_log "$log" ext-test.log
if [ "$fail" -eq 0 ]; then echo "ext-test.sh: all checks passed"; else echo "FAILED ($fail)"; fi
suite_exit

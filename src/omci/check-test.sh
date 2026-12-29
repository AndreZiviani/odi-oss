#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# omcli check (respond/apply_qos.c, qos_check): the MIB against the chip
# state the kernel publishes in /proc/odi_gpon/ponq and /proc/odi_gpon/cam,
# and the kernel's own comparison of the VLAN rules in
# /proc/odi_gpon/classifier. qemu has no kernel of ours, so the files are
# written here, next to the status file -g names, in the shapes
# odi_switch_ponq_show(), odi_gpon_proc_cam_show() and
# odi_switch_classifier_show() print.
#
# Covered: no chip state at all; one T-CONT, its queue and its GEM port in
# both directions matching; and each kind of difference: the Alloc-ID CAM
# row, the T-CONT enable bit, the queue mask, the queue rate, the upstream
# flow (valid bit, GEM port, queue), the downstream GEM CAM row, and a rate
# the OLT sets after the chip was read; VLAN rows that differ, a list that
# stops at a read that timed out, one cut short, and no list at all.
#
# Run from src/omci, inside the toolchain image (make test-omci-check):
#   docker run --rm -v "$PWD/../..":/src -w /src/src/omci "$(../../toolchain/image.sh diag)" \
#          sh check-test.sh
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

D=/tmp/omci-check
rm -rf "$D"
mkdir -p "$D" /var/config
# OMCI_GEM_US_RATE absent until the traffic descriptor case below.
rm -f /var/config/odi.conf
# The kernel's PLOAM list: one Alloc-ID, 1024.
printf 'state 5 (O5)\nalloc_ids 1 1024\n' > "$D/status"

CAPS=020000ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00000000000000010000000300000002ffffffff000000000000001000000040000000800000000800000000000000100000000f00000440

: > /tmp/omcid-check.log
$Q respond/build/omcid -w 12 -c "$CAPS" -g "$D/status" > /tmp/omcid-check.log 2>&1 &
pid=$!
omcid_up /tmp/omcid-check.log

# Nothing provisioned yet (the ONU in O2): our kernel prints no ponq row,
# and the cam holds only its two summary lines. That is an empty chip, not
# an unreadable one; with nothing in the MIB either there is nothing to
# compare.
NOTHING="nothing provisioned yet: the OLT has set up no T-CONT or GEM port"
: > "$D/ponq"
printf 'alloc_cam_valid 0\ngem_cam_valid 0\n' > "$D/cam"
printf 'row 255 ok\nrows_read 256\n' > "$D/classifier"
got=$($Q cli/build/omcli check 2>&1 | tail -1)
check "empty chip, nothing provisioned: says so" "$got" "$NOTHING"
printf 'row 70 differs: expected none, chip rule 1\nrow 255 ok\nrows_read 256\n' > "$D/classifier"
got=$($Q cli/build/omcli check 2>&1 | tail -1)
check "but a VLAN row left over then is counted" "$got" "1 ok, 1 differ"
printf 'row 64 timeout\n' > "$D/classifier"
got=$($Q cli/build/omcli check 2>&1 | tail -1)
check "and so are rows that could not be read" "$got" "0 ok, 0 differ, 1 skipped"
printf 'row 255 ok\nrows_read 256\n' > "$D/classifier"
$Q cli/build/omcli check > /dev/null 2>&1
check "and the status is ok" "$?" "0"
NOREAD="the chip state is not readable (/proc/odi_gpon/ponq and cam: not our kernel, or an older one)"
printf 'gem_cam_valid 0\n' > "$D/cam"
got=$($Q cli/build/omcli check 2>&1 | head -1)
check "a cam without both summary lines: not our kernel" "$got" "$NOREAD"
got=$($Q cli/build/omcli check 2>&1 | tail -1)
check "with status 3" "$got" "% command failed, status 3"
printf 'alloc_cam_valid 0\ngem_cam_valid 0\n' > "$D/cam"
rm -f "$D/ponq"; mkdir "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | head -1)
check "a ponq that cannot be read" "$got" "$NOREAD"
rmdir "$D/ponq"
: > "$D/ponq"; rm -f "$D/cam"; mkdir "$D/cam"
got=$($Q cli/build/omcli check 2>&1 | head -1)
check "a cam that cannot be read" "$got" "$NOREAD"
rmdir "$D/cam"
rm -f "$D/ponq" "$D/cam"

# T-CONT 0x8000 Set to Alloc-ID 1024, then GEM CTP 0x0002: port 1562, on
# that T-CONT, both directions, upstream queue 0x8006 (the frames of
# qemu-test.sh).
for f in 0001440a010680000000000000000000000000000000000000000000000000000000000000000000000000283056d14e \
         0002480a010680008000040000000000000000000000000000000000000000000000000000000000000000288068e530 \
         0003440a010c0002061a80000380060000000000000000000000000000000000000000000000000000000028063a1fc9; do
	inject_wait /tmp/omcid-check.log "$f"
done
settled /tmp/omcid-check.log

got=$($Q cli/build/omcli check 2>&1 | head -1)
check "no chip state: says so, compares nothing" "$got" \
"the chip state is not readable (/proc/odi_gpon/ponq and cam: not our kernel, or an older one)"

# The same empty chip while omcid has set things up: every object differs.
: > "$D/ponq"
printf 'alloc_cam_valid 0\ngem_cam_valid 0\n' > "$D/cam"
got=$($Q cli/build/omcli check 2>&1 | tail -1)
check "empty chip, provisioned MIB: count" "$got" "1 ok, 4 differ"
got=$($Q cli/build/omcli check 2>&1 | grep -c differs)
check "every object shows as differing" "$got" "4"
rm -f "$D/ponq" "$D/cam"

# The chip as the driver leaves it for that provisioning: T-CONT index 0
# (Alloc-ID CAM row 0) with logical queue 0, strict and unlimited, flow 0
# on it, GEM CAM row 0 for the downstream flow; the OMCC's rows as the
# replays leave them.
cam() {
	printf 'alloc_cam 0 hw %s recorded 1024\nalloc_cam 16 hw 26 recorded 26\nalloc_cam_valid 2\n' "$1"
	printf 'gem_cam 0 hw %s type 0x02\ngem_cam 64 hw 26 type 0x03\ngem_cam_valid 2\n' "$2"
}
ponq() {
	printf 'tcont 0 en %s qmap %s block 0+1\ntcont 16 en 1 qmap 0x00000001 block -\n' "$1" "$2"
	printf 'queue 0 wfq 0 weight 1 cir 0 pir %s\nqueue 64 wfq 0 weight 1 cir 0 pir 262143\n' "$3"
	printf 'flow 0 valid %s gem %s queue %s recorded 1\nflow 64 valid 1 gem 0 queue 64 recorded 0\n' \
		"$4" "$5" "$6"
}
cam 1024 1562 > "$D/cam"
ponq 1 0x00000001 262143 1 1562 0 > "$D/ponq"
printf 'row %s ok\n' 64 65 66 67 253 254 255 > "$D/rows_ok"
{ cat "$D/rows_ok"; echo "rows_read 256"; } > "$D/classifier"

ALL_OK="programming is off: omcid sent nothing, so differences are expected
tcont me 8000 alloc 1024 index 0: ok
queue me 8006 tcont 0 ordinal 0 (queue 0): ok
us gem 1562 (ctp 0002) flow 0: ok
ds gem 1562 flow 0: ok
vlan rules: 7 rows ok
11 ok, 0 differ"
got=$($Q cli/build/omcli check 2>&1)
check "chip matches the MIB: every object ok" "$got" "$ALL_OK"

W1="rule 00010000 80005008 mask 00000000 007fa810 action 00000000 0f240005 88240003 template 0"
{
	printf 'row 64 ok\nrow 65 differs: expected %s, chip none\n' "$W1"
	printf 'row 128 differs: expected none, chip %s\nrow 255 ok\nrows_read 256\n' "$W1"
} > "$D/classifier"
got=$($Q cli/build/omcli check 2>&1 | tail -4)
check "VLAN rows that differ: a line each, and the count" "$got" \
"vlan row 65 differs: expected $W1, chip none
vlan row 128 differs: expected none, chip $W1
vlan rules: 2 rows ok
6 ok, 2 differ"
printf 'row 64 ok\nrow 65 timeout\n' > "$D/classifier"
got=$($Q cli/build/omcli check 2>&1 | tail -2)
check "a table read that timed out is not ok" "$got" \
"vlan rules: 1 rows ok, not compared from row 65 on: the table read timed out
5 ok, 0 differ, 1 skipped"
printf 'row 64 ok\nrow 65 o' > "$D/classifier"
got=$($Q cli/build/omcli check 2>&1 | tail -2)
check "a list cut short is not ok" "$got" \
"vlan rules: 1 rows ok, not compared after row 64: the list is cut short
5 ok, 0 differ, 1 skipped"
# More than the buffer holds: 60 rows of about 200 characters.
for i in $(seq 1 60); do
	echo "row $i differs: expected $W1, chip $W1"
done > "$D/classifier"
echo "rows_read 256" >> "$D/classifier"
got=$($Q cli/build/omcli check 2>&1 | grep '^vlan rules')
check "a list longer than omcid reads says where it stopped" \
	"$(echo "$got" | sed 's/row [0-9]*:/row N:/')" \
	"vlan rules: 0 rows ok, not compared after row N: the list is cut short"
rm -f "$D/classifier"
got=$($Q cli/build/omcli check 2>&1 | tail -2)
check "a kernel without the file" "$got" \
"vlan rules: not compared, /proc/odi_gpon/classifier is not readable
4 ok, 0 differ, 1 skipped"
{ cat "$D/rows_ok"; echo "rows_read 256"; } > "$D/classifier"

cam 1030 1562 > "$D/cam"
got=$($Q cli/build/omcli check 2>&1 | grep '^tcont')
check "another Alloc-ID in the T-CONT's CAM row" "$got" \
      "tcont me 8000 alloc 1024 index 0: differs: cam row 0 holds 1030"
cam - 1562 > "$D/cam"
got=$($Q cli/build/omcli check 2>&1 | grep '^tcont')
check "nothing in the T-CONT's CAM row" "$got" \
      "tcont me 8000 alloc 1024 index 0: differs: cam row 0 holds nothing"
cam 1024 1562 > "$D/cam"

ponq 0 0x00000001 262143 1 1562 0 > "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^tcont')
check "T-CONT not enabled" "$got" \
      "tcont me 8000 alloc 1024 index 0: differs: t-cont not enabled in the chip"

ponq 1 0x00000000 262143 1 1562 0 > "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^queue')
check "queue not in the T-CONT's mask" "$got" \
      "queue me 8006 tcont 0 ordinal 0 (queue 0): differs: not in the t-cont's queue mask"

ponq 1 0x00000001 99 1 1562 0 > "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^queue')
check "a rate limit the MIB does not ask for" "$got" \
      "queue me 8006 tcont 0 ordinal 0 (queue 0): differs: mib cir 0 pir 262143, chip cir 0 pir 99 (register units)"

ponq 1 0x00000001 262143 0 1562 0 > "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^us gem')
check "upstream flow not valid" "$got" \
      "us gem 1562 (ctp 0002) flow 0: differs: not valid in the chip"
ponq 1 0x00000001 262143 1 1563 0 > "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^us gem')
check "upstream flow on another GEM port" "$got" \
      "us gem 1562 (ctp 0002) flow 0: differs: chip maps the flow to gem 1563"
ponq 1 0x00000001 262143 1 1562 63 > "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^us gem')
check "upstream flow on another queue" "$got" \
      "us gem 1562 (ctp 0002) flow 0: differs: mib queue 0, chip queue 63"
got=$($Q cli/build/omcli check 2>&1 | tail -1)
check "the count" "$got" "10 ok, 1 differ"
ponq 1 0x00000001 262143 1 1562 0 > "$D/ponq"

cam 1024 - > "$D/cam"
got=$($Q cli/build/omcli check 2>&1 | grep '^ds gem')
check "downstream GEM CAM row empty" "$got" \
      "ds gem 1562 flow 0: differs: gem cam row 0 holds nothing"
cam 1024 1562 > "$D/cam"

# Traffic descriptor 0x0001 (class 280): CIR 128000 and PIR 256000 byte/s,
# then the CTP's upstream descriptor pointer (attribute 5) at it. Without
# OMCI_GEM_US_RATE=1 the rebuild leaves the queue unlimited and says so,
# and check expects no limit either.
inject_wait /tmp/omcid-check.log "0f40440a01180001$(printf '0001f4000003e800%064d' 0)"
inject_wait /tmp/omcid-check.log "0f41480a010c0002$(printf '08000001%072d' 0)"
settled /tmp/omcid-check.log
got=$(grep -c 'us traffic descriptors of 1 GEM ports not applied (OMCI_GEM_US_RATE not 1)' /tmp/omcid-check.log)
check "a traffic descriptor is not applied by default, and the log says so" "$got" "1"
got=$($Q cli/build/omcli check 2>&1 | grep '^queue')
check "and check expects the queue unlimited" "$got" \
      "queue me 8006 tcont 0 ordinal 0 (queue 0): ok"
# With OMCI_GEM_US_RATE=1 (read by check at once, by omcid at its next
# rebuild): the chip, read before the rebuild could reach it, still holds
# no limit; the MIB asks for 125 and 250 (byte/s / 1024), 124 and 249 in
# the register.
printf 'OMCI_GEM_US_RATE=1\n' > /var/config/odi.conf
got=$($Q cli/build/omcli check 2>&1 | grep '^queue')
check "a traffic descriptor the chip does not have yet" "$got" \
      "queue me 8006 tcont 0 ordinal 0 (queue 0): differs: mib cir 124 pir 249, chip cir 0 pir 262143 (register units)"
ponq 1 0x00000001 249 1 1562 0 | sed 's/^queue 0 wfq 0 weight 1 cir 0 /queue 0 wfq 0 weight 1 cir 124 /' > "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^queue')
check "and once it has" "$got" \
      "queue me 8006 tcont 0 ordinal 0 (queue 0): ok"

# A CTP on T-CONT 0x8001, which has no Alloc-ID (the PLOAM list has one,
# and 0x8000 takes it): the rebuild sets up no flow for it, so check lists
# it as skipped rather than as a difference.
inject_wait /tmp/omcid-check.log "0f50440a010c0005$(printf '06a48001038009%066d' 0)"
settled /tmp/omcid-check.log
got=$($Q cli/build/omcli check 2>&1 | grep '^us gem 1700')
check "a CTP omcid set up no flow for is skipped" "$got" \
      "us gem 1700 (ctp 0005): not set up by omcid, skipped"
got=$($Q cli/build/omcli check 2>&1 | tail -1)
check "and counted apart" "$got" "11 ok, 1 differ, 1 skipped"
# Its downstream flow omcid did set up, and the GEM CAM written here has
# no row for it.
got=$($Q cli/build/omcli check 2>&1 | grep '^ds gem 1700' | sed 's/flow [0-9]*/flow N/; s/row [0-9]*/row N/')
check "while its downstream flow is checked" "$got" \
      "ds gem 1700 flow N: differs: gem cam row N holds nothing"

# A CTP whose priority queue 0x8010 hangs off T-CONT 0x8001 while the CTP
# names T-CONT 0x8000: the rebuild puts its flow on a queue of 0x8000 with
# the same type and priority (us_queue_bound()), and check expects it
# there too.
inject_wait /tmp/omcid-check.log "0f51480a01158010040080010001$(printf '%068d' 0)"
inject_wait /tmp/omcid-check.log "0f52440a010c0006$(printf '06ae8000038010%066d' 0)"
settled /tmp/omcid-check.log
grep 'gem 1710 us flow' /tmp/omcid-check.log | tail -1
slot=$($Q cli/build/omcli flows 2>&1 | awk '$3 == 1710 { print $1 }')
ponq 1 0x00000001 249 1 1562 0 | sed 's/^queue 0 wfq 0 weight 1 cir 0 /queue 0 wfq 0 weight 1 cir 124 /' > "$D/ponq"
printf 'flow %s valid 1 gem 1710 queue 0 recorded 1\n' "$slot" >> "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^us gem 1710' | sed 's/ flow [0-9]*/ flow N/')
check "a flow bound to a stand-in queue is ok" "$got" \
      "us gem 1710 (ctp 0006) flow N: ok"

omcid_stop "$pid"

# The shape of a provisioning by some OLTs (#639): two T-CONTs, each with an
# Alloc-ID set over OMCI, ONU-G traffic management option 2, and a CTP on
# the second T-CONT that names a queue hanging off the first (queue 0x8001,
# RelatedPort 0x80000006), where the queues of its own T-CONT are 0x8008 and
# up. The flow must go on the queue of T-CONT 0x8001 with the same priority
# (0x8009, priority 6), and check must call it ok; the first CTP, which names
# a queue of its own T-CONT, is built as before.
fr() {	# fr <tci> <header after the tci> <contents>: pad to 48 bytes
	_f="$1$2$3"
	printf '%s%0*d' "$_f" $((96 - ${#_f})) 0
}
cam2() {
	printf 'alloc_cam 0 hw 1029 recorded 1029\nalloc_cam 1 hw 261 recorded 261\n'
	printf 'alloc_cam 16 hw 26 recorded 26\nalloc_cam_valid 3\n'
	printf 'gem_cam 0 hw 139 type 0x03\ngem_cam 1 hw 140 type 0x03\ngem_cam 64 hw 26 type 0x03\ngem_cam_valid 3\n'
}
printf 'state 5 (O5)\nalloc_ids 2 1029 261\n' > "$D/status"
: > /tmp/omcid-check2.log
$Q respond/build/omcid -w 12 -c "$CAPS" -g "$D/status" > /tmp/omcid-check2.log 2>&1 &
pid=$!
omcid_up /tmp/omcid-check2.log
inject_wait /tmp/omcid-check2.log "$(fr 0101 480a01068000 80000405)"
inject_wait /tmp/omcid-check2.log "$(fr 0102 480a01068001 80000105)"
tci=0103
for q in 8000:80000007 8001:80000006 8008:80010007 8009:80010006; do
	inject_wait /tmp/omcid-check2.log "$(fr "$tci" 480a0115${q%%:*} 0400${q##*:})"
	tci=$(printf '%04x' $((0x$tci + 1)))
done
inject_wait /tmp/omcid-check2.log "$(fr 0110 440a010c0002 008b8000038000)"
inject_wait /tmp/omcid-check2.log "$(fr 0111 440a010c0003 008c8001038001)"
settled /tmp/omcid-check2.log

got=$(grep 'gem 140 us flow' /tmp/omcid-check2.log | tail -1 | sed 's/ flow [0-9]*//; s/^ *//')
check "a CTP naming a queue of another T-CONT goes on its own T-CONT, same priority" "$got" \
      "[dry] gem 140 us tcont me 32769 index 1 queue 0 -> 0"
got=$(grep -c 'gem 140 has no queue' /tmp/omcid-check2.log)
check "and is not left without a flow" "$got" "0"
got=$(grep '^event=us_queue' /tmp/omcid-check2.log | sed 's/^event=//')
check "the substitution is logged once" "$got" \
      "us_queue gem=140 ctp=3 tcont=32769 named=32769 used=32777 result=other_tcont"
got=$(grep 'gem 139 us flow' /tmp/omcid-check2.log | tail -1 | sed 's/ flow [0-9]*//; s/^ *//')
check "the consistent CTP is built as before" "$got" \
      "[dry] gem 139 us tcont me 32768 index 0 queue 0 -> 0"

cam2 > "$D/cam"
{
	printf 'tcont 0 en 1 qmap 0x00000001 block 0+1\ntcont 1 en 1 qmap 0x00000002 block 1+1\n'
	printf 'tcont 16 en 1 qmap 0x00000001 block -\n'
	printf 'queue 0 wfq 0 weight 1 cir 0 pir 262143\nqueue 1 wfq 0 weight 1 cir 0 pir 262143\n'
	printf 'queue 64 wfq 0 weight 1 cir 0 pir 262143\n'
	printf 'flow 0 valid 1 gem 139 queue 0 recorded 1\nflow 1 valid 1 gem 140 queue 1 recorded 1\n'
	printf 'flow 64 valid 1 gem 0 queue 64 recorded 0\n'
} > "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^us gem' | sed 's/ flow [0-9]*/ flow N/')
check "check calls both flows ok, the one on the stand-in queue too" "$got" \
"us gem 139 (ctp 0002) flow N: ok
us gem 140 (ctp 0003) flow N: ok"
got=$($Q cli/build/omcli check 2>&1 | grep '^queue')
check "and the queue it uses, not the one the CTP names" "$got" \
"queue me 8000 tcont 0 ordinal 0 (queue 0): ok
queue me 8009 tcont 1 ordinal 0 (queue 1): ok"

# The queue that stands in is Set to another T-CONT, which must rebuild the
# upstream too, and back.
n=$(grep -c 'us qos' /tmp/omcid-check2.log)
inject_wait /tmp/omcid-check2.log "$(fr 0120 480a01158009 040080000006)"
wait_for /tmp/omcid-check2.log 'us qos' 30 $((n + 1))
got=$(grep 'gem 140' /tmp/omcid-check2.log | tail -1 | sed 's/^ *//')
check "a stand-in queue moved to another T-CONT takes the flow off it" "$got" \
      "[hw] gem 140 has no queue 8001 on tcont 8001"
n=$(grep -c 'us qos' /tmp/omcid-check2.log)
inject_wait /tmp/omcid-check2.log "$(fr 0121 480a01158009 040080010006)"
wait_for /tmp/omcid-check2.log 'us qos' 30 $((n + 1))
got=$(grep 'gem 140 us flow' /tmp/omcid-check2.log | tail -1 | sed 's/ flow [0-9]*//; s/^ *//')
check "and moved back it takes it again" "$got" \
      "[dry] gem 140 us tcont me 32769 index 1 queue 0 -> 0"

# The queue that stands in is Set off the priority of the queue the CTP
# names: that Set must rebuild the upstream (a queue the plan does not hold
# is not referenced otherwise), so the flow is not left on a queue that no
# longer matches.
n=$(grep -c 'us qos' /tmp/omcid-check2.log)
inject_wait /tmp/omcid-check2.log "$(fr 0130 480a01158009 040080010005)"
wait_for /tmp/omcid-check2.log 'us qos' 30 $((n + 1))
got=$(grep 'gem 140' /tmp/omcid-check2.log | tail -1 | sed 's/^ *//')
check "and the flow has no queue now" "$got" "[hw] gem 140 has no queue 8001 on tcont 8001"
omcid_stop "$pid"

# The same provisioning with no Set of any queue, so the store holds no row
# of one: T-CONT 0x8001 has only the queues the ONU created. GEM 140 goes on
# the one of the priority named (0x8009, 6). GEM 142 on T-CONT 0x8000 names a
# queue of T-CONT 0x8002: 0x8000 serves GEM 139, so nothing is added to it
# (0x8002, priority 5). It has the two queues of it the CTPs name.
: > /tmp/omcid-check3.log
$Q respond/build/omcid -w 12 -c "$CAPS" -g "$D/status" > /tmp/omcid-check3.log 2>&1 &
pid=$!
omcid_up /tmp/omcid-check3.log
inject_wait /tmp/omcid-check3.log "$(fr 0101 480a01068000 80000405)"
inject_wait /tmp/omcid-check3.log "$(fr 0102 480a01068001 80000105)"
inject_wait /tmp/omcid-check3.log "$(fr 0110 440a010c0002 008b8000038000)"
inject_wait /tmp/omcid-check3.log "$(fr 0111 440a010c0003 008c8001038001)"
inject_wait /tmp/omcid-check3.log "$(fr 0112 440a010c0004 008e8000038012)"
settled /tmp/omcid-check3.log
got=$(grep 'gem 140 us flow' /tmp/omcid-check3.log | tail -1 | sed 's/ flow [0-9]*//; s/^ *//')
check "no queue Set: the flow goes on the queue the ONU created on its T-CONT" "$got" \
      "[dry] gem 140 us tcont me 32769 index 1 queue 0 -> 0"
got=$(grep '^event=us_queue' /tmp/omcid-check3.log | sed 's/^event=//')
check "of the priority named" "$got" \
      "us_queue gem=140 ctp=3 tcont=32769 named=32769 used=32777 result=other_tcont"
got=$(grep 'us priq [0-9]* ordinal [0-9]* tcont 0' /tmp/omcid-check3.log | sed 's/^ *//')
check "a T-CONT that has a queue gets no other" "$got" \
"[dry] us priq 32768 ordinal 0 tcont 0 weight 1 wrr 0 dp 0 cir 0 pir 0 -> 0
[dry] us priq 32769 ordinal 1 tcont 0 weight 1 wrr 0 dp 0 cir 0 pir 0 -> 0"
{
	printf 'tcont 0 en 1 qmap 0x00000003 block 0+2\ntcont 1 en 1 qmap 0x00000004 block 2+1\n'
	printf 'queue 0 wfq 0 weight 1 cir 0 pir 262143\nqueue 1 wfq 0 weight 1 cir 0 pir 262143\n'
	printf 'queue 2 wfq 0 weight 1 cir 0 pir 262143\n'
	printf 'flow 0 valid 1 gem 139 queue 0 recorded 1\nflow 1 valid 1 gem 140 queue 2 recorded 1\n'
} > "$D/ponq"
got=$($Q cli/build/omcli check 2>&1 | grep '^us gem\|^queue' | sed 's/ flow [0-9]*/ flow N/')
check "and check expects the same" "$got" \
"queue me 8000 tcont 0 ordinal 0 (queue 0): ok
queue me 8001 tcont 0 ordinal 1 (queue 1): ok
queue me 8009 tcont 1 ordinal 0 (queue 2): ok
us gem 139 (ctp 0002) flow N: ok
us gem 140 (ctp 0003) flow N: ok
us gem 142 (ctp 0004): not set up by omcid, skipped"
# T-CONT 0x8002 has a queue of its own. When the Alloc-ID list changes all
# are built again, 0x8001 on its stand-in queue last: the driver takes the
# queues of all three from one pool.
inject_wait /tmp/omcid-check3.log "$(fr 0113 440a010c0005 008f8002038010)"
settled /tmp/omcid-check3.log
printf 'state 5 (O5)\nalloc_ids 3 1029 261 262\n' > "$D/status"
wait_for /tmp/omcid-check3.log 'us qos (full' 30 1
got=$(grep '\[dry\] tcont me\|us qos' /tmp/omcid-check3.log | tail -4 |
      sed 's/^ *//; s/ alloc.*//; s/ (full.*//')
check "a T-CONT on a stand-in queue is built last" "$got" \
"[dry] tcont me 8000
[dry] tcont me 8002
[dry] tcont me 8001
[dry] us qos"
# The OLT gives that queue to a third T-CONT: the flow must not stay on it.
n=$(grep -c 'us qos' /tmp/omcid-check3.log)
inject_wait /tmp/omcid-check3.log "$(fr 0120 480a01158009 040080020006)"
wait_for /tmp/omcid-check3.log 'us qos' 30 $((n + 1))
got=$(grep 'gem 140' /tmp/omcid-check3.log | tail -1 | sed 's/^ *//')
check "a Set that gives the queue away moves the flow" "$got" "[hw] gem 140 has no queue 8001 on tcont 8001"
omcid_stop "$pid"
rm -rf "$D" /var/config/odi.conf
suite_exit

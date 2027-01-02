#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# When omcid asks identity.sh to note and to save the line settings
# (respond/goodline.c, docs/SETTINGS.md "The identity snapshot").
#
# The script is a stub (-x) that records its verb; the ONU state comes from a
# file (-g), the traffic from a flows file (-p) and the clock from a file
# (-t). Covered: nothing saved without services; saved after 600 s in O5 with
# services and GEM frames in both directions, not at 599 s, not with frames in
# one direction only, and not when O5 was lost in between; a reload notes the
# settings and starts the 600 s again; a deferred one does not; a resumed
# omcid notes nothing and one that registers afresh does; a script that takes
# long does not hold omcid.
#
# Run from src/omci, inside the toolchain image (make test-omci-goodline):
#   docker run --rm -v "$PWD/../..":/src -w /src/src/omci "$(../../toolchain/image.sh diag)" \
#          sh goodline-test.sh
set -u
Q=qemu-mips-static
FIX=../../test/fixtures
fail=0
. ./testlib.sh

CAPS=020000ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00ff00000000000000010000000300000002ffffffff000000000000001000000040000000800000000800000000000000100000000f00000440

CS=/var/config/lastgood.xml
HS=/var/config/lastgood_hs.xml
CALLS=/tmp/gl-calls
mkdir -p /var/config /var/run
rm -f "$CS" "$HS" /var/config/odi.conf /var/config/omci-identity.on /var/config/odi-reregister \
      /var/run/omcid-* /var/run/identity-trial.conf

check() {   # check <label> <want> <got>
	if [ "$2" = "$3" ]; then echo "ok    $1"
	else echo "FAIL  $1: want '$2', got '$3'"; fail=$((fail + 1)); fi
}

store() {   # store <vid>
	cat > "$CS" <<X
<Config Name="ROOT">
	<Dir Name="MIB_TABLE">
		<Value Name="VLAN_CFG_TYPE" Value="1"/>
		<Value Name="VLAN_MANU_MODE" Value="1"/>
		<Value Name="VLAN_MANU_TAG_VID" Value="$1"/>
		<Value Name="VLAN_MANU_TAG_PRI" Value="0"/>
	</Dir>
</Config>
X
}
serial() {
	cat > "$HS" <<X
<Config Name="ROOT">
	<Dir Name="HW_MIB_TABLE">
		<Value Name="GPON_SN" Value="$1"/>
	</Dir>
</Config>
X
}
gpon() {   # gpon <state>
	printf 'state %s (O%s)\nonu_id 26\nsn 4f44495400000001\nalloc_ids 5 282 794 1050 1306 538\n' "$1" "$1" > /tmp/gl-gpon.new
	mv /tmp/gl-gpon.new /tmp/gl-gpon
}
flows() {   # flows <ds frames> <us frames>
	printf 'ds 0 gem 129 gem_frames %s bytes 0 eth_rx 0 eth_fwd 0\nus 0 gem 129 gem_frames %s eth_frames 0 bytes 0\n' "$1" "$2" > /tmp/gl-flows.new
	mv /tmp/gl-flows.new /tmp/gl-flows
}
clock() { printf '%s\n' "$1" > /tmp/gl-clock.new; mv /tmp/gl-clock.new /tmp/gl-clock; }
# at <seconds>: the clock set, and two once-a-second passes of omcid over it.
at() { clock "$1"; sleep 2.5; }
calls() { tr '\n' ' ' < "$CALLS" | sed 's/ $//'; }
seen() { : > "$CALLS"; }

cat > /tmp/gl-script <<X
#!/bin/sh
echo "\$1" >> $CALLS
[ "\$1" != candidate ] || : > /var/run/identity.candidate
[ ! -f /tmp/gl-slow ] || sleep 8
X
chmod +x /tmp/gl-script

start_omcid() {
	log=/tmp/gl-omcid.log
	: > "$log"
	$Q respond/build/omcid-drvtrace -a -d -c "$CAPS" -i /tmp/gl-init -g /tmp/gl-gpon \
		-p /tmp/gl-flows -t /tmp/gl-clock -x /tmp/gl-script "$@" > "$log" 2>&1 &
	pid=$!
	wait_for "$log" 'answering as' 30
}

# hup: one reload, waited for.
hup() {
	_n=$(grep -c 'event=reload_done' "$log")
	kill -HUP "$pid"
	wait_for "$log" 'event=reload_done' 20 $((_n + 1))
	sleep 2.5
}

serial ODIT00000001
store 11
: > /tmp/gl-init
gpon 5
flows 10 10
clock 1000
seen
start_omcid
at 1000
flows 20 20
at 1700
check "no services: nothing saved" "" "$(calls)"

# The clock is set before the services come: the 600 s start at 2000 whenever
# the first pass after them runs.
clock 2000
$Q cli/build/omcli --inject-file "$FIX/omci-session-isp1.txt" > /tmp/gl-inject.txt 2>&1
wait_for "$log" 'bridge connections rebuilt' 20
seen

at 2000
flows 30 30
at 2599
check "599 s: not yet" "" "$(calls)"
at 2600
check "600 s with frames both ways: saved" "good" "$(calls)"

seen
flows 40 30
at 3200
check "downstream frames only: not saved" "" "$(calls)"
flows 40 40
at 3800
check "upstream frames only: not saved" "" "$(calls)"
flows 50 50
at 4400
check "both again: saved" "good" "$(calls)"

seen
gpon 1
at 4700
gpon 5
at 4800
flows 60 60
at 5000
check "O5 lost in between: the 600 s start again" "" "$(calls)"
at 5400
check "and end 600 s after O5 came back" "good" "$(calls)"

# A reload notes what it applies, and the 600 s start again.
seen
at 5600
store 20
hup
check "a reload notes the settings" "candidate" "$(calls)"
flows 70 70
at 6100
check "600 s of the old window: not saved" "candidate" "$(calls)"
flows 80 80
at 6300
check "600 s after the reload: saved" "candidate good" "$(calls)"

seen
printf '3\n' > /var/run/omcid-reregister.confirm
serial ODIT00000002
hup
check "a deferred reload: the note of what runs stays" "" "$(calls)"
serial ODIT00000001

# A script that takes long must not hold omcid.
seen
: > /tmp/gl-slow
flows 90 90
at 8000
flows 100 100
at 8600
check "the slow script is running" "good" "$(calls | awk '{print $NF}')"
check "omcid answers while it runs" "1" "$(timeout 5 $Q cli/build/omcli state 2>&1 | grep -c '^onu state')"
rm -f /tmp/gl-slow
sleep 8

# Respawned (-s: the ONU state the resume decision takes): keeps the note, one that registers
# afresh takes a new one.
omcid_stop "$pid"
seen
start_omcid -r -s 5
sleep 2
check "resumed: nothing noted" "" "$(calls)"
omcid_stop "$pid"
seen
start_omcid -r -s 1
sleep 2
check "registering afresh: noted" "candidate" "$(calls)"
omcid_stop "$pid"

# A serial number the driver does not take: what was noted is not what the ONU
# runs, and it goes. The first reload re-registers with it, the second finds
# it still not applied.
start_omcid -r -s 1 -j 3
sleep 2
seen
hup
check "a reload with nothing changed notes too" "candidate" "$(calls)"
serial BAD
hup
: > /var/run/identity.candidate
hup
check "the reload says the serial is not applied" "1" "$(grep -c 'result=sn_not_applied' "$log")"
check "a serial not applied: the note is dropped" "0" "$([ -e /var/run/identity.candidate ] && echo 1 || echo 0)"
omcid_stop "$pid"

suite_exit

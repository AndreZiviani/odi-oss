#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# rootfs/skeleton/etc/scripts/diag-summary.sh against bundle directories
# made here, and diag-bundle.sh end to end with every device command a
# stub, for README.md and SUMMARY.txt.
#
# What is checked: each summary line from its file (image, uptime, slot,
# with sw_tryactive 2 as no trial, 0 or 1 pending, anything else unknown,
# identity, ONU state, the last state change and how long ago, the O5
# drops by cause, LOS and LOF, light without frame sync, the alarms set now (a failed or empty
# alarm read is unread, never none; SF or SD alone is named), a failed
# dmesg or logread step reads unread, never 0, the omcli state lines,
# the optics, the OMCI frames and the downstream and upstream buffers from
# the chip counters (healthy, OLT silent, frames lost in the stick, packets
# lost, a rate limit, never read), the previous boot, a safe-mode boot, the failed steps); a
# bundle with none of those files gives "not in bundle" on every line and
# exits 0; no directory is refused. End to end: the bundle carries both
# files, listed in MANIFEST.txt, the README says whether the identity is
# masked, the summary says so too, and the summary is scrubbed like every
# other file: a serial and a password planted in a line it takes over come
# out masked and redacted, and with --full the serial stays and the
# password does not. The diag batch carries the five transceiver reads.
set -u
cd "$(dirname "$0")/.." || exit 1
S=$PWD/rootfs/skeleton/etc/scripts/diag-summary.sh
B=$PWD/rootfs/skeleton/etc/scripts/diag-bundle.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0 fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; [ -n "${2:-}" ] && printf '%s\n' "$2" | sed 's/^/        /'; fail=$((fail + 1)); }
# sedi EXPR FILE: sed -i without -i, which BSD and GNU sed spell differently.
sedi() { sed "$1" "$2" > "$2.new" && mv "$2.new" "$2"; }
# has FILE LINE: FILE has LINE, whole.
has() {
	if grep -qxF -- "$2" "$1"; then
		ok "$3"
	else
		no "$3" "want: $2
got:  $(grep -F -- "${2%%:*}" "$1" | head -n 3)"
	fi
}

# ------------------------------------------------------------ a full bundle
D=$T/odi-diag
mkdir -p "$D/pon"
cat > "$D/MANIFEST.txt" <<'EOF'
odi-oss diagnostics bundle
created (stick clock, UTC): 2026-11-15 12:00:00
uptime: 7322.50 s
redacted keys: GPON_PLOAM_PASSWD and any key containing: PASS
identity: masked: GPON_SN ELAN_MAC_ADDR LOID LOID_OLD, the serial and the MACs

rc      bytes  file
-       1000  ramlog_prev.txt
0        200  dmesg.txt
1          0  module/a0.txt
-          -  config/odi.conf (absent)
EOF
printf 'image=v1.16.0\nbuilt=2026-11-14T10:00Z\nversion:   v1.16.0\n' > "$D/odi-build.txt"
cat > "$D/nv.txt" <<'EOF'
getenv sw_active: sw_active=1
fallback sw_active: sw_active=1
getenv sw_commit: sw_commit=1
fallback sw_commit: sw_commit=1
getenv sw_tryactive: sw_tryactive=2
getenv sw_version0: sw_version0=v1.15.0
EOF
cat > "$D/dmesg.txt" <<'EOF'
[    5.100000] safe-mode: event=boot_count boot=1 short_before=0 limit=5 wdt_before=0 wdt_limit=3 prev=wdt_userland uptime=5
[   30.000000] odi_gpon: event=onu_state from=O1 to=O2 in_state_s=10.000 cause=los_cleared side=onu onu_id=0
[   32.500000] odi_gpon: event=onu_state from=O4 to=O5 in_state_s=1.200 cause=ranging_time side=olt onu_id=3
[ 1000.000000] odi_gpon: event=los state=on onu_state=O5
[ 1000.000100] odi_gpon: event=onu_state from=O5 to=O6 in_state_s=967.500 cause=los side=onu onu_id=3
[ 1050.000000] odi_gpon: event=los state=off lasted_s=50.000 onu_state=O6
[ 1060.000000] odi_gpon: event=onu_state from=O4 to=O5 in_state_s=1.000 cause=ranging_time side=olt onu_id=3
[ 2000.000000] odi_gpon: event=onu_state from=O5 to=O2 in_state_s=940.000 cause=deactivate_onu_id side=olt onu_id=3
[ 2100.000000] odi_gpon: event=onu_state from=O5 to=O6 in_state_s=10.000 cause=los side=onu onu_id=3
[ 2200.000000] odi_gpon: event=lof state=on onu_state=O5
[ 2322.500000] odi_gpon: event=onu_state from=O4 to=O5 in_state_s=1.000 cause=ranging_time side=olt onu_id=3
EOF
printf 'state 5 (O5)\no7_hold keep 0 held 0\nonu_id 3\n' > "$D/pon/odi_gpon-status.txt"
cat > "$D/pon/diag.txt" <<'EOF'
RTK.0> gpon get alarm-status
Alarm LOS, status: clear
Alarm LOF, status: occur
Alarm LOM, status: clear
RTK.0> pon get transceiver rx-power
Rx Power: -22.924298  dBm
RTK.0> pon get transceiver tx-power
Tx Power: 2.287339  dBm
RTK.0> pon get transceiver temperature
Temperature: 42.359375 C
RTK.0> pon get transceiver bias-current
Bias Current: 14.350000 mA
RTK.0> pon get transceiver voltage
Voltage: 3.170300 V
EOF
cat > "$D/pon/omcli_state.txt" <<'EOF'
serial     : MASKED
device     : x
onu state  : O5
mib sync   : 184
programming: on
rx dropped : length 0  devid 0  crc 2  (trailer odd, answered: 0)
mib resets : olt 3  local 0  olt in last 600 s 3  loop yes  (loops 1)
EOF
printf 'omcid[1]: event=unknown_me class=351 op=create mt=4\nomcid[1]: event=unknown_me class=350 op=get mt=9\n' > "$D/syslog.txt"
printf 'previous boot: boot=7 slot=1 build=v1.16.0 crumb=userland/3 reason=wdt_userland\nline\n' > "$D/ramlog_prev.txt"

out=$T/summary.txt
sh "$S" "$D" > "$out" 2>&1
rc=$?
[ "$rc" = 0 ] && ok "a full bundle: exit 0" || no "a full bundle: exit 0" "rc $rc: $(cat "$out")"
has "$out" "image          : v1.16.0  (odi-build.txt)" "image from odi-build.txt"
has "$out" "taken          : 2026-11-15 12:00:00 stick clock  (MANIFEST.txt)" "taken from the manifest"
has "$out" "uptime         : 2h 02m  (MANIFEST.txt)" "uptime as hours and minutes"
has "$out" "slot           : active 1, committed 1, trial none  (nv.txt)" "slot: sw_tryactive 2 is no trial"
has "$out" "identity       : masked, serial, board serial, MACs, LOID and module serial hidden  (MANIFEST.txt)" "identity from the manifest"
has "$out" "onu state      : O5  (pon/odi_gpon-status.txt)" "the ONU state"
has "$out" "last change    : at 2322.500000 s, 5000 s ago: from=O4 to=O5 cause=ranging_time side=olt  (dmesg.txt)" \
	"the last state change and how long ago"
has "$out" "left O5        : 3 in retained log: los 2, deactivate_onu_id 1  (dmesg.txt)" "O5 drops by cause, first seen first"
has "$out" "LOS / LOF      : 1 / 1 in retained log  (dmesg.txt)" "LOS and LOF counted on state=on only"
has "$out" "alarms now     : LOF  (pon/diag.txt)" "only the alarms that occur"
has "$out" "mib resets     : olt 3  local 0  olt in last 600 s 3  loop yes  (loops 1)  (pon/omcli_state.txt)" "the mib resets line"
has "$out" "rx dropped     : length 0  devid 0  crc 2  (trailer odd, answered: 0)  (pon/omcli_state.txt)" "the rx dropped line"
has "$out" "mib sync       : 184  (pon/omcli_state.txt)" "the MIB data sync"
has "$out" "unknown MEs    : 2 first requests logged  (syslog.txt; log/omcid-unknown.txt has the list)" "unknown MEs counted"
has "$out" "optics         : rx -22.92 dBm, tx 2.29 dBm, 42.4 C, bias 14.35 mA, 3.17 V  (pon/diag.txt)" "the optics"
grep -q 'alarms sent' "$out" && no "no alarm in the log: the optics line says none" "$(cat "$out")" ||
	ok "no alarm in the log: the optics line says none"
cp "$D/syslog.txt" "$T/syslog.keep"
cat >> "$D/syslog.txt" <<'EOF'
Jan  1 00:10:00 odi user.notice omcid: event=alarm class=263 inst=32769 alarm=high_tx_power state=raised
Jan  1 00:20:00 odi user.notice omcid: event=alarm class=263 inst=32769 alarm=high_tx_power state=cleared
Jan  1 00:30:00 odi user.notice omcid: event=alarm class=263 inst=32769 alarm=high_tx_power state=raised
Jan  1 00:30:00 odi user.notice omcid: event=alarm class=263 inst=32769 alarm=laser_bias state=raised
EOF
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "optics         : rx -22.92 dBm, tx 2.29 dBm, 42.4 C, bias 14.35 mA, 3.17 V  (pon/diag.txt); alarms sent to the OLT: high_tx_power 2, laser_bias 1  (syslog.txt)" \
	"the optical alarms sent to the OLT, raised ones counted"
cp "$T/syslog.keep" "$D/syslog.txt"
has "$out" "previous boot  : ended by wdt_userland  (ramlog_prev.txt)" "the previous boot reason"
printf 'previous boot: boot=3 slot=1 build=v1.16.0 crumb=userland/3 reason=panic\n' > "$D/crash_log.txt"
sh "$S" "$D" > "$out.crash" 2>&1
has "$out.crash" "saved crash    : a boot that ended by panic, kept across reboots  (crash_log.txt)" "the saved crash"
rm -f "$D/crash_log.txt"
has "$out" "boot count     : boot=1 short_before=0 limit=5 wdt_before=0 wdt_limit=3 prev=wdt_userland uptime=5  (dmesg.txt)" "the boot count line"
has "$out" "failed steps   : module/a0.txt (rc 1)  (MANIFEST.txt)" "failed steps: a number other than 0, not a dash"
grep -q '^SAFE MODE' "$out" && no "no safe-mode line on a normal boot" "$(cat "$out")" || ok "no safe-mode line on a normal boot"
# A wrapped or rate-limited log is not a complete count since boot.
cp "$D/dmesg.txt" "$T/dmesg.keep"
printf '[ 7000.000000] unrelated message after log wrap\n' > "$D/dmesg.txt"
printf 'onu_transitions O5 O2 3\n' > "$D/pon/odi_gpon-counters.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "left O5        : 0 in retained log  (dmesg.txt)" "wrapped log: zero only describes retained lines"
has "$T/s2" "LOS / LOF      : 0 / 0 in retained log  (dmesg.txt)" "wrapped log: alarm counts are limited too"
cp "$T/dmesg.keep" "$D/dmesg.txt"

# Light but no frame sync, from the alarm times in the status file.
# ns LOS_NOW LOF_NOW LOS_MS LOF_MS: the summary with those lines.
cp "$D/pon/odi_gpon-status.txt" "$T/status.keep"
ns() {
	{
		cat "$T/status.keep"
		printf 'alarm_now los %s\nalarm_now lof %s\nalarm_now lom 0\n' "$1" "$2"
		printf 'alarm_events los 1\nalarm_events lof 1\nalarm_ms los %s\nalarm_ms lof %s\nalarm_ms lom 0\n' "$3" "$4"
	} > "$D/pon/odi_gpon-status.txt"
	sh "$S" "$D" > "$T/s2" 2>&1
}
ll="LOS / LOF      : 1 / 1 in retained log  (dmesg.txt)"
ns 0 1 0 312900
has "$T/s2" "$ll; LIGHT BUT NO FRAME SYNC for about 312 s in all since boot, and now  (pon/odi_gpon-status.txt)" "no sync: light now, LOF for long"
ns 0 0 50000 110000
has "$T/s2" "$ll; LIGHT BUT NO FRAME SYNC for about 60 s in all since boot, not now  (pon/odi_gpon-status.txt)" "no sync: over, the dark time left out"
ns 1 1 50000 110000
has "$T/s2" "$ll; LIGHT BUT NO FRAME SYNC for about 60 s in all since boot, not now  (pon/odi_gpon-status.txt)" "no sync: dark now is not no sync now"
ns 0 1 0 10000
has "$T/s2" "$ll; LIGHT BUT NO FRAME SYNC for about 10 s in all since boot, and now  (pon/odi_gpon-status.txt)" "no sync: 10 s is said"
ns 0 1 0 9999
has "$T/s2" "$ll" "no sync: under 10 s, a boot or an activation under way, is not"
ns 0 0 0 0
has "$T/s2" "$ll" "no sync: a healthy line"
ns 1 1 600000 600100
has "$T/s2" "$ll" "no sync: a dark fibre"
ns 0 1 600000 600900
has "$T/s2" "$ll" "no sync: the light just back after a pull"
ns 0 0 600000 100
has "$T/s2" "$ll" "no sync: LOS longer than LOF"
ns 0 1 0 312900
printf '1         30  pon/odi_gpon-status.txt\n' >> "$D/MANIFEST.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "$ll" "no sync: a failed status step says nothing"
sedi '/odi_gpon-status.txt$/d' "$D/MANIFEST.txt"
mv "$D/dmesg.txt" "$T/dmesg.away"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "LOS / LOF      : unread; LIGHT BUT NO FRAME SYNC for about 312 s in all since boot, and now  (pon/odi_gpon-status.txt)" \
	"no sync: said without a dmesg too"
mv "$T/dmesg.away" "$D/dmesg.txt"
cp "$T/status.keep" "$D/pon/odi_gpon-status.txt"

# The trial slot: 0 or 1 pending, a failed or empty read unknown, not none.
cp "$D/nv.txt" "$T/nv.keep"
sedi 's/^getenv sw_tryactive: sw_tryactive=2$/getenv sw_tryactive: sw_tryactive=0/' "$D/nv.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "slot           : active 1, committed 1, trial slot 0 pending  (nv.txt)" "slot: sw_tryactive 0 is a pending trial"
sedi 's/^getenv sw_tryactive: .*/getenv sw_tryactive: (rc 1)/' "$D/nv.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "slot           : active 1, committed 1, trial unknown  (nv.txt)" "slot: a failed sw_tryactive read is unknown"
sedi 's/^getenv sw_tryactive: .*/getenv sw_tryactive: sw_tryactive=1/' "$D/nv.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "slot           : active 1, committed 1, trial slot 1 pending  (nv.txt)" "slot: sw_tryactive 1 is a pending trial"
sedi 's/^getenv sw_tryactive: .*/getenv sw_tryactive: sw_tryactive=7/' "$D/nv.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "slot           : active 1, committed 1, trial unknown  (nv.txt)" "slot: any other sw_tryactive is unknown"
cp "$T/nv.keep" "$D/nv.txt"
# A failed dmesg or logread step: the file is there (an error text), the
# manifest has the status, and nothing from it reads as an all-clear.
cp "$D/MANIFEST.txt" "$T/manifest.keep"
sedi 's/^0        200  dmesg.txt$/1         30  dmesg.txt/' "$D/MANIFEST.txt"
printf '1         30  syslog.txt\n' >> "$D/MANIFEST.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "last change    : unread (the dmesg step failed)" "a failed dmesg step: last change unread"
has "$T/s2" "left O5        : unread" "a failed dmesg step: O5 drops unread, not 0"
has "$T/s2" "LOS / LOF      : unread" "a failed dmesg step: LOS and LOF unread"
has "$T/s2" "unknown MEs    : unread (the logread step failed)" "a failed logread step: unknown MEs unread, not 0"
cp "$T/manifest.keep" "$D/MANIFEST.txt"
# The alarms: a failed or empty read is unread, never none.
cp "$D/pon/diag.txt" "$T/diag.keep"
printf 'RTK.0> gpon get alarm-status
%% alarm status read failed (/proc/odi_gpon/status and /dev/odi_sw)
' > "$D/pon/diag.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "alarms now     : unread (no alarm-status lines in pon/diag.txt)" "alarms: a failed read is unread"
: > "$D/pon/diag.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "alarms now     : unread (no alarm-status lines in pon/diag.txt)" "alarms: an empty diag.txt is unread"
sed 's/status: occur/status: clear/' "$T/diag.keep" > "$D/pon/diag.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "alarms now     : none  (pon/diag.txt)" "alarms: all three clear is none"
for a in SF SD; do
	sed 's/status: occur/status: clear/' "$T/diag.keep" > "$D/pon/diag.txt"
	printf 'Alarm SF, status: %s\nAlarm SD, status: %s\n' \
		"$([ "$a" = SF ] && echo occur || echo clear)" "$([ "$a" = SD ] && echo occur || echo clear)" >> "$D/pon/diag.txt"
	sh "$S" "$D" > "$T/s2" 2>&1
	has "$T/s2" "alarms now     : $a  (pon/diag.txt)" "alarms: $a alone is named"
done
printf 'Alarm LOS, status: clear\n' > "$D/pon/diag.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "alarms now     : none  (pon/diag.txt)" "alarms: fewer known alarms, all clear, is still none"
cp "$T/diag.keep" "$D/pon/diag.txt"

# The host link line. hl RUNNING AUTONEG MODE LANE WORD STATUS: a
# host-link.txt as diag-bundle.sh writes it, an empty word left out as a
# failed read leaves it, then the line of the summary.
hl() {
	{
		printf '# host-serdes.sh status\nsetting=%s\nrunning=%s\nautoneg=%s\n' "$1" "$1" "$2"
		printf '# host-autoneg.sh status\nrunning=on\n'
		printf 'RTK.0> register get 0x214 1\n'
		for p in "214 $3" "21a74 $4" "21c14 $5" "21c04 $6"; do
			# shellcheck disable=SC2086 # address and word
			set -- $p
			if [ -n "${2:-}" ]; then
				printf '\n0x%08x %s \n' "0x$1" "$2"
			else
				printf '\n%% register read failed\n'
			fi
		done
	} > "$D/host-link.txt"
	sh "$S" "$D" > "$T/s2" 2>&1
}
good="fiber1g on 0x00260004 0x00000111"
# shellcheck disable=SC2086 # the four words of $good
{
hl $good 0x000041a0 0x00000129
has "$T/s2" "host link      : router advertises 1G full duplex, pause and asymmetric pause  (host-link.txt, 0x21c14 = 0x000041a0)" \
	"host link: the word of a good link"
hl $good 0x000041a0 0x00000109
has "$T/s2" "host link      : lane in sync, auto-negotiation with the router not complete (0x21c04 = 0x00000109), router word not decoded  (host-link.txt)" \
	"host link: negotiation not complete, the old word is not decoded"
hl $good 0x000061a0 0x00000129
has "$T/s2" "host link      : router advertises 1G full duplex, pause and asymmetric pause, REMOTE FAULT 2  (host-link.txt, 0x21c14 = 0x000061a0)" \
	"host link: a remote fault"
hl $good "" 0x00000129
has "$T/s2" "host link      : unread (no 0x21c04 or 0x21c14 word in host-link.txt)" "host link: a failed word read is unread"
hl $good 0x000041a0 ""
has "$T/s2" "host link      : unread (no 0x21c04 or 0x21c14 word in host-link.txt)" "host link: a failed status read is unread"
}
hl fiber1g on 0x00260004 "" 0x000041a0 0x00000129
has "$T/s2" "host link      : unread (no 0x214 or 0x21a74 word in host-link.txt)" "host link: a failed lane read is unread"
hl fiber1g on 0x00240004 0x00000100 0x000041a0 0x00000129
has "$T/s2" "host link      : signal from the router, but no link and sync (0x21a74 = 0x00000100)  (host-link.txt)" \
	"host link: signal only, the old word is not decoded"
hl fiber1g on 0x00200004 0x00000000 0x000041a0 0x00000129
has "$T/s2" "host link      : no signal from the router (0x21a74 = 0x00000000)  (host-link.txt)" "host link: no signal"
hl fiber1g off 0x00260004 0x00000111 0x00000000 0x00000129
has "$T/s2" "host link      : lane in sync, auto-negotiation is off on the stick, router word not decoded  (host-link.txt)" \
	"host link: our auto-negotiation off"
for m in 2500basex hisgmii sgmii; do
	hl "$m" on 0x00260016 0x00000111 0x000041a0 0x00000129
	has "$T/s2" "host link      : router words not decoded: the port runs $m, they are only known for fiber1g  (host-link.txt)" \
		"host link: $m is not decoded"
done
hl fiber1g on 0x00260016 0x00000111 0x000041a0 0x00000129
has "$T/s2" "host link      : the lane is not in Fiber 1G mode (0x214 = 0x00260016), router words not decoded  (host-link.txt)" \
	"host link: the chip is not in the mode the script names"
hl unknown on 0x00260004 0x00000111 0x000041a0 0x00000129
has "$T/s2" "host link      : host SerDes mode not known, router words not decoded  (host-link.txt)" "host link: mode unknown"
rm -f "$D/host-link.txt"

# The counter lines. hexreg ADDR WORD...: the words as diag prints them.
hexreg() {
	a=$(($1)) i=0
	shift
	for v; do
		[ $((i % 4)) = 0 ] && printf '\n0x%08x ' $((a + 4 * i))
		printf '0x%08x ' "$v"
		i=$((i + 1))
	done
	echo
}
# rep N WORD: WORD N times.
rep() { for _ in $(seq "$1"); do echo "$2"; done; }
# counters NAME=VALUE...: diag.txt with the words of a healthy stick, but for
# the values given, and /proc/odi_omci; then the summary into $T/s2.
counters() {
	# The values read on a stick after a download and an upload.
	drop=0 sent=533 recv=531 crc=0 got=531 unreg=0 refused=0 dsdrop=0 dserr=0
	f0=0x30 f1=0 f2=0 q3=0x3ffff t0=0x3ffff port=0x3ffff over0=0 over2=0
	local v "$@"
	{
		cat "$T/diag.keep"
		# shellcheck disable=SC2046 # one word each
		{
			hexreg 0xf020a8 $(rep 125 0) $(rep 3 0x3ffff) "$q3" $(rep 61 0x3ffff) $(rep 112 0) \
				0x18670081 0 0x1066 0 0 0 "$over0" 0 "$over2" "$t0" $(rep 16 0x3ffff) "$port"
			for v in "0 $f0" "1 $f1" "2 $f2"; do
				echo "RTK.0> register set 0x1c 0x1000${v% *}"
				[ "${v#* }" = fail ] && { echo "% register write failed"; v="0 0"; }
				echo "RTK.0> register get 0x20 1"
				hexreg 0x20 "${v#* }"
			done
			hexreg 0xf0a060 "$dsdrop" "$dserr"
			hexreg 0xf0a100 0x003ea000
			hexreg 0x23100 0x0267000a
			hexreg 0x2d028 0x024f0000 0 0x00010000 0x000c0000
			hexreg 0x329b8 "$drop" "$sent" "$recv" 25584 25488 "$crc"
		}
	} > "$D/pon/diag.txt"
	printf 'registered: type=1 pid=1\nframes_delivered %s\ndropped_unregistered %s\nunicast_fail %s\n' \
		"$got" "$unreg" "$refused" > "$D/pon/odi_omci.txt"
	sh "$S" "$D" > "$T/s2" 2>&1
}
p="(pon/diag.txt)"
dspeak="peak 501 pages, switch buffer peak 615, by output port 591 0 1 12"
counters
has "$T/s2" "omci frames    : received 531, omcid got 531, sent 533, dropped 0, CRC errors 0  $p" "counters, healthy: OMCI"
has "$T/s2" "downstream     : no drops or errors in the buffer, $dspeak  $p" "counters, healthy: downstream"
has "$T/s2" "upstream       : no rate limit set, buffer peak 6247 pages, no flow went over its threshold  $p" "counters, healthy: upstream"
has "$T/s2" "chip fixes     : none asked for  $p" "chip fixes: the words read on a stick want none"
counters f0=0x31 f1=1
has "$T/s2" "chip fixes     : none asked for  $p" "chip fixes: two words with bit 0 want none"
for v in "f0=0x31" "f2=1" "f0=1 f1=1 f2=0xffff"; do
	# shellcheck disable=SC2086 # one assignment each
	counters $v
	has "$T/s2" "chip fixes     : WANTED: this chip asks for corrections this image does not apply  $p" "chip fixes: wanted ($v)"
done
for v in "f0=0x10031" "f2=0x10000" "f1=fail"; do
	counters "$v"
	has "$T/s2" "chip fixes     : not read  $p" "chip fixes: a busy word or a failed request is not read ($v)"
done
counters recv=536
has "$T/s2" "omci frames    : received 536, omcid got 531, sent 533, dropped 0, CRC errors 0  $p" "OMCI: five frames apart is no loss"
counters recv=537
has "$T/s2" "omci frames    : LOST IN THE STICK: received 537, omcid got 531, sent 533, dropped 0, CRC errors 0  $p" \
	"OMCI: six frames apart is a loss"
counters recv=631 unreg=90 refused=10
has "$T/s2" "omci frames    : received 631, omcid got 531 and missed 100 (stopped or busy), sent 533, dropped 0, CRC errors 0  $p" \
	"OMCI: frames that came while omcid was down are named, not called lost before the kernel"
counters recv=637 unreg=90 refused=10
has "$T/s2" "omci frames    : LOST IN THE STICK: received 637, omcid got 531 and missed 100 (stopped or busy), sent 533, dropped 0, CRC errors 0  $p" \
	"OMCI: a loss on top of those is one"
counters recv=540 crc=9
has "$T/s2" "omci frames    : received 540, omcid got 531, sent 533, dropped 0, CRC errors 9  $p" "OMCI: frames damaged on the fibre are not lost in the stick"
counters recv=4 got=531
has "$T/s2" "omci frames    : received 4, omcid got 531: not compared (more came between the two reads, or the chip count was cleared), sent 533, dropped 0, CRC errors 0  $p" \
	"OMCI: a chip count below ours is not compared"
counters recv=0 got=0 sent=0
has "$T/s2" "omci frames    : NONE RECEIVED since boot: the OLT sends none, or they do not reach the stick, sent 0, dropped 0, CRC errors 0  $p" "OMCI: O5 and nothing received"
counters recv=0 got=0 sent=0 crc=3
has "$T/s2" "omci frames    : received 0, omcid got 0, sent 0, dropped 0, CRC errors 3  $p" "OMCI: frames with a CRC error are not silence"
cp "$D/pon/odi_gpon-status.txt" "$T/status.keep"
printf 'state 5 (O5)\nin_state_s 12\n' > "$D/pon/odi_gpon-status.txt"
counters recv=0 got=0 sent=0
has "$T/s2" "omci frames    : none received yet, only 12 s in O5, sent 0, dropped 0, CRC errors 0  $p" "OMCI: nothing received right after O5 is no verdict"
echo 'state 2 (O2)' > "$D/pon/odi_gpon-status.txt"
counters recv=0 got=0 sent=0
has "$T/s2" "omci frames    : none received since boot (ONU state O2, the OLT talks in O5), sent 0, dropped 0, CRC errors 0  $p" \
	"OMCI: nothing received before O5 is not blamed on the OLT"
mv "$T/status.keep" "$D/pon/odi_gpon-status.txt"
counters recv=0xffffffff got=4294967295
has "$T/s2" "omci frames    : received 4294967295, omcid got 4294967295, sent 533, dropped 0, CRC errors 0  $p" "OMCI: a full 32-bit count"
counters dsdrop=12
has "$T/s2" "downstream     : PACKETS LOST in the buffer: 12 dropped, 0 errors, $dspeak  $p" "downstream: drops speak up"
counters dserr=3
has "$T/s2" "downstream     : PACKET ERRORS in the buffer: 0 dropped, 3 errors, $dspeak  $p" "downstream: errors speak up"
counters q3=0x27ffe t0=0x30d3 port=0
has "$T/s2" "upstream       : RATE LIMIT SET: queue 3 0x00027ffe, T-CONT 0 0x000030d3, port 0x00000000, buffer peak 6247 pages, no flow went over its threshold  $p" \
	"upstream: the limits of a queue, a T-CONT and the port are named"
counters over0=0x80000001 over2=1
has "$T/s2" "upstream       : no rate limit set, buffer peak 6247 pages, went over the threshold: flow 0 31 64  $p" "upstream: the latched flows are named"
counters
rm -f "$D/pon/odi_omci.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "omci frames    : received 531, /proc/odi_omci not in bundle, sent 533, dropped 0, CRC errors 0  $p" "OMCI: nothing to compare with"
# A bundle from before these reads (240 words of the queue window), and a
# read that stopped short.
{ cat "$T/diag.keep"; # shellcheck disable=SC2046
	hexreg 0xf020a8 $(rep 125 0) $(rep 65 0x3ffff) $(rep 50 0); } > "$D/pon/diag.txt"
printf '\n0x000329b8 0x00000000 0x00000001 \n%% register read failed\n' >> "$D/pon/diag.txt"
sh "$S" "$D" > "$T/s2" 2>&1
for k in "omci frames" downstream upstream "chip fixes"; do
	has "$T/s2" "$(printf '%-15s: not read  %s' "$k" "$p")" "an older bundle or a failed read: $k not read"
done
cp "$T/diag.keep" "$D/pon/diag.txt"

n=$(wc -l < "$out")
[ "$n" -le 29 ] && ok "fits a screen ($n lines)" || no "fits a screen" "$n lines"

echo '[ 5.2] safe-mode: event=safe_mode cause=watchdog short_boots=0' >> "$D/dmesg.txt"
sh "$S" "$D" > "$out" 2>&1
# A kernel without printk times: the line is bare, the change still named,
# and no time is made up.
cp "$D/dmesg.txt" "$T/dmesg.keep"
echo 'odi_gpon: event=onu_state from=O5 to=O2 in_state_s=10.000 cause=deactivate_onu_id side=olt onu_id=3' >> "$D/dmesg.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "last change    : from=O5 to=O2 cause=deactivate_onu_id side=olt  (dmesg.txt, no time: the kernel prints no timestamps)" \
	"a bare dmesg line: the change, no time"
has "$T/s2" "left O5        : 4 in retained log: los 2, deactivate_onu_id 2  (dmesg.txt)" "a bare dmesg line still counts as a drop"
sed 's/^\[ *[0-9.]*\] //' "$T/dmesg.keep" > "$D/dmesg.txt"
sh "$S" "$D" > "$T/s2" 2>&1
has "$T/s2" "last change    : from=O4 to=O5 cause=ranging_time side=olt  (dmesg.txt, no time: the kernel prints no timestamps)" \
	"a dmesg with no timestamps at all"
has "$T/s2" "left O5        : 3 in retained log: los 2, deactivate_onu_id 1  (dmesg.txt)" "the drops without timestamps"
has "$T/s2" "LOS / LOF      : 1 / 1 in retained log  (dmesg.txt)" "LOS and LOF without timestamps"
has "$T/s2" "SAFE MODE      : this boot is a safe-mode boot  (dmesg.txt)" "a safe-mode boot without timestamps"
has "$T/s2" "boot count     : boot=1 short_before=0 limit=5 wdt_before=0 wdt_limit=3 prev=wdt_userland uptime=5  (dmesg.txt)" \
	"the boot count without timestamps"
cp "$T/dmesg.keep" "$D/dmesg.txt"
has "$out" "SAFE MODE      : this boot is a safe-mode boot  (dmesg.txt)" "a safe-mode boot is named"
grep -q '^CONFIG STORE' "$out" && no "no config store line without a record" || ok "no config store line without a record"
mkdir -p "$D/config"
printf 'files=lastgood_hs.xml\nbuild=test\nuptime=12\n' > "$D/config/config-reseeded"
sh "$S" "$D" > "$T/s3" 2>&1
has "$T/s3" "CONFIG STORE   : recreated from the image defaults (lastgood_hs.xml), the line identity empty  (config/config-reseeded)" \
	"a store config-reseed.sh recreated is named"
rm -f "$D/config/config-reseeded"

# ------------------------------------------------------ refused VLAN tables
grep -q '^vlan tables' "$out" && no "no refused line without omcli services" || ok "no refused line without omcli services"
echo 'summary live=1 pending=0 dry_run=0 rebuild_pending=0 refused=0' > "$D/pon/omcli_services.txt"
sh "$S" "$D" > "$T/s4" 2>&1
grep -q '^vlan tables' "$T/s4" && no "no refused line at refused=0" || ok "no refused line at refused=0"
echo 'summary live=1 pending=0 dry_run=0 rebuild_pending=0 refused=2' > "$D/pon/omcli_services.txt"
sh "$S" "$D" > "$T/s4" 2>&1
has "$T/s4" "vlan tables    : 2 from the OLT not applied, log/omcid.log says why  (pon/omcli_services.txt)" \
	"refused VLAN tables are named"
rm -f "$D/pon/omcli_services.txt"

# ------------------------------------------------------- an empty bundle
E=$T/empty
mkdir "$E"
sh "$S" "$E" > "$out" 2>&1
rc=$?
[ "$rc" = 0 ] && ok "an empty bundle: exit 0" || no "an empty bundle: exit 0" "rc $rc"
for k in "omci frames" downstream upstream "chip fixes"; do
	has "$out" "$(printf '%-15s: not read  (pon/diag.txt)' "$k")" "empty: $k not read"
done
for k in image uptime "onu state" "mib resets" optics "host link" "previous boot" "boot count"; do
	grep -q "^$k *: .*not in bundle" "$out" && ok "empty: $k says not in bundle" ||
		no "empty: $k says not in bundle" "$(grep "^$k" "$out")"
done
has "$out" "last change    : unread (no dmesg.txt)" "empty: no dmesg, no state change claimed"
has "$out" "left O5        : unread" "empty: no O5 count claimed"
has "$out" "alarms now     : unread (no alarm-status lines in pon/diag.txt)" "empty: alarms unread, not none"
if sh "$S" "$T/none" > /dev/null 2>&1; then no "a missing directory is refused"; else ok "a missing directory is refused"; fi

# ------------------------------------------------- diag-bundle.sh end to end
# Every device command is a stub; omcli state prints a serial that the
# config store also holds, so the scrub has something to mask.
SN=ABCD12345678
PW=Ploam-Pw-4711
mkdir -p "$T/bin" "$T/cfg" "$T/log"
for c in i2cdump i2cget i2cset nv wget; do
	printf '#!/bin/sh\nexit 1\n' > "$T/bin/$c"
done
printf '#!/bin/sh\ncat >> %s\ncat %s\n' "$T/diag.stdin" "$D/pon/diag.txt" > "$T/bin/diag"
# The boot count line goes into SUMMARY.txt whole: the serial and the
# password planted in it must come out masked and redacted there.
printf '#!/bin/sh\necho "[ 1.0] safe-mode: event=boot_count boot=1 sn=%s pw=%s"\n' "$SN" "$PW" > "$T/bin/dmesg"
printf '#!/bin/sh\necho "syslog line"\n' > "$T/bin/logread"
cat > "$T/bin/omcli" <<EOF
#!/bin/sh
case "\$1" in
state) [ -z "\${STATE_FAIL:-}" ] || exit 1
	printf 'serial     : %s\nonu state  : O5\nmib resets : olt 0  local 0  olt in last 600 s 0  loop no  (loops 0)\n' "$SN" ;;
frames) printf '%s\n' "\${PCAP_TEXT:-frames, nothing to hide}" > "\$3" ;;
voip) if [ "\$2" = --secrets-list ]; then
		[ -z "\${VOIP_FAIL:-}" ] || { echo partial; exit 1; }
		[ -z "\${VOIP_SECRET:-}" ] || echo "\$VOIP_SECRET"
	else
		echo voip
	fi ;;
*) echo "\$1" ;;
esac
EOF
# sed and awk as a BSD system has them, where it matters here: sed -i
# takes the next argument as a backup suffix, so the bundle must not use
# it; awk refuses a -v value with a newline in it ("newline in string").
# SED_FAIL_ON makes sed fail on the files whose path contains it. Both
# also refuse to run outside the C locale, as a BSD sed or awk can fail on
# a byte that is not valid UTF-8: the bundle runs under LC_ALL=C, and
# run_bundle starts it in a UTF-8 locale to see that it sets it.
# OD_FAIL makes od fail with no output, which tr in the hex step hides.
real_od=$(command -v od)
cat > "$T/bin/od" <<STUB
#!/bin/sh
[ -z "\${OD_FAIL:-}" ] || exit 1
exec "$real_od" "\$@"
STUB
real_sed=$(command -v sed)
real_awk=$(command -v awk)
cat > "$T/bin/sed" <<STUB
#!/bin/sh
[ "\${LC_ALL:-}" = C ] || { echo "sed: not in the C locale" >&2; exit 1; }
for a; do
	case "\$a" in -i*) echo "sed: -i is not portable" >&2; exit 1 ;; esac
	case "\${SED_FAIL_ON:-}" in ?*) case "\$a" in *"\$SED_FAIL_ON"*) echo "sed: injected failure" >&2; exit 1 ;; esac ;; esac
done
exec "$real_sed" "\$@"
STUB
# SORT_FAIL_ON makes sort fail on a file whose name ends in it, the way a
# sort that runs out of memory or /tmp fails partway through the scrub.
real_sort=$(command -v sort)
cat > "$T/bin/sort" <<STUB
#!/bin/sh
for a; do
	case "\${SORT_FAIL_ON:-}" in ?*) case "\$a" in *"/\$SORT_FAIL_ON") echo "sort: injected failure" >&2; exit 2 ;; esac ;; esac
done
exec "$real_sort" "\$@"
STUB
cat > "$T/bin/awk" <<STUB
#!/bin/sh
[ "\${LC_ALL:-}" = C ] || { echo "awk: not in the C locale" >&2; exit 2; }
nl='
'
v=0
for a; do
	if [ "\$v" = 1 ]; then
		case "\$a" in *"\$nl"*) echo "awk: newline in string" >&2; exit 2 ;; esac
	fi
	v=0
	[ "\$a" = -v ] && v=1
done
exec "$real_awk" "\$@"
STUB
chmod +x "$T/bin/"*
printf 'GPON_SN=%s\nGPON_PLOAM_PASSWD=%s\nELAN_MAC_ADDR=0a1b2c3d4eff\n' "$SN" "$PW" > "$T/cfg/odi.conf"
# A password the store keeps XML-escaped, and a log that quotes it as omcid
# and the driver see it.
XPW='Pw&amp;Xy9'
# MACs of the stick in the spellings of the config store (issue 530): the
# base MAC 0a1b2c3d4eff, its next ones (the last byte carries), plain hex,
# groups of four digits, upper and lower case. NOTMAC holds a lookalike
# that is not in a MAC key, and a MAC key with a value that is no MAC.
{
	printf '<Config Name="ROOT">\n\t<Dir Name="MIB_TABLE">\n\t\t<Value Name="LOID_PASSWD" Value="%s"/>\n' "$XPW"
	printf '\t\t<Value Name="MacAddr" Value="0a1b2c3d4f00"/>\n\t\t<Value Name="RGWANIndex" Value="1"/>\n'
	printf '\t\t<Value Name="WLAN_MAC_ADDR" Value="0A:1B:2C:3D:50:05"/>\n\t\t<Value Name="NOTMAC" Value="deadbeefcafe"/>\n\t</Dir>\n'
	printf '\t<Dir Name="EPON_LLID_TBL"> <!--index=0-->\n\t\t<Value Name="macAddr" Value="0a1b:2c3d:4eff"/>\n\t</Dir>\n'
	printf '\t<Dir Name="EPON_LLID_TBL"> <!--index=1-->\n\t\t<Value Name="macAddr" Value="0A1B:2C3D:4F00"/>\n\t</Dir>\n'
	printf '\t<Dir Name="EPON_LLID_TBL"> <!--index=7-->\n\t\t<Value Name="macAddr" Value="0a1b:2c3d:4f06"/>\n\t</Dir>\n'
	printf '\t<Dir Name="EPON_LLID_TBL"> <!--index=8-->\n\t\t<Value Name="macAddr" Value="0000:0000:0000"/>\n\t\t<Value Name="macAddr" Value="not a mac"/>\n\t</Dir>\n</Config>\n'
} > "$T/cfg/lastgood.xml"
printf 'a log line\nlogin with Pw&Xy9 failed\narp 0a:1b:2c:3d:4f:03 and 0A1B-2C3D-4F04 and 0a1b.2c3d.4f05 and 0A1B2C3D4F02\nnot a mac deadbeefcafe 0a1b2c3d4f07\n' > "$T/log/messages"
# rss.txt reads PROC_DIR: two processes, one with a blank in its name,
# a kernel thread without VmRSS, and an entry that is not a PID.
mkdir -p "$T/proc/1" "$T/proc/2" "$T/proc/240" "$T/proc/sys"
printf 'Name:\tinit\nState:\tS (sleeping)\nVmRSS:\t     512 kB\n' > "$T/proc/1/status"
printf 'Name:\tkthreadd\nState:\tS (sleeping)\n' > "$T/proc/2/status"
printf 'Name:\tomcid worker\nState:\tS (sleeping)\nVmRSS:\t    2048 kB\n' > "$T/proc/240/status"
printf 'Name:\tnot a pid\nVmRSS:\t    9999 kB\n' > "$T/proc/sys/status"
run_bundle() {
	LC_ALL=en_US.UTF-8 CONFIG_DIR="$T/cfg" LOG_DIR="$T/log" GPON_PROC_DIR="$T/nogpon" PROC_DIR="$T/proc" PATH="$T/bin:$PATH" \
		METRICS_TIMEOUT_S=1 STEP_TIMEOUT_S=2 timeout 120 sh "$B" "$@" > "$T/run.out" 2>&1
}
run_bundle "$T/out.tar.gz"
[ "$(tail -n 1 "$T/run.out")" = "$T/out.tar.gz" ] && ok "the bundle is written" || no "the bundle is written" "$(cat "$T/run.out")"
mkdir "$T/x"
tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
X=$T/x/odi-diag
for f in README.md SUMMARY.txt rss.txt df.txt; do
	[ -s "$X/$f" ] && ok "the bundle has $f" || no "the bundle has $f"
	awk -v f="$f" '$3 == f { n++ } END { exit !n }' "$X/MANIFEST.txt" && ok "MANIFEST lists $f" ||
		no "MANIFEST lists $f" "$(cat "$X/MANIFEST.txt")"
done
awk '$3 == "SUMMARY.txt" && $1 == 0 { n++ } END { exit !n }' "$X/MANIFEST.txt" && ok "the summary step is listed with status 0" ||
	no "the summary step is listed with status 0" "$(grep SUMMARY "$X/MANIFEST.txt")"
printf '    2048 kB     240  omcid worker\n     512 kB       1  init\n' > "$T/rss.want"
cmp -s "$T/rss.want" "$X/rss.txt" && ok "rss.txt: largest first, whole names, no kernel thread, PIDs only" ||
	no "rss.txt: largest first, whole names, no kernel thread, PIDs only" "$(cat "$X/rss.txt")"
awk '$3 == "rss.txt" && $1 == 0 { n++ } END { exit !n }' "$X/MANIFEST.txt" && ok "the rss step is listed with status 0" ||
	no "the rss step is listed with status 0" "$(grep rss "$X/MANIFEST.txt")"
grep -q '^- Identity: masked' "$X/README.md" && ok "README: identity masked" || no "README: identity masked" "$(cat "$X/README.md")"
grep -q '^| ONU state, alarms' "$X/README.md" && ok "README: the where-to-look table" || no "README: the where-to-look table"
grep -q '^optics         : rx -22.92 dBm' "$X/SUMMARY.txt" && ok "the summary has the optics from the diag batch" ||
	no "the summary has the optics from the diag batch" "$(cat "$X/SUMMARY.txt")"
grep -q '^identity       : masked' "$X/SUMMARY.txt" && ok "the summary says masked" || no "the summary says masked"
grep -qx 'GPON_PLOAM_PASSWD=REDACTED' "$X/config/odi.conf" && ok "the config copy is redacted (awk takes the key list on one line)" ||
	no "the config copy is redacted" "$(cat "$X/config/odi.conf" 2>&1; grep -i awk "$T/run.out")"
grep -q -e 'not portable' -e 'newline in string' -e 'not in the C locale' "$T/run.out" &&
	no "no sed -i, no multi-line awk -v, and everything in the C locale" "$(cat "$T/run.out")" ||
	ok "no sed -i, no multi-line awk -v, and everything in the C locale"
if grep -r -l -i -F -e "$SN" -e "$PW" "$X"; then no "neither the serial nor the password is in any file of the bundle"; else ok "neither the serial nor the password is in any file of the bundle"; fi
# The stick MACs, in every spelling, are masked (config copies and logs).
macleft=
for m in 0a1b2c3d4eff 0a1b2c3d4f00 0a1b2c3d4f03 0a1b2c3d4f04 0a1b2c3d4f05 0a1b2c3d4f06 0a1b2c3d4f02 0a1b2c3d5005; do
	for sp in "$m" "$(printf '%s' "$m" | tr a-f A-F)" "$(printf '%s' "$m" | sed 's/../&:/g; s/:$//')" "$(printf '%s' "$m" | sed 's/../&-/g; s/-$//')" \
		"$(printf '%s' "$m" | sed 's/..../&:/g; s/:$//')" "$(printf '%s' "$m" | sed 's/..../&./g; s/\.$//')" "$(printf '%s' "$m" | tr a-f A-F | sed 's/..../&:/g; s/:$//')"; do
		grep -r -q -F -- "$sp" "$X" && macleft="$macleft $sp"
	done
done
[ -z "$macleft" ] && ok "no spelling of the stick MACs (base to base+7) is in any file" || no "no spelling of the stick MACs (base to base+7) is in any file" "left:$macleft"
grep -q 'Name="MacAddr" Value="MASKED"' "$X/config/lastgood.xml" && ok "MacAddr (plain hex, base+1) is masked" || no "MacAddr (plain hex, base+1) is masked" "$(grep MacAddr "$X/config/lastgood.xml")"
grep -q 'Name="macAddr" Value="MASKED"' "$X/config/lastgood.xml" && ok "EPON_LLID_TBL macAddr in four-digit groups is masked" || no "EPON_LLID_TBL macAddr in four-digit groups is masked" "$(grep macAddr "$X/config/lastgood.xml")"
grep -q 'Name="macAddr" Value="MASKED"' "$X/config/lastgood.xml" && ok "the last derived LLID entry (base+7) is masked" || no "the last derived LLID entry (base+7) is masked"
grep -q 'Name="WLAN_MAC_ADDR" Value="MASKED"' "$X/config/lastgood.xml" && ok "WLAN_MAC_ADDR in colon form is masked" || no "WLAN_MAC_ADDR in colon form is masked" "$(grep WLAN "$X/config/lastgood.xml")"
grep -q 'Name="NOTMAC" Value="deadbeefcafe"' "$X/config/lastgood.xml" && ok "a MAC-shaped value in another key is untouched" || no "a MAC-shaped value in another key is untouched"
grep -q 'Value="0000:0000:0000"' "$X/config/lastgood.xml" && grep -q 'Value="not a mac"' "$X/config/lastgood.xml" && ok "an all-zero MAC and a non-MAC value in a MAC key are untouched" || no "an all-zero MAC and a non-MAC value in a MAC key are untouched"
grep -q 'RGWANIndex" Value="1"' "$X/config/lastgood.xml" && ok "the entry next to MacAddr is untouched" || no "the entry next to MacAddr is untouched"
grep -q 'not a mac deadbeefcafe 0a1b2c3d4f07' "$X/log/messages" && ok "base+8 (0a1b2c3d4f07) and a lookalike in a log line are untouched" || no "base+8 (0a1b2c3d4f07) and a lookalike in a log line are untouched" "$(cat "$X/log/messages")"
has "$X/SUMMARY.txt" "boot count     : boot=1 sn=MASKED pw=REDACTED  (dmesg.txt)" "the summary is scrubbed: serial masked, password redacted"
[ "$(grep -cx 'register get 0x16000 2' "$T/diag.stdin")" = 4 ] && ok "the diag batch samples the last classifier row four times" ||
	no "the diag batch samples the last classifier row four times" "$(cat "$T/diag.stdin")"
for a in 0x21c10 0x21c14 0x21a74 0x21a00; do
	grep -qx "register get $a 1" "$T/diag.stdin" && ok "the diag batch reads $a" || no "the diag batch reads $a"
done
grep -q '^| the classifier row the last packet hit |.*0x1ff alone does not mean that no rule matched' "$X/README.md" &&
	ok "README: how to read the classifier samples, 0x1ff alone is not a miss" ||
	no "README: how to read the classifier samples, 0x1ff alone is not a miss" "$(grep 'classifier row' "$X/README.md")"
grep -qx 'register get 0x701040 1' "$T/diag.stdin" && ok "the diag batch reads DSF_LOS_SETUP (0x701040)" ||
	no "the diag batch reads DSF_LOS_SETUP (0x701040)" "$(cat "$T/diag.stdin")"
for c in "0xf020a8 329" "0xf0a060 2" "0xf0a100 1" "0x23100 1" "0x2d028 4" "0x1c098 2" "0x706000 1" "0x703000 1" "0x329b8 6"; do
	[ "$(grep -cx "register get $c" "$T/diag.stdin")" = 1 ] && ok "the diag batch reads $c" || no "the diag batch reads $c"
done
printf 'register set 0x1c 0x1000%s\nregister get 0x20 1\n' 0 1 2 > "$T/fuse.want"
grep -x -A1 'register set .*' "$T/diag.stdin" | grep -v '^--' | cmp -s - "$T/fuse.want" &&
	ok "the diag batch asks for the three chip words, each read right after, and writes nothing else" ||
	no "the diag batch asks for the three chip words, each read right after, and writes nothing else" "$(cat "$T/diag.stdin")"
[ "$(grep -cx 'register get 0x706c00 34' "$T/diag.stdin")" = 2 ] && ok "the idle bytes are read twice" || no "the idle bytes are read twice"
# The stub answers every run with the same text: three runs, two kept.
grep -B1 -x 'gpon get onu-state' "$T/diag.stdin" | grep -qx 'register get 0x706c00 34' && [ "$(grep -c '^Rx Power: ' "$X/pon/diag.txt")" = 2 ] &&
	grep -q '^# 0x706c00: idle bytes in the grants from uptime ' "$X/pon/diag.txt" &&
	ok "the first read of the idle bytes is dropped" || no "the first read of the idle bytes is dropped" "$(cat "$X/pon/diag.txt")"
awk -v n="$(wc -c < "$X/pon/diag.txt")" '$3 == "pon/diag.txt" { k++; if ($1 == 0 && $2 == n) g++ } END { exit !(k == 1 && g == 1) }' "$X/MANIFEST.txt" &&
	ok "MANIFEST lists pon/diag.txt once, whole" || no "MANIFEST lists pon/diag.txt once, whole" "$(grep diag.txt "$X/MANIFEST.txt")"
for c in rx-power tx-power temperature bias-current voltage; do
	grep -qx "pon get transceiver $c" "$T/diag.stdin" && ok "the diag batch reads $c" || no "the diag batch reads $c" "$(cat "$T/diag.stdin")"
done
grep -q 'pon get transceiver' "$T/run.out" && no "no error about the diag batch" "$(cat "$T/run.out")" || ok "no error about the diag batch"

# diag missing its answer: the bundle is written, the step listed as failed.
cp "$T/bin/diag" "$T/diagbin.keep"
printf '#!/bin/sh\ncat > /dev/null\nexit 1\n' > "$T/bin/diag"
rm -rf "$T/x" && mkdir "$T/x"
run_bundle "$T/out.tar.gz" && tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
grep -q '^1 .* pon/diag.txt$' "$X/MANIFEST.txt" && ok "a failing diag is listed as failed" || no "a failing diag is listed as failed" "$(cat "$T/run.out")"
has "$X/SUMMARY.txt" "omci frames    : not read  (pon/diag.txt)" "and its counters read not read"
has "$X/pon/diag.txt" "# 0x706c00: not read, the read that clears it failed" "idle bytes nothing cleared are not collected"
mv "$T/diagbin.keep" "$T/bin/diag"

rm -rf "$T/x"
mkdir "$T/x"
run_bundle --full "$T/full.tar.gz"
tar -xzf "$T/full.tar.gz" -C "$T/x" 2>/dev/null
grep -q '^- Identity: NOT masked' "$T/x/odi-diag/README.md" && ok "README with --full: NOT masked, share privately" ||
	no "README with --full: NOT masked" "$(cat "$T/x/odi-diag/README.md")"
has "$T/x/odi-diag/SUMMARY.txt" "boot count     : boot=1 sn=$SN pw=REDACTED  (dmesg.txt)" "--full: the summary keeps the serial and still redacts the password"
grep -q '^identity       : KEPT, taken with --full' "$T/x/odi-diag/SUMMARY.txt" && ok "the summary with --full says KEPT" ||
	no "the summary with --full says KEPT" "$(grep identity "$T/x/odi-diag/SUMMARY.txt")"

# A scrub that fails on one file fails the whole bundle: no file leaves
# unscrubbed, and no tar.gz is left behind. Only the lines of a file that
# hold a value reach sed, in sub.in (test/diag_scrub_test.sh fails sed on a
# whole file, the other way in).
rm -f "$T/out.tar.gz"
SED_FAIL_ON=/sub.in run_bundle "$T/out.tar.gz"
rc=$?
[ "$rc" != 0 ] && [ ! -e "$T/out.tar.gz" ] && ok "a failed scrub fails the bundle and leaves no file" ||
	no "a failed scrub fails the bundle and leaves no file" "rc $rc: $(cat "$T/run.out")"
grep -q 'scrub failed' "$T/run.out" && ok "and says which step" || no "and says which step" "$(cat "$T/run.out")"

# So does a failure while the rules are built: an empty or short rule list
# used to skip the scrub and pack the bundle as collected. An archive left
# from an earlier run goes too, so nothing is there to fetch.
for f in secrets idents rules rules.u; do
	echo old > "$T/out.tar.gz"
	SORT_FAIL_ON=$f run_bundle "$T/out.tar.gz"
	rc=$?
	[ "$rc" != 0 ] && [ ! -e "$T/out.tar.gz" ] && ok "a failed sort of $f fails the bundle and leaves no file" ||
		no "a failed sort of $f fails the bundle and leaves no file" "rc $rc: $(cat "$T/run.out")"
	grep -q 'scrub failed' "$T/run.out" && ok "and says so ($f)" || no "and says so ($f)" "$(cat "$T/run.out")"
done

# The hex of a value: an od that fails is not hidden by the tr after it.
echo old > "$T/out.tar.gz"
OD_FAIL=1 run_bundle "$T/out.tar.gz"
rc=$?
[ "$rc" != 0 ] && [ ! -e "$T/out.tar.gz" ] && ok "a failed od fails the bundle and leaves no file" ||
	no "a failed od fails the bundle and leaves no file" "rc $rc: $(cat "$T/run.out")"
grep -q 'cannot turn a value into hex' "$T/run.out" && ok "and says so (od)" || no "and says so (od)" "$(cat "$T/run.out")"

# A tab inside a value would split its rule and leave part of it in clear.
cp "$T/cfg/odi.conf" "$T/odi.conf.keep"
printf 'GPON_SN=%s\nGPON_PLOAM_PASSWD=Ab\tcdefgh\n' "$SN" > "$T/cfg/odi.conf"
echo old > "$T/out.tar.gz"
run_bundle "$T/out.tar.gz"
rc=$?
[ "$rc" != 0 ] && [ ! -e "$T/out.tar.gz" ] && ok "a value with a tab fails the bundle and leaves no file" ||
	no "a value with a tab fails the bundle and leaves no file" "rc $rc: $(cat "$T/run.out")"
grep -q 'a value holds a tab' "$T/run.out" && ok "and says so (tab)" || no "and says so (tab)" "$(cat "$T/run.out")"
mv "$T/odi.conf.keep" "$T/cfg/odi.conf"

# The pcap: in the bundle, untouched by the scrub, when no value shows in
# it; withheld when one does.
rm -rf "$T/x" && mkdir "$T/x"
run_bundle "$T/out.tar.gz" && tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
grep -qx 'frames, nothing to hide' "$T/x/odi-diag/pon/omci.pcap" 2>/dev/null && ok "a clean pcap is in the bundle as captured" ||
	no "a clean pcap is in the bundle as captured" "$(ls -R "$T/x" | head -40)"
grep -q 'Pw&Xy9\|Pw&amp;Xy9' "$T/x/odi-diag/log/messages" 2>/dev/null &&
	no "an XML-escaped password is scrubbed in its decoded spelling too" "$(cat "$T/x/odi-diag/log/messages")" ||
	ok "an XML-escaped password is scrubbed in its decoded spelling too"
rm -rf "$T/x" && mkdir "$T/x"
PCAP_TEXT="frame with $PW in it" run_bundle "$T/out.tar.gz" && tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
[ ! -e "$T/x/odi-diag/pon/omci.pcap" ] && ok "a pcap with a secret in it is withheld" || no "a pcap with a secret in it is withheld"
grep -q 'omci.pcap (withheld: a secret or identity value showed in it)' "$T/x/odi-diag/MANIFEST.txt" &&
	ok "and the manifest says why" || no "and the manifest says why" "$(cat "$T/x/odi-diag/MANIFEST.txt" 2>&1)"

# A pcap the scrub would change (the password in hex, which the pcap
# check does not look for) arrives byte for byte: the scrub never runs
# over it.
rm -rf "$T/x" && mkdir "$T/x"
HEXPW=$(printf '%s' "$PW" | od -An -v -tx1 | tr -d ' \n')
PCAP_TEXT="frame $HEXPW" run_bundle "$T/out.tar.gz" && tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
[ "$(cat "$T/x/odi-diag/pon/omci.pcap" 2>/dev/null)" = "frame $HEXPW" ] && ok "the pcap is not touched by the scrub" ||
	no "the pcap is not touched by the scrub" "$(cat "$T/x/odi-diag/pon/omci.pcap" 2>&1)"
n=$(grep -c 'pon/omci.pcap' "$T/x/odi-diag/MANIFEST.txt")
[ "$n" = 1 ] && ok "MANIFEST lists the pcap once" || no "MANIFEST lists the pcap once" "$(cat "$T/x/odi-diag/MANIFEST.txt")"

# A SIP password from omcid's list is scrubbed from the logs.
printf 'a log line\nregister with SipSecret77 failed\n' > "$T/log/messages"
rm -rf "$T/x" && mkdir "$T/x"
VOIP_SECRET=SipSecret77 run_bundle "$T/out.tar.gz" && tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
grep -q 'register with REDACTED failed' "$T/x/odi-diag/log/messages" 2>/dev/null &&
	ok "a SIP secret from omcid's list is scrubbed" || no "a SIP secret from omcid's list is scrubbed" "$(cat "$T/x/odi-diag/log/messages" 2>&1)"

# No SIP list (the list fails, or omcid does not answer at all). With
# phone lines off there is nothing to scrub: the bundle is whole.
for how in VOIP_FAIL STATE_FAIL; do
	rm -rf "$T/x" && mkdir "$T/x" && rm -f "$T/out.tar.gz"
	if [ "$how" = VOIP_FAIL ]; then VOIP_FAIL=1 run_bundle "$T/out.tar.gz"; else STATE_FAIL=1 run_bundle "$T/out.tar.gz"; fi
	rc=$?
	tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
	[ "$rc" = 0 ] && [ -f "$T/x/odi-diag/log/messages" ] && [ -f "$T/x/odi-diag/syslog.txt" ] &&
		ok "no SIP list, phone lines off ($how): the bundle is whole" ||
		no "no SIP list, phone lines off ($how): the bundle is whole" "rc $rc: $(cat "$T/run.out")"
	grep -q 'OMCI_POTS_PORTS is off, none to scrub' "$T/x/odi-diag/MANIFEST.txt" 2>/dev/null &&
		ok "and the manifest says why ($how)" || no "and the manifest says why ($how)"
done

# With phone lines on, the free-text logs and the pcap stay out, the rest
# is written, and MANIFEST and README say why.
cp "$T/cfg/odi.conf" "$T/odi.conf.keep"
printf 'OMCI_POTS_PORTS=1\n' >> "$T/cfg/odi.conf"
for how in VOIP_FAIL STATE_FAIL; do
	rm -rf "$T/x" && mkdir "$T/x" && rm -f "$T/out.tar.gz"
	if [ "$how" = VOIP_FAIL ]; then VOIP_FAIL=1 run_bundle "$T/out.tar.gz"; else STATE_FAIL=1 run_bundle "$T/out.tar.gz"; fi
	rc=$?
	tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
	X=$T/x/odi-diag
	[ "$rc" = 0 ] && [ -f "$X/MANIFEST.txt" ] && ok "no SIP list, phone lines on ($how): a bundle is written" ||
		no "no SIP list, phone lines on ($how): a bundle is written" "rc $rc: $(cat "$T/run.out")"
	left=$(ls "$X/log" 2>/dev/null; for x in syslog.txt dmesg.txt ramlog_prev.txt pon/omci.pcap; do [ -e "$X/$x" ] && echo "$x"; done)
	[ -z "$left" ] && ok "and the logs and the pcap are left out ($how)" || no "and the logs and the pcap are left out ($how)" "$left"
	grep -q 'log/messages (withheld: omcid gave no SIP secret list' "$X/MANIFEST.txt" &&
		grep -q 'syslog.txt (withheld' "$X/MANIFEST.txt" &&
		ok "and the manifest says why ($how)" || no "and the manifest says why ($how)" "$(cat "$X/MANIFEST.txt")"
	awk '($3 == "syslog.txt" || $3 == "log/messages") && !/withheld/ { n++ } END { exit n != 0 }' "$X/MANIFEST.txt" &&
		ok "and lists them only as withheld ($how)" || no "and lists them only as withheld ($how)" "$(cat "$X/MANIFEST.txt")"
	grep -q '^- Left out: the logs and the pcap' "$X/README.md" && ok "and README says so ($how)" ||
		no "and README says so ($how)" "$(cat "$X/README.md")"
	[ -f "$X/config/odi.conf" ] && [ -f "$X/ps.txt" ] && ok "and the rest is there ($how)" ||
		no "and the rest is there ($how)" "$(ls -R "$X" | head -30)"
done
# A second, later OMCI_POTS_PORTS line does not turn phone lines off for
# the bundle: omcid and flash take the first line for a key.
printf 'OMCI_POTS_PORTS=0\n' >> "$T/cfg/odi.conf"
rm -rf "$T/x" && mkdir "$T/x" && rm -f "$T/out.tar.gz"
VOIP_FAIL=1 run_bundle "$T/out.tar.gz"
tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
[ ! -e "$T/x/odi-diag/log/messages" ] && [ ! -e "$T/x/odi-diag/syslog.txt" ] &&
	ok "a later OMCI_POTS_PORTS=0 line does not ship the logs" ||
	no "a later OMCI_POTS_PORTS=0 line does not ship the logs" "$(ls "$T/x/odi-diag" "$T/x/odi-diag/log" 2>&1)"
mv "$T/odi.conf.keep" "$T/cfg/odi.conf"

# ------------------------------------------------- the masking gaps of 530
# fresh_bundle ARGS...: run the bundle and unpack it into $X.
fresh_bundle() {
	rm -rf "$T/x" "$T/out.tar.gz" && mkdir "$T/x"
	run_bundle "$@" "$T/out.tar.gz"
	tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null || no "the bundle is written ($*)" "$(cat "$T/run.out")"
	X=$T/x/odi-diag
}

# A MAC key that holds more than one MAC: the stock store writes 16 bytes for
# an LLID macAddr. The MACs here are made up and not derived from the ELAN
# one, so only the long value can have them masked.
cp "$T/cfg/lastgood.xml" "$T/lastgood.keep"
cp "$T/log/messages" "$T/messages.keep"
L1=02a1:b2c3:d4e5:02a1:b2c3:d4e6:02a1:b2c3
L2='06 FA EE DD CC BB 06 FA EE DD CC BC 0'
{
	printf '<Value Name="macAddr" Value="%s"/>\n' "$L1"
	printf '<Value Name="MacAddr" Value="%s"/>\n' "$L2"
	printf '<Value Name="macAddr" Value="0000:0000:0000:0000:0000:0000:0000:0000"/>\n'
	printf '<Value Name="macAddr" Value="0ebb:ccdd"/>\n'
} > "$T/cfg/lastgood.xml"
cp "$T/cfg/lastgood.xml" "$T/cfg/lastgood_hs.xml"
{
	echo "inner 02:a1:b2:c3:d4:e5 and 02A1B2C3D4E6 and 06fa.eedd.ccbc"
	echo "whole 02a1b2c3d4e502a1b2c3d4e602a1b2c3"
	echo "upper 02A1-B2C3-D4E5-02A1-B2C3-D4E6-02A1-B2C3"
	echo "spaced 02 a1 b2 c3 d4 e5 02 a1 b2 c3 d4 e6 02 a1 b2 c3"
	echo "ashex $(printf '%s' "$L1" | od -An -v -tx1 | tr -d ' \n')"
	echo "ashexsp $(printf '%s' "$L1" | od -An -v -tx1 | tr 'a-f' 'A-F' | tr -s ' \n' ' ' | sed 's/^ //; s/ $//')"
} > "$T/log/messages"
fresh_bundle
for f in lastgood.xml lastgood_hs.xml; do
	has "$X/config/$f" '<Value Name="macAddr" Value="MASKED"/>' "$f: a 16-byte macAddr is masked whole"
	has "$X/config/$f" '<Value Name="MacAddr" Value="MASKED"/>' "$f: an odd length, spaces and upper case too"
	has "$X/config/$f" '<Value Name="macAddr" Value="0000:0000:0000:0000:0000:0000:0000:0000"/>' "$f: a long all-zero value stays"
	has "$X/config/$f" '<Value Name="macAddr" Value="0ebb:ccdd"/>' "$f: a value shorter than a MAC stays"
done
grep -r -i -E '02[ :.-]?a1[ :.-]?b2|b2[ :.-]?c3|06[ :.-]?fa|ee[ :.-]?dd' "$X" > "$T/left" &&
	no "no part of a long MAC value is in any file" "$(cat "$T/left")" || ok "no part of a long MAC value is in any file"
has "$X/log/messages" "inner MASKED and MASKED and MASKED" "the MACs inside a long value are masked on their own"
has "$X/log/messages" "whole MASKED" "the long value run together is masked whole"
has "$X/log/messages" "upper MASKED" "and with other separators, upper case"
has "$X/log/messages" "spaced MASKED" "and space-separated"
has "$X/log/messages" "ashex MASKED" "and as the hex of its text"
has "$X/log/messages" "ashexsp MASKED" "and as spaced upper case hex"
# ELAN_MAC_ADDR longer than a MAC: no second mask from the identity keys.
printf 'ELAN_MAC_ADDR=0a1b2c3d4eff0a1b\n' > "$T/cfg/odi.conf.long"
cp "$T/cfg/odi.conf" "$T/odi.conf.keep"
cp "$T/cfg/odi.conf.long" "$T/cfg/odi.conf"
printf 'derived 0a1b2c3d4f06 long 0a1b2c3d4eff0a1b\n' > "$T/log/messages"
fresh_bundle
has "$X/config/odi.conf" "ELAN_MAC_ADDR=MASKED" "a long ELAN_MAC_ADDR is masked whole"
has "$X/log/messages" "derived MASKED long MASKED" "and the MACs counted up from its first one too"
mv "$T/odi.conf.keep" "$T/cfg/odi.conf"
rm -f "$T/cfg/odi.conf.long"
cp "$T/messages.keep" "$T/log/messages"
printf '<Value Name="macAddr" Value="%s"/>\n' "$L1" > "$T/cfg/lastgood.xml"
printf 'whole %s\n' "$L1" > "$T/log/messages"
fresh_bundle --full
has "$X/config/lastgood.xml" "<Value Name=\"macAddr\" Value=\"$L1\"/>" "--full: a long MAC value stays"
has "$X/log/messages" "whole $L1" "--full: and in the logs"
mv "$T/lastgood.keep" "$T/cfg/lastgood.xml"
mv "$T/messages.keep" "$T/log/messages"
rm -f "$T/cfg/lastgood_hs.xml"

# SSH key fingerprints: dropbear logs one at every key login. Made up.
cp "$T/log/messages" "$T/messages.keep"
cp "$T/bin/logread" "$T/logread.keep"
FP=SHA256:AbCdEfGhIjKlMnOpQrStUvWxYz0123456789+/AbCdE
MD=0f:1e:2d:3c:4b:5a:69:78:87:96:a5:b4:c3:d2:e1:f0
SH=0f:1e:2d:3c:4b:5a:69:78:87:96:a5:b4:c3:d2:e1:f0:11:22:33:44
printf '#!/bin/sh\necho "dropbear[9]: Pubkey auth succeeded for %s with ssh-ed25519 key %s from 192.0.2.7:5000"\n' "'root'" "$FP" > "$T/bin/logread"
{
	echo "Generated hostkey /var/config/k, fingerprint is $FP"
	echo "old: key md5 $MD from x"
	echo "older: key sha1!! $SH from x"
	echo "md5 of the image ok, sha256: 00ff"
} > "$T/log/messages"
rm -rf "$T/x" "$T/out.tar.gz" && mkdir "$T/x"
run_bundle "$T/out.tar.gz" && tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
X=$T/x/odi-diag
grep -r -e 'AbCdEfGh' -e '0f:1e:2d' "$X" > "$T/left" && no "no key fingerprint is in any file" "$(cat "$T/left")" ||
	ok "no key fingerprint is in any file"
has "$X/syslog.txt" "dropbear[9]: Pubkey auth succeeded for 'root' with ssh-ed25519 key SHA256:MASKED from 192.0.2.7:5000" "a key login line keeps the rest"
has "$X/log/messages" "Generated hostkey /var/config/k, fingerprint is SHA256:MASKED" "a host key fingerprint is masked"
has "$X/log/messages" "old: key md5 MASKED from x" "the md5 form is masked"
has "$X/log/messages" "older: key sha1!! MASKED from x" "the sha1!! form is masked"
has "$X/log/messages" "md5 of the image ok, sha256: 00ff" "other md5 and sha256 words stay"
rm -rf "$T/x" "$T/full.tar.gz" && mkdir "$T/x"
run_bundle --full "$T/full.tar.gz" && tar -xzf "$T/full.tar.gz" -C "$T/x" 2>/dev/null
has "$X/log/messages" "old: key md5 $MD from x" "--full: fingerprints stay"
mv "$T/messages.keep" "$T/log/messages"
mv "$T/logread.keep" "$T/bin/logread"

# The module date code (A0h 84-91) and CC_EXT (95) next to the serial. The
# date is made up: 991231 and lot ZQ.
cp "$T/bin/i2cdump" "$T/i2cdump.keep"
cat > "$T/bin/i2cdump" <<'EOF'
#!/bin/sh
[ "$*" = "-y 0 0x50" ] || exit 1
echo "     0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f    0123456789abcdef"
echo "40: 00 00 00 00 53 45 52 49 41 4c 31 32 33 34 35 36    ....SERIAL123456"
echo "50: 37 38 39 30 39 39 31 32 33 31 5a 51 68 f0 05 c7    78909 91231ZQh???" | sed 's/78909 /78909/'
EOF
chmod +x "$T/bin/i2cdump"
rm -rf "$T/x" "$T/out.tar.gz" && mkdir "$T/x"
run_bundle "$T/out.tar.gz" && tar -xzf "$T/out.tar.gz" -C "$T/x" 2>/dev/null
X=$T/x/odi-diag
has "$X/module/a0.txt" "50: XX XX XX XX XX XX XX XX XX XX XX XX 68 f0 05 XX    XXXXXXXXXXXXh??X" \
	"the date code and the check byte are blanked, hex and text"
rm -rf "$T/x" "$T/full.tar.gz" && mkdir "$T/x"
run_bundle --full "$T/full.tar.gz" && tar -xzf "$T/full.tar.gz" -C "$T/x" 2>/dev/null
has "$X/module/a0.txt" "50: 37 38 39 30 39 39 31 32 33 31 5a 51 68 f0 05 c7    7890991231ZQh???" "--full: the date code stays"
mv "$T/i2cdump.keep" "$T/bin/i2cdump"

# A bundle told to stop while tar writes the archive leaves no part of it.
printf '#!/bin/sh\necho x > "$2"\necho "$4" > "%s/tarred"\nkill -TERM "$PPID"\nexec sleep 1\n' "$T" > "$T/bin/tar"
chmod +x "$T/bin/tar"
run_bundle "$T/term.tar.gz"
rm -f "$T/bin/tar"
if [ -s "$T/tarred" ] && [ ! -e "$(cat "$T/tarred")" ] && [ ! -e "$T/term.tar.gz.part" ] && [ ! -e "$T/term.tar.gz" ]; then
	ok "a bundle stopped by TERM in tar leaves nothing behind"
else
	no "a bundle stopped by TERM in tar leaves nothing behind" "$(ls "$T"/term* 2>&1)"
fi

# The work directory of a bundle that was killed goes at the next start; one
# in use, a link, another name and an empty one stay. They are in /tmp, where
# the bundle makes its own. A host without flock (macOS) removes nothing.
if command -v flock > /dev/null; then
	left=$(mktemp -d /tmp/odi-diag.XXXXXX)
	used=$(mktemp -d /tmp/odi-diag.XXXXXX)
	empty=$(mktemp -d /tmp/odi-diag.XXXXXX)
	link=$(mktemp -d /tmp/odi-diag.XXXXXX)
	rmdir "$link"
	mkdir -p "$left/odi-diag" "$used/odi-diag" "$T/target/odi-diag" "$T/other/odi-diag"
	echo secret > "$left/odi-diag/lastgood.xml"
	ln -s "$T/target" "$link"
	ln -s "$T/other" "$left/odi-diag/link"
	mkdir -p "/tmp/odi-diag.keep-$$/odi-diag"
	run_bundle_with_used() {
		exec 7< "$used"
		flock -n 7
		run_bundle "$T/out.tar.gz"
		exec 7<&-
	}
	run_bundle_with_used
	[ ! -e "$left" ] && ok "a leftover work directory is removed" || no "a leftover work directory is removed" "$left"
	[ -d "$used/odi-diag" ] && ok "the one of a running bundle stays" || no "the one of a running bundle stays" "$used"
	[ -L "$link" ] && [ -d "$T/target/odi-diag" ] && [ -d "$T/other/odi-diag" ] &&
		ok "no link is followed or removed" || no "no link is followed or removed" "$(ls -l "$T")"
	[ -d "$empty" ] && [ -d "/tmp/odi-diag.keep-$$/odi-diag" ] &&
		ok "an empty one and another name stay" || no "an empty one and another name stay" "$(ls -d /tmp/odi-diag*)"
	rm -rf "$used" "$empty" "$link" "/tmp/odi-diag.keep-$$"

	# For real: a bundle killed in a step that hangs, one that runs while
	# another does, and the next after the kill.
	cp "$T/bin/logread" "$T/logread.keep"
	printf '#!/bin/sh\n[ -e "%s/hang" ] || exec echo "syslog line"\necho > "%s/hung"\nexec sleep 4\n' "$T" "$T" > "$T/bin/logread"
	works() { for w in /tmp/odi-diag.??????; do [ -d "$w/odi-diag" ] && echo "$w"; done; }
	before=$(works)
	: > "$T/hang"
	CONFIG_DIR="$T/cfg" LOG_DIR="$T/log" GPON_PROC_DIR="$T/nogpon" PROC_DIR="$T/proc" PATH="$T/bin:$PATH" \
		METRICS_TIMEOUT_S=1 STEP_TIMEOUT_S=10 sh "$B" "$T/first.tar.gz" > /dev/null 2>&1 &
	first=$!
	n=0
	while [ ! -e "$T/hung" ] && [ "$n" -lt 300 ]; do sleep 0.1; n=$((n + 1)); done
	w=$(works | grep -v -x -F "${before:-none}")
	rm -f "$T/hang"
	run_bundle "$T/out.tar.gz"
	[ -n "$w" ] && [ -d "$w/odi-diag" ] && [ -s "$T/out.tar.gz" ] &&
		ok "a second bundle leaves the running one alone" || no "a second bundle leaves the running one alone" "work: $w"
	kill -9 "$first" 2>/dev/null
	wait "$first" 2>/dev/null
	[ -d "$w/odi-diag" ] && ok "a killed bundle leaves its work directory" || no "a killed bundle leaves its work directory" "work: $w"
	sleep 5
	run_bundle "$T/out.tar.gz"
	[ -n "$w" ] && [ ! -e "$w" ] && ok "and the next one removes it" || no "and the next one removes it" "work: $w"
	mv "$T/logread.keep" "$T/bin/logread"
else
	echo "skip  the leftover work directories: no flock on this host"
fi

echo
echo "diag_summary_test: $pass passed, $fail failed"
[ "$fail" = 0 ]

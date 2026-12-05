#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

#
# The EPON side of the boot, off the device: pon-mode.sh, the PON step list
# rcs-lib.sh runs for each PON_MODE, and the three service scripts that run
# on one kind of boot only (omcid and igmpd on GPON, oamd on EPON).
#
# /proc/odi_init is a stand-in that records every verb written to it and
# refuses the ones a test names; the config store is a temporary directory.
#
# What is checked: PON_MODE 2 with an EPON_MAC_ADDR that is a usable address
# and nothing else makes an EPON boot (PON_MODE 2 alone, 1, 3, an empty
# value, no key, a key that is no address, no store are all GPON); an EPON boot writes the EPON
# verbs in order and none of the GPON ones, and the reverse; a failed
# switch init holds the watchdog confirmation back; a safe-mode boot is a
# GPON boot; EPON_DYING_GASP; and that the GPON step list is the one it
# was.
# shellcheck disable=SC2329,SC2317 # the stubs are called by the sourced library
# shellcheck disable=SC2034 # the variables are read by the sourced library
set -u
cd "$(dirname "$0")/.." || exit 1
SCRIPTS=$PWD/rootfs/skeleton/etc/scripts
LIB=$SCRIPTS/rcs-lib.sh
DEV=$PWD/rootfs/skeleton/etc/init.d/rcS.dev
PON=$PWD/rootfs/skeleton/etc/init.d/rcS.pon
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0 fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; printf '        wanted: %s\n        got:    %s\n' "$2" "$3"; fail=$((fail + 1)); }
eq() { if [ "$3" = "$2" ]; then ok "$1"; else no "$1" "$2" "$3"; fi; }

hs() { printf '<Config Name="ROOT">\n <Dir Name="HW_MIB_TABLE">\n  <Value Name="GPON_SN" Value="ODIT00000001"/>\n%s  <Value Name="ELAN_MAC_ADDR" Value="020000000002"/>\n </Dir>\n</Config>\n' "$1" > "$T/hs.xml"; }
mode() { HS=$T/hs.xml sh "$SCRIPTS/pon-mode.sh"; }

# ---- pon-mode.sh: EPON takes PON_MODE 2 and an EPON_MAC_ADDR, both.
MAC=02aabbccddee
conf() { printf '%s' "$1" > "$T/odi.conf"; }
mode() { HS=$T/hs.xml ODI_CONF=$T/odi.conf SAFE_FLAG=$T/safe-mode sh "$SCRIPTS/pon-mode.sh"; }
hs '  <Value Name="PON_MODE" Value="2"/>
'
conf "EPON_MAC_ADDR=$MAC
"
eq "PON_MODE 2 with EPON_MAC_ADDR is EPON" epon "$(mode)"
conf ''
eq "PON_MODE 2 alone is GPON" gpon "$(mode)"
conf 'EPON_MAC_ADDR=
'
eq "PON_MODE 2 with an empty EPON_MAC_ADDR is GPON" gpon "$(mode)"
# An address: twelve hex digits, run together or with a colon or a dash
# between every two bytes, in either case.
for v in 02AABBCCDDEE 02aAbBcCdDeE 02:aa:bb:cc:dd:ee 02:AA:BB:CC:DD:EE 02-aa-bb-cc-dd-ee \
	00aabbccddee fe:00:00:00:00:01 000000000001; do
	conf "EPON_MAC_ADDR=$v
"
	eq "EPON_MAC_ADDR=$v is an address" epon "$(mode)"
done
# Not one: too short, too long, not hex, a group address, all zeros,
# separators that are mixed, missing or in the wrong place, something
# around it, and what a switch that is only on or off would hold.
for v in 02aabbccdde 02aabbccddeef 02aabbccddeg 01aabbccddee 03:aa:bb:cc:dd:ee ffffffffffff \
	000000000000 00:00:00:00:00:00 00-00-00-00-00-00 02:aa:bb:cc:dd 02:aa:bb:cc:dd:ee:ff \
	02:aa-bb:cc-dd:ee 02aa:bbcc:ddee 02:aabb:cc:dd:ee '02 aa bb cc dd ee' 02aabbccddee: \
	' 02aabbccddee' '02aabbccddee ' '"02aabbccddee"' 1 on; do
	conf "EPON_MAC_ADDR=$v
"
	eq "EPON_MAC_ADDR=$v is no address" gpon "$(mode)"
done
conf "XEPON_MAC_ADDR=$MAC
EPON_MAC_ADDR2=$MAC
# EPON_MAC_ADDR=$MAC
 EPON_MAC_ADDR=$MAC
"
eq "a line that is not exactly the key does not count" gpon "$(mode)"
conf "EPON_MAC_ADDR=nothing
EPON_MAC_ADDR=$MAC
"
eq "the first line of the key is the one: no address, then one" gpon "$(mode)"
conf "EPON_MAC_ADDR=$MAC
EPON_MAC_ADDR=nothing
"
eq "and the other way round" epon "$(mode)"
rm -f "$T/odi.conf"
eq "PON_MODE 2 with no odi.conf is GPON" gpon "$(mode)"
conf "HOST_PAUSE=1
EPON_MAC_ADDR=$MAC
"
eq "the key among other keys" epon "$(mode)"
# The address of the stick itself is not the one: a store with nothing but
# ELAN_MAC_ADDR, which every store has, stays GPON.
conf 'ELAN_MAC_ADDR=020000000002
'
eq "ELAN_MAC_ADDR does not stand in for it" gpon "$(mode)"
conf "EPON_MAC_ADDR=$MAC
"
hs '  <Value Name="PON_MODE" Value="1"/>
'
eq "PON_MODE 1 is GPON, whatever EPON_MAC_ADDR says" gpon "$(mode)"
hs '  <Value Name="PON_MODE" Value="3"/>
'
eq "PON_MODE 3 is GPON" gpon "$(mode)"
hs '  <Value Name="PON_MODE" Value=""/>
'
eq "an empty PON_MODE is GPON" gpon "$(mode)"
hs '  <Value Name="PON_MODE" Value="22"/>
'
eq "PON_MODE 22 is not 2" gpon "$(mode)"
hs '  <Value Name="XPON_MODE" Value="2"/>
'
eq "another key that ends in PON_MODE is not it" gpon "$(mode)"
hs ''
eq "no PON_MODE key is GPON" gpon "$(mode)"
eq "no store is GPON" gpon "$(HS=$T/none.xml ODI_CONF=$T/odi.conf SAFE_FLAG=$T/safe-mode sh "$SCRIPTS/pon-mode.sh")"
if command -v busybox >/dev/null 2>&1; then
	hs '  <Value Name="PON_MODE" Value="2"/>
'
	eq "the same under busybox ash" epon "$(HS=$T/hs.xml ODI_CONF=$T/odi.conf SAFE_FLAG=$T/safe-mode busybox sh "$SCRIPTS/pon-mode.sh")"
fi

# ---- the step lists. One subshell a run: the library is sourced with the
# hardware stubbed, and prints the verbs it wrote.
run_steps() {	# <PON_MODE line> [refused verb] [extra shell]
	hs "$1"
	(
		HS=$T/hs.xml
		export HS
		PON_MODE_SH=$SCRIPTS/pon-mode.sh
		ODI_CONF=$T/odi.conf
		export ODI_CONF
		SAFE_FLAG=$T/safe-mode
		export SAFE_FLAG
		SFP_HOST_DDM_SH=/bin/true
		MCAST_DROP_SH=/bin/true
		GPON_STATUS=$T/none
		SWITCH_INIT_ERR=$T/switch_init.err
		# shellcheck disable=SC1090
		. "$LIB"
		# As rcS.pon does: the development aids on top, which replace
		# pon_steps. They ship in every image.
		# shellcheck disable=SC1090
		. "$DEV"
		refused=${2:-}
		verbs=
		crumbs=
		kmsg() { crumbs="$crumbs$*|"; }
		crumb() { kmsg "$*"; }
		write_proc_bounded() {
			case $1 in
			/proc/odi_init | /proc/odi_omci) ;;
			*) return 1 ;;
			esac
			verbs="$verbs${2%% *} "
			[ "${2%% *}" != "$refused" ]
		}
		read_proc_bounded() { echo 0; }
		confirm_watchdog() { verbs="${verbs}CONFIRM:$SWITCH_INIT_OK "; }
		sleep() { :; }
		grep() {
			case $* in
			*type=1*) return 0 ;;	# omcid registered
			esac
			command grep "$@"
		}
		eval "${3:-:}"
		# As rcS.pon runs it: a step that lets a failing command through
		# ends the boot there, with the PON down. Seen here as a list
		# that stops short and says so.
		set -e
		trap 'echo "$verbs" "ABORTED: a command of the step list failed under set -e"' EXIT
		pon_steps 2>/dev/null
		trap - EXIT
		set +e
		echo "$verbs"
		case ${4:-} in crumbs) echo "$crumbs" ;; esac
	)
}

echo "EPON_MAC_ADDR=$MAC" > "$T/odi.conf"
rm -f "$T/safe-mode"
EPON='  <Value Name="PON_MODE" Value="2"/>
'
GPON='  <Value Name="PON_MODE" Value="1"/>
'
eq "an EPON boot runs the EPON steps, in order" \
	"i2c i2cen laser epon eponsw CONFIRM:1 eponact " "$(run_steps "$EPON")"
# (The GPON switch init is a write to /proc/odi_omci, which omci_start skips
# where that file does not exist, as on the host this runs on.)
eq "a GPON boot runs the GPON steps, as before" \
	"i2c i2cen laser gpon rxsd gpondrv gpondev CONFIRM:1 gponsn gponact " "$(run_steps "$GPON")"
eq "no PON_MODE key is a GPON boot" \
	"i2c i2cen laser gpon rxsd gpondrv gpondev CONFIRM:1 gponsn gponact " "$(run_steps '')"

out=$(run_steps "$EPON")
case $out in *gpon*) no "an EPON boot writes no GPON verb" "none" "$out" ;; *) ok "an EPON boot writes no GPON verb" ;; esac
out=$(run_steps "$GPON")
case $out in *epon*) no "a GPON boot writes no EPON verb" "none" "$out" ;; *) ok "a GPON boot writes no EPON verb" ;; esac

eq "a failed EPON switch init holds the watchdog confirmation back" \
	"i2c i2cen laser epon eponsw CONFIRM:0 eponact " "$(run_steps "$EPON" eponsw)"
out=$(run_steps "$EPON" eponsw : crumbs | tail -n 1)
case $out in *"eponsw failed"*) ok "and says so in the log" ;; *) no "and says so in the log" "eponsw failed" "$out" ;; esac
eq "a refused mode set does not stop the list (each step is logged, the kernel refuses what cannot run)" \
	"i2c i2cen laser epon eponsw CONFIRM:1 eponact " "$(run_steps "$EPON" epon)"

printf 'EPON_MAC_ADDR=02aabbccddee\nEPON_DYING_GASP=1\n' > "$T/odi.conf"
eq "EPON_DYING_GASP=1 adds the epondg step before the activation" \
	"i2c i2cen laser epon eponsw CONFIRM:1 epondg eponact " "$(run_steps "$EPON")"
printf 'EPON_MAC_ADDR=02aabbccddee\nEPON_DATA_HOLD=1\n' > "$T/odi.conf"
eq "EPON_DATA_HOLD=1 adds the epondata step before the activation" \
	"i2c i2cen laser epon eponsw CONFIRM:1 epondata eponact " "$(run_steps "$EPON")"
printf 'EPON_MAC_ADDR=02aabbccddee\nEPON_DATA_HOLD=0\n' > "$T/odi.conf"
eq "EPON_DATA_HOLD=0 does not" \
	"i2c i2cen laser epon eponsw CONFIRM:1 eponact " "$(run_steps "$EPON")"
printf 'EPON_MAC_ADDR=02aabbccddee\nEPON_DYING_GASP=1\nEPON_DATA_HOLD=1\n' > "$T/odi.conf"
eq "the two keys together: gasp, hold, then the activation" \
	"i2c i2cen laser epon eponsw CONFIRM:1 epondg epondata eponact " "$(run_steps "$EPON")"

printf 'EPON_MAC_ADDR=02aabbccddee\nEPON_DYING_GASP=0\n' > "$T/odi.conf"
eq "EPON_DYING_GASP=0 does not" \
	"i2c i2cen laser epon eponsw CONFIRM:1 eponact " "$(run_steps "$EPON")"
printf 'EPON_MAC_ADDR=02aabbccddee\nGPON_DYING_GASP=1\n' > "$T/odi.conf"
eq "the GPON key does not turn the EPON one on" \
	"i2c i2cen laser epon eponsw CONFIRM:1 eponact " "$(run_steps "$EPON")"

# The store says EPON and the second key is missing: a GPON boot, with one
# line that says why. This is the stick whose stock firmware once rewrote
# PON_MODE by itself.
: > "$T/odi.conf"
eq "PON_MODE 2 without EPON_MAC_ADDR boots as GPON" \
	"i2c i2cen laser gpon rxsd gpondrv gpondev CONFIRM:1 gponsn gponact " "$(run_steps "$EPON")"
out=$(run_steps "$EPON" "" : crumbs | tail -n 1)
case $out in *"EPON_MAC_ADDR is not set, booting as GPON"*) ok "and says why, once" ;; *) no "and says why, once" "the note" "$out" ;; esac
# And a second key that is no address: the same GPON boot, and a line that
# says it is the value, so that a slip of the hand is found in the log.
echo 'EPON_MAC_ADDR=02aabbccdde' > "$T/odi.conf"
eq "PON_MODE 2 with an EPON_MAC_ADDR that is no address boots as GPON" \
	"i2c i2cen laser gpon rxsd gpondrv gpondev CONFIRM:1 gponsn gponact " "$(run_steps "$EPON")"
out=$(run_steps "$EPON" "" : crumbs | tail -n 1)
case $out in *"EPON_MAC_ADDR is not a usable MAC address, booting as GPON"*) ok "and says what is wrong with it" ;; *) no "and says what is wrong with it" "the note" "$out" ;; esac
: > "$T/odi.conf"
out=$(run_steps "$GPON" "" : crumbs | tail -n 1)
case $out in *EPON*) no "a GPON store gets no such line" "none" "$out" ;; *) ok "a GPON store gets no such line" ;; esac
echo "EPON_MAC_ADDR=$MAC" > "$T/odi.conf"

# A safe-mode boot is a GPON boot whatever the store says: the path that
# has run on hardware, with the laser off and no activation.
: > "$T/safe-mode"
eq "a safe-mode boot runs the GPON steps, laser off, not activated" \
	"i2c i2cen gpon rxsd gpondrv gpondev CONFIRM:1 gponsn " "$(run_steps "$EPON")"
out=$(run_steps "$EPON" "" : crumbs | tail -n 1)
case $out in *"safe-mode boot, the GPON steps"*) ok "and says why" ;; *) no "and says why" "the note" "$out" ;; esac
eq "pon-mode.sh says gpon in a safe-mode boot" gpon \
	"$(HS=$T/hs.xml ODI_CONF=$T/odi.conf SAFE_FLAG=$T/safe-mode sh "$SCRIPTS/pon-mode.sh")"
rm -f "$T/safe-mode"
eq "and epon again without the flag" epon \
	"$(HS=$T/hs.xml ODI_CONF=$T/odi.conf SAFE_FLAG=$T/safe-mode sh "$SCRIPTS/pon-mode.sh")"

# rcS.pon sources rcs-lib.sh and then rcS.dev, which replaces pon_steps: the
# runs above go through that replacement. It once called pon_steps_default
# by itself, and an EPON boot ran the GPON steps while everything else in
# the boot was EPON. Pinned here so that it cannot come back unseen.
grep -q '^\. /etc/scripts/rcs-lib.sh$' "$PON" && grep -q '\. /etc/init.d/rcS.dev$' "$PON" &&
	ok "rcS.pon sources rcs-lib.sh, then rcS.dev" || no "rcS.pon sources rcs-lib.sh, then rcS.dev" both missing
calls=$(sed -n '/^pon_steps() {/,/^}/p' "$DEV" | grep -c 'pon_steps_for_mode')
eq "rcS.dev falls back to the list of the boot, not to the GPON one" 1 "$calls"
calls=$(sed -n '/^pon_steps() {/,/^}/p' "$DEV" | grep -c 'pon_steps_default')
eq "and never names the GPON list itself" 0 "$calls"
# Nothing else may call the GPON list directly either (comments aside).
others=
for f in rootfs/skeleton/etc/init.d/* rootfs/skeleton/etc/scripts/*; do
	grep -v '^[[:space:]]*#' "$f" 2>/dev/null | grep -q 'pon_steps_default' && others="$others$f "
done
eq "only rcs-lib.sh calls pon_steps_default" "rootfs/skeleton/etc/scripts/rcs-lib.sh " "$others"

# The body of the GPON list is the text other tests read: unchanged.
want='pon_step "i2c 1"
pon_step "i2cen 1"
pon_step_laser
pon_step_sfphostddm
pon_step gpon
pon_step rxsd
pon_step gpondrv
pon_step gpondev
omci_start
confirm_watchdog
pon_step_gponsn
pon_step_gponpw
pon_step_dyinggasp
pon_step_keepdisable
pon_step_gponact
pon_step_mcastdrop'
got=$(sed -n '/^pon_steps_default()/,/^}/p' "$LIB" | grep -v '^pon_steps_default()\|^}' | sed 's/^[[:space:]]*//')
eq "pon_steps_default is the GPON list it was" "$want" "$got"

# Without pon-mode.sh (an image that does not ship it) the boot is GPON.
out=$(
	PON_MODE_SH=$T/none.sh
	# shellcheck disable=SC1090
	. "$LIB"
	if pon_is_epon; then echo epon; else echo gpon; fi
)
eq "without pon-mode.sh the boot is GPON" gpon "$out"

# ---- the service scripts: which daemon a boot runs. Each is run with a
# root of its own, where every helper it execs prints its name.
svc() {	# <script> <mode> -> what it exec'd
	R=$T/root
	rm -rf "$R"
	mkdir -p "$R/etc/scripts" "$R/etc/config" "$R/bin" "$R/var/run"
	for f in respawn-off.sh respawn.sh flash omci-respawn-reprovision.sh; do
		printf '#!/bin/sh\necho "%s $*"\n' "$f" > "$R/etc/scripts/$f"
		chmod +x "$R/etc/scripts/$f"
	done
	printf '#!/bin/sh\necho %s\n' "$2" > "$R/etc/scripts/pon-mode.sh"
	chmod +x "$R/etc/scripts/pon-mode.sh"
	for b in omcid oamd igmpd; do
		: > "$R/bin/$b"
		chmod +x "$R/bin/$b"
	done
	sed -e "s|/etc/scripts/|$R/etc/scripts/|g" -e "s|/etc/config/|$R/etc/config/|g" \
		-e "s|\\[ -x /bin/|[ -x $R/bin/|g" "$SCRIPTS/$1" > "$R/svc.sh"
	[ -n "${3:-}" ] && : > "$R/etc/config/$3"
	SVC_OMCID_MARKER=$R/var/run/marker RESUME_DECISION=$R/var/run/resume sh "$R/svc.sh" 2>/dev/null | head -n 1
}

eq "oamd runs on an EPON boot" "respawn.sh oamd -1000 /var/log/services.log /bin/oamd" "$(svc svc-oamd.sh epon)"
eq "oamd parks on a GPON boot" "respawn-off.sh " "$(svc svc-oamd.sh gpon)"
eq "oamd.trace starts it with -t" "respawn.sh oamd -1000 /var/log/services.log /bin/oamd -t" "$(svc svc-oamd.sh epon oamd.trace)"
eq "oamd.off parks it on an EPON boot" "respawn-off.sh " "$(svc svc-oamd.sh epon oamd.off)"
eq "modules.off parks it too" "respawn-off.sh " "$(svc svc-oamd.sh epon modules.off)"
eq "omcid runs on a GPON boot" "respawn.sh omcid -1000 /var/log/omcid.log /bin/omcid -a -d" "$(svc svc-omcid.sh gpon)"
eq "omcid parks on an EPON boot" "respawn-off.sh " "$(svc svc-omcid.sh epon)"
eq "igmpd parks on an EPON boot, whatever IGMP_SNOOPING says" "respawn-off.sh " "$(svc svc-igmpd.sh epon)"

# The inittab has the entry, and the image builds ship the daemon and its table.
grep -q '^::respawn:/etc/scripts/svc-oamd.sh$' rootfs/skeleton/etc/inittab && ok "the inittab starts svc-oamd.sh" || no "the inittab starts svc-oamd.sh" entry none
grep -q 'for t in sdkinit modload gpon_init epon_init; do' image/build.sh && ok "the image ships epon_init.bin" || no "the image ships epon_init.bin" yes no
grep -q '^epon:build/oamd$' src/build.sh && ok "src/build.sh builds oamd" || no "src/build.sh builds oamd" yes no
[ "$(grep -c ' oamd ' image/build.sh)" = 2 ] && ok "the image installs oamd and lists it" || no "the image installs oamd and lists it" 2 "$(grep -c ' oamd ' image/build.sh)"

echo
echo "$pass passed, $fail failed"
[ "$fail" = 0 ]

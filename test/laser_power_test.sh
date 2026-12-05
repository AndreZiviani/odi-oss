#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

#
# PON_LASER_POWER, off the device: the laserpwr step of rcs-lib.sh
# (pon_step_laserpower), run as rcS.pon runs it, under set -e.
#
# /proc/odi_init is a stand-in that records what is written to it; the
# status file of the PON, the record of the boot before, the made
# set-point file and the config store are files of the test.
#
# What is checked: which values of the key raise the power and which do
# not; that the raise counts from the made set-point, which the kernel is
# told from the file once it is known and which is kept there the first
# time; that a boot after anything but a power cycle or an orderly reboot
# raises nothing while that file is not there; that a safe-mode boot
# raises nothing; that nothing here can end the boot; and where the step
# stands in the step list.
# shellcheck disable=SC2329,SC2317 # the stubs are called by the sourced library
# shellcheck disable=SC2034 # the variables are read by the sourced library
set -u
cd "$(dirname "$0")/.." || exit 1
LIB=$PWD/rootfs/skeleton/etc/scripts/rcs-lib.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0 fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; printf '        wanted: %s\n        got:    %s\n' "$2" "$3"; fail=$((fail + 1)); }
eq() { if [ "$3" = "$2" ]; then ok "$1"; else no "$1" "$2" "$3"; fi; }
has() { case $3 in *"$2"*) ok "$1" ;; *) no "$1" "$2" "$3" ;; esac; }
hasnt() { case $3 in *"$2"*) no "$1" "no $2" "$3" ;; *) ok "$1" ;; esac; }

# One subshell a run: the library sourced with the hardware stubbed. It
# prints the verbs written to /proc/odi_init, each with its argument, and
# with "crumbs" the log lines behind them.
step() {	# <the line of odi.conf, or nothing> <what the boot before ended by, or nothing> [crumbs] [refuse]
	if [ -n "$1" ]; then echo "$1" > "$T/odi.conf"; else : > "$T/odi.conf"; fi
	if [ -n "${2:-}" ]; then
		echo "previous boot: 12 s reason=$2 uptime=12" > "$T/ramlog_prev"
	else
		: > "$T/ramlog_prev"
	fi
	(
		ODI_CONF=$T/odi.conf
		export ODI_CONF
		SAFE_FLAG=$T/safe-mode
		export SAFE_FLAG
		# shellcheck disable=SC1090
		. "$LIB"
		LASER_MADE=${MADE_FILE:-$T/laser-power.made}
		RAMLOG_PREV=$T/ramlog_prev
		verbs=
		crumbs=
		kmsg() { crumbs="$crumbs$*|"; }
		crumb() { kmsg "$*"; }
		refuse=${4:-}
		write_proc_bounded() {
			case $1 in
			/proc/odi_init)
				verbs="$verbs$2;"
				[ "$refuse" != refuse ]
				;;
			*) echo "$2" > "$1" ;;
			esac
		}
		read_proc_bounded() { cat "$1" 2>/dev/null || echo 0; }
		# As rcS.pon runs it: a step that lets a failing command through
		# ends the boot there, with the PON down.
		set -e
		trap 'echo "$verbs" "ABORTED: a command of the step failed under set -e"' EXIT
		pon_step_laserpower "$T/status" 2>/dev/null
		trap - EXIT
		set +e
		echo "$verbs"
		case ${3:-} in crumbs) echo "$crumbs" ;; esac
	)
}

rm -f "$T/safe-mode" "$T/laser-power.made"
printf 'state O1\nlaser on 1 ldd_id 106 unverified 0\nlaser_power_made 131\nlaser_power_steps 19\n' > "$T/status"

# ---- the first boot with the key: from what the chip holds, and the made
# set-point kept.
out=$(step PON_LASER_POWER=19 "" crumbs)
eq "PON_LASER_POWER=19 after a power cycle raises from what the chip holds" \
	"laserpwr 19;" "$(echo "$out" | head -n 1)"
eq "and keeps the made set-point the kernel reports" "131" "$(cat "$T/laser-power.made" 2>/dev/null)"
has "and the log says where it is kept" "made set-point 131 kept in" "$out"
eq "with the made set-point on file the kernel is told it, whatever ended the boot before" \
	"laserpwr 19 131;" "$(step PON_LASER_POWER=19 wdt_userland)"
eq "and another raise counts from the same made set-point" \
	"laserpwr 7 131;" "$(step PON_LASER_POWER=7 reboot)"
rm -f "$T/laser-power.made"
eq "no file and an orderly reboot before: raised from what the chip holds" \
	"laserpwr 19;" "$(step PON_LASER_POWER=19 reboot)"
rm -f "$T/laser-power.made"
eq "no file and a power cycle before: the same" \
	"laserpwr 19;" "$(step PON_LASER_POWER=19 power)"

# ---- a boot before that put nothing back: the chip may hold a raise.
rm -f "$T/laser-power.made"
for r in wdt_userland panic oops; do
	eq "no file and the boot before ended by $r: nothing raised" "" "$(step PON_LASER_POWER=19 "$r")"
	if [ -e "$T/laser-power.made" ]; then no "and no made set-point is kept from such a boot ($r)" "no file" "$(cat "$T/laser-power.made")"; else ok "and no made set-point is kept from such a boot ($r)"; fi
done
out=$(step PON_LASER_POWER=19 panic crumbs | tail -n 1)
has "and the log says what to do" "reboot once more" "$out"

# ---- a kernel that says no made set-point: asked all the same, nothing kept.
: > "$T/status.empty"
cp "$T/status" "$T/status.keep"
cp "$T/status.empty" "$T/status"
eq "a kernel that reports no made set-point is still asked" "laserpwr 19;" "$(step PON_LASER_POWER=19 "")"
if [ -e "$T/laser-power.made" ]; then no "and nothing is kept then" "no file" "$(cat "$T/laser-power.made")"; else ok "and nothing is kept then"; fi
cp "$T/status.keep" "$T/status"

# ---- the values of the key.
echo 131 > "$T/laser-power.made"
for v in 0 00 019 22 100 -3 1.5 on x ""; do
	eq "PON_LASER_POWER=$v raises nothing" "" "$(step "PON_LASER_POWER=$v" "")"
done
out=$(step PON_LASER_POWER=22 "" crumbs | tail -n 1)
has "more than 21 steps is said in the log" "is more than 21, nothing raised" "$out"
eq "1 step is the least" "laserpwr 1 131;" "$(step PON_LASER_POWER=1 "")"
eq "21 steps the most" "laserpwr 21 131;" "$(step PON_LASER_POWER=21 "")"
out=$(step "" "" crumbs)
eq "without the key nothing is written and nothing logged" ";" "$(echo "$out" | tr '\n' ';' | sed 's/;;*/;/')"
eq "another key that ends the same way is not the key" "" "$(step XPON_LASER_POWER=19 "")"

# ---- a made set-point file that is none.
echo junk > "$T/laser-power.made"
eq "a file that holds no number is no made set-point" "" "$(step PON_LASER_POWER=19 wdt_userland)"
echo 131 > "$T/laser-power.made"

# ---- nothing here ends the boot.
out=$(step PON_LASER_POWER=19 "" "" refuse)
hasnt "a verb the kernel refuses does not end the boot" "ABORTED" "$out"
rm -f "$T/laser-power.made"
out=$(MADE_FILE=$T/no-such-dir/made step PON_LASER_POWER=19 "" crumbs)
hasnt "a made set-point that cannot be kept does not end the boot" "ABORTED" "$out"
has "and the log says it was not kept" "not kept" "$out"

# ---- a safe-mode boot does not activate the PON, and raises nothing.
echo 131 > "$T/laser-power.made"
: > "$T/safe-mode"
eq "a safe-mode boot raises nothing" "" "$(step PON_LASER_POWER=19 "")"
out=$(step PON_LASER_POWER=19 "" crumbs | tail -n 1)
has "and says so in the log" "safe-mode boot, PON_LASER_POWER ignored" "$out"
rm -f "$T/safe-mode"

# ---- where the step stands: last before the activation, which is what
# lets the first burst out.
body() { sed -n "/^$1()/,/^}/p" "$LIB" | grep -v "^$1()\|^}" | sed 's/^[[:space:]]*//'; }
got=$(body pon_steps_default | grep -B1 '^pon_step_gponact$' | head -n 1)
eq "a GPON boot runs it last before gponact, with the GPON status" 'pon_step_laserpower "$GPON_STATUS"' "$got"

echo
echo "laser_power_test: $pass passed, $fail failed"
[ "$fail" = 0 ]

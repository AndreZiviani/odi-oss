#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# Flash one image slot. This is OURS, not the vendor version: their fwu.sh is
# what the stock upgrade path runs, and this reproduces its contract -- same
# two arguments, same member names, same md5.txt format -- so an image built
# here is accepted by the same mechanism.
#
#     fwu.sh <slot> <tarball>
#
# <slot> is 0 or 1 and names the partition PAIR (k0+r0, or k1+r1). The stick
# has two of everything and boots whichever the bootloader was told to; that
# is the whole safety net, so this writes the slot it was given and never the
# running one.
#
# Three things the vendor version gets wrong, fixed here:
#
#   1. It sets `set -e` and then checks `$?` after diff. With `set -e` a
#      failing diff kills the script before the check runs, so the friendly
#      "md5_sum inconsistent" message is unreachable. We test directly.
#   2. It writes the image version with `nv setenv` unconditionally. `nv` is
#      not on every image; a missing one must not fail a flash that already
#      succeeded.
#   3. It leaves the partition half-written if the write fails, with nothing
#      said. We report which partition is in that state, because it decides
#      whether the stick can still boot.
#
# And four things this script itself got wrong, fixed here after a review
# before the first flash:
#
#   4. It said "this writes the slot it was given and never the running one"
#      and had no such check. Erasing the running slot kills the box mid-flash
#      AND destroys the partition the bootloader would fall back to. Now it
#      derives the running slot from /proc/cmdline and refuses.
#   5. It checked the md5s but never the SIZES, so an image too big for the
#      partition was found out after the erase.
#   6. It called flash_eraseall without checking it exists. Our own busybox
#      did not have it, so on our own image the erase failed with "applet not
#      found" and the script announced the slot was UNBOOTABLE -- which was
#      false, because nothing had been erased.
#   7. It wrote sw_version$slot with `nv setenv` for a cosmetic version
#      string. That is an erase-and-rewrite of the environment partition, and
#      a power cut in that window can leave the stick with no bootable
#      environment at all. Opt-in now.
#
# The config partition is deliberately NOT touched. Host keys, the UI
# credential and the feature switches live there and survive an upgrade.

set -u

# Overridable only so the refusal logic can be tested off the device; on the
# stick these are always the real files. See test/fwu_guard_test.sh.
PROC_MTD=${PROC_MTD:-/proc/mtd}
PROC_CMDLINE=${PROC_CMDLINE:-/proc/cmdline}
PROC_MEMINFO=${PROC_MEMINFO:-/proc/meminfo}
DEV_DIR=${DEV_DIR:-/dev}

slot=${1:-}
tarball=${2:-}

case "$slot" in
0|1) ;;
*) echo "usage: $0 <0|1> <image.tar>" >&2; exit 1 ;;
esac
[ -f "$tarball" ] || { echo "fwu: no such image: $tarball" >&2; exit 1; }
# md5.txt is read from the working directory, which is where the upgrade path
# unpacks the tarball. Say so rather than failing inside check().
[ -f md5.txt ] || { echo "fwu: no md5.txt here (run from the unpacked image)" >&2; exit 1; }

# Is a command available? `command -v` is NOT in the stock image's shell --
# busybox 1.12.4's ash answers "ash: command: not found" -- and there is no
# `which`, so walk PATH with the test builtin. Verified against the stock
# busybox under qemu-mips; see the note on the read-back below for the rest of
# what that image does and does not have.
have_cmd() {
	case $1 in
	*/*)
		[ -x "$1" ] && return 0
		return 1
		;;
	esac
	_hc_ifs=$IFS
	IFS=:
	for _hc_d in $PATH; do
		if [ -x "${_hc_d:-.}/$1" ]; then
			IFS=$_hc_ifs
			return 0
		fi
	done
	IFS=$_hc_ifs
	return 1
}

# The tools this script cannot do without, checked BEFORE anything else. A
# missing applet does not fail loudly -- the pipeline goes empty -- so name it
# here, while nothing has been touched. The list is deliberately short: the
# stock images differ (another stock image has no `cut`, which this script used to
# call), so everything else is done with the shell itself (parameter expansion,
# `read`, `case`). tar, sed, cksum, md5sum and cmp are what is left, and there
# is no shell-only way to unpack a tar or hash a stream.
missing=
for _t in tar sed cksum md5sum cmp; do
	have_cmd "$_t" || missing="$missing $_t"
done
if [ -n "$missing" ]; then
	echo "fwu: this image lacks:$missing. Nothing has been touched." >&2
	exit 1
fi

# The board. This image has one flash map and one 32 MB RAM layout built in
# and drives the pins of one board, so both are compared with that board
# before anything is erased. The partitions named here are taken in /proc/mtd
# order, which is their order in flash; other partitions and the mtd numbers
# are not looked at. /proc/cmdline is not read for this: it has been seen with
# flipped characters. MemTotal on 32 MB is 26548 to 27528 kB (stock firmware
# and this image). The lower limit of 20000 leaves room for a larger kernel
# reservation and is above anything 16 MB can report; more than 32768 kB is
# more than 32 MB. A MemTotal that cannot be read is only warned about: the
# flash map has been compared by then, and a refusal would block the update.
board_want=" boot:00040000 env:00002000 env2:00002000 config:0003c000 k0:0014c000 r0:00274000 k1:0014c000 r1:00274000"
board_got=
while read -r _ size _ name; do
	name=${name#\"}
	name=${name%\"}
	case "$board_want" in
	*" $name:"*) board_got="$board_got $name:$size" ;;
	esac
done < "$PROC_MTD"
mem=$(sed -n 's/^MemTotal: *\([0-9][0-9]*\) kB$/\1/p' "$PROC_MEMINFO" 2>/dev/null | sed -n '1p')
board_differs=0
if [ "$board_got" != "$board_want" ]; then
	echo "fwu: the flash partitions (name:size) are not those of the reference board." >&2
	echo "     expected, in this order:$board_want" >&2
	echo "     found:${board_got:- none}" >&2
	board_differs=1
fi
if [ -z "$mem" ]; then
	echo "fwu: cannot read MemTotal in $PROC_MEMINFO -- RAM size NOT checked." >&2
elif [ "$mem" -lt 20000 ] || [ "$mem" -gt 32768 ]; then
	echo "fwu: the RAM is not that of the reference board (32 MB)." >&2
	echo "     expected MemTotal from 20000 to 32768 kB, found $mem kB" >&2
	board_differs=1
fi
if [ "$board_differs" = 1 ]; then
	if [ "${FWU_FORCE_BOARD:-0}" != 1 ]; then
		echo "fwu: REFUSING. Nothing has been touched. This image is built for one" >&2
		echo "     board: see docs/QUALIFICATION.md in the odi-oss repository." >&2
		echo "     FWU_FORCE_BOARD=1 goes on anyway." >&2
		exit 1
	fi
	echo "fwu: FWU_FORCE_BOARD=1 -- going on with a board that differs" >&2
fi

# An nv read, bounded where the image has timeout: ours does, the stock
# busybox does not (image/stock-commands.txt), so there it runs unbounded as
# before. An nv stuck on the flash would otherwise hold the upgrade with
# nothing said. Reads only: a setenv cut short mid-erase is worse than a wait.
# A timeout of the older busybox syntax (-t SECS) takes the number for the
# program and runs nothing, so the bound is tried once first.
# FWU_NV_TIMEOUT_S is for the tests.
#
# A read that ran into the bound, was killed or could not run exits 124 or
# more: 124 from a coreutils timeout, 128 plus the signal from busybox, 126
# and 127 when nv could not run. That is no answer, and the checks below
# refuse on it as on an incomplete read, never warn and write.
nv_bound=
if have_cmd timeout; then
	nv_bound="timeout ${FWU_NV_TIMEOUT_S:-10}"
	# shellcheck disable=SC2086 # the two words of the bound
	$nv_bound sh -c : 2>/dev/null || nv_bound=
fi
nv_read() {
	# shellcheck disable=SC2086 # empty, or the two words of the bound
	$nv_bound nv "$@"
}

# Whose nv answers. A value is taken only from a read that exited 0; what
# a failed one printed is no answer, whatever it says. Ours fails only when
# it could not read, so there a failed read refuses. The vendor nv, which
# runs the first flash, is not ours, and how it fails is not known, so there
# a failed read stays the warning it always was.
#
# The nv itself says which it is, not the image: a slot built on the stock
# base carries /etc/odi-build and still runs the stock /bin/nv. Run with no
# arguments, ours prints its usage, which lists fallback, and reads nothing
# from the flash; the stock one's usage has no fallback.
own_nv=0
case "$(nv_read 2>&1)" in
*"nv fallback ["*) own_nv=1 ;;
esac

# The upload page of the stock web UI. Its firmware writes sw_commit for the
# new slot when this script exits 0, so the new image would boot committed,
# with no way back by itself. There this script arms one trial boot instead
# and always exits 1, so sw_commit stays as it is (docs/FLASHING.md, "From
# the stock web page"). It is told by the image path. The stock firmware
# passes the file its web server saved, /tmp/rtktmp plus six random characters
# (seen on a stick), or a copy of it, /tmp/img plus six (the other path in its
# code). V1.0-220923, V1.1.4-250620 and V1.1.6-240202 hold both names. The web
# UI of this image uses /tmp/img.upload.tar and /tmp/img.tar, with our nv. A
# stock firmware that names the file otherwise is not told apart and commits,
# as before.
web=0
if [ "$own_nv" = 0 ]; then
	case $tarball in
	/tmp/rtktmp[0-9A-Za-z][0-9A-Za-z][0-9A-Za-z][0-9A-Za-z][0-9A-Za-z][0-9A-Za-z] | \
	/tmp/img[0-9A-Za-z][0-9A-Za-z][0-9A-Za-z][0-9A-Za-z][0-9A-Za-z][0-9A-Za-z]) web=1 ;;
	esac
fi

# Find the partitions by NAME in /proc/mtd, never by a fixed number: this board
# has fourteen and the numbering is not a promise.
mtd_of() {
	sed -n "s/^\(mtd[0-9]*\):.*\"$1\"\$/\1/p" "$PROC_MTD" | sed -n '1p'
}

k_mtd=$(mtd_of "k$slot")
r_mtd=$(mtd_of "r$slot")
[ -n "$k_mtd" ] || { echo "fwu: no MTD partition named k$slot" >&2; exit 1; }
[ -n "$r_mtd" ] || { echo "fwu: no MTD partition named r$slot" >&2; exit 1; }
echo "fwu: slot $slot -> kernel /dev/$k_mtd, rootfs /dev/$r_mtd"

# The slot this stick is running from, and the one thing this script must never
# touch. U-Boot passes root= as a device number: 31 is mtdblock, and the minor
# is the partition index, so r0 and r1 name the slot directly. Read from the
# device rather than assumed, because the index depends on the mtdparts string
# U-Boot passes and that is not ours to fix.
running=
r0_idx=$(mtd_of "r0" | sed "s/^mtd//")
r1_idx=$(mtd_of "r1" | sed "s/^mtd//")
root=$(sed -n "s/.*root=31:\([0-9]*\).*/\1/p" "$PROC_CMDLINE" 2>/dev/null)
if [ -n "$root" ]; then
	[ "$root" = "$r0_idx" ] && running=0
	[ "$root" = "$r1_idx" ] && running=1
fi
if [ -z "$running" ]; then
	# Second opinion, and the only other one on the device: U-Boot's own
	# record of what it last booted.
	# Only from a read that exited 0, as for sw_commit below.
	running=$(nv_read getenv sw_active 2>/dev/null)
	nv_rc=$?
	[ "$nv_rc" = 0 ] || running=
	running=$(printf '%s\n' "$running" | sed -n "s/^sw_active=//p")
	case "$running" in 0|1) ;; *) running= ;; esac
fi
if [ -z "$running" ]; then
	echo "fwu: cannot tell which slot is running (no root=31:N in" >&2
	echo "     /proc/cmdline and no usable sw_active). REFUSING." >&2
	echo "     Set FWU_FORCE=1 only if you are certain slot $slot is idle." >&2
	[ "${FWU_FORCE:-0}" = 1 ] || exit 1
	echo "fwu: FWU_FORCE=1 -- proceeding without knowing the running slot" >&2
elif [ "$running" = "$slot" ]; then
	echo "fwu: slot $slot is the one this stick is RUNNING FROM. REFUSING." >&2
	echo "     Erasing it kills the box mid-flash and destroys the partition" >&2
	echo "     the bootloader would fall back to. Flash the other slot." >&2
	exit 1
else
	echo "fwu: running slot is $running, target is $slot -- ok"
fi

# The OTHER half of the safety property, which nothing checked.
#
# Refusing the running slot protects the box while it is being written. What
# protects it AFTERWARDS is the revert, and the revert target is sw_commit,
# not sw_active -- bootcmd sends any sw_tryactive of 2 to boot_by_commit, which
# reads sw_commit alone. If sw_commit does not name the slot still carrying
# known-good firmware, a failed trial reverts INTO the experiment.
#
# They agree on both reference sticks today, which is luck and not design. The
# reason to check is isp2: its two env copies disagree -- env2 is the active
# one and says sw_commit=1, env is stale and says 0 -- so a fallback to the
# stale copy sends boot_by_commit to slot 0, the slot being flashed here, and
# that path never runs en_wdt. On this project's kernel the odi_wdt driver arms
# the watchdog itself once it initialises, so an image that boots far enough
# is still reset when it does not confirm; one that hangs BEFORE that point,
# or the stock slot, hangs forever instead of being reset.
#
# Our nv refuses to answer when a copy of the environment could not be read in
# full, with exit 3: that copy may be the one U-Boot boots by, so neither the
# value nor the revert target is known. That is a refusal here, as in
# fwu_starter.sh, not the warning a missing sw_commit gets. So is a read that
# gave no answer (exit 124 or more, above). Any other failed read refuses
# on our nv and is warned about on the vendor one (own_nv, above). A value
# a failed read printed is not taken.
nv_out=$(nv_read getenv sw_commit 2>&1)
nv_rc=$?
commit=$(printf '%s\n' "$nv_out" | sed -n "s/^sw_commit=//p")
nv_unread=0
nv_silent=0
nv_failed=0
[ "$nv_rc" != 0 ] && commit=
[ "$nv_rc" = 3 ] && nv_unread=1
[ "$nv_rc" -ge 124 ] && nv_silent=1
[ "$nv_rc" != 0 ] && [ "$nv_unread$nv_silent" = 00 ] && nv_failed=1
case "$commit" in
0|1)
	if [ "$commit" = "$slot" ]; then
		echo "fwu: sw_commit is $slot, the slot being written. REFUSING." >&2
		echo "     A failed trial would revert into this image rather than" >&2
		echo "     away from it. Point sw_commit at the running slot first:" >&2
		echo "       nv commit $running" >&2
		echo "     (a stock nv has no commit: nv setenv sw_commit $running)" >&2
		[ "${FWU_FORCE:-0}" = 1 ] || exit 1
		echo "fwu: FWU_FORCE=1 -- writing anyway, with no good revert target" >&2
	else
		echo "fwu: sw_commit is $commit, the revert target is intact -- ok"
	fi
	;;
*)
	if [ "$nv_unread" = 1 ]; then
		echo "fwu: nv could not read a copy of the environment in full," >&2
		echo "     so which copy U-Boot boots by, and the revert target," >&2
		echo "     is UNKNOWN. REFUSING. Run it again; if it stays" >&2
		echo "     unreadable, see docs/FLASHING.md, \"Restore\"." >&2
		[ "${FWU_FORCE:-0}" = 1 ] || exit 1
		echo "fwu: FWU_FORCE=1 -- writing anyway, with an unknown revert target" >&2
	elif [ "$nv_silent" = 1 ]; then
		echo "fwu: nv getenv gave no answer (exit $nv_rc): it ran into the" >&2
		echo "     bound, was killed or could not run, so the revert target" >&2
		echo "     is UNKNOWN. REFUSING. Run it again; if nv keeps hanging," >&2
		echo "     see docs/FLASHING.md, \"Restore\"." >&2
		[ "${FWU_FORCE:-0}" = 1 ] || exit 1
		echo "fwu: FWU_FORCE=1 -- writing anyway, with an unknown revert target" >&2
	elif [ "$nv_failed" = 1 ] && [ "$own_nv" = 1 ]; then
		echo "fwu: nv getenv failed (exit $nv_rc), so the revert target" >&2
		echo "     is UNKNOWN. REFUSING. Check it with: nv getenv sw_commit" >&2
		[ "${FWU_FORCE:-0}" = 1 ] || exit 1
		echo "fwu: FWU_FORCE=1 -- writing anyway, with an unknown revert target" >&2
	else
		echo "fwu: cannot read sw_commit -- the revert target is UNKNOWN." >&2
		[ "$nv_failed" = 1 ] &&
			echo "     nv getenv exited $nv_rc; what it printed is not taken." >&2
		echo "     Check it by hand before spending a trial boot." >&2
	fi
	;;
esac

# A slot armed for a trial is booted next, whatever it holds by then: a write
# that failed or was cut short included. Only an answer naming this slot
# refuses, so a variable that is not there changes nothing.
try_out=$(nv_read getenv sw_tryactive 2>/dev/null) || try_out=
if [ "$(printf '%s\n' "$try_out" | sed -n "s/^sw_tryactive=//p")" = "$slot" ]; then
	echo "fwu: sw_tryactive is $slot: the next boot tries the slot being written. REFUSING." >&2
	echo "     Cancel the trial first: nv setenv sw_tryactive 2" >&2
	echo "     Until then the next reboot boots slot $slot once, as it is now." >&2
	[ "${FWU_FORCE:-0}" = 1 ] || exit 1
	echo "fwu: FWU_FORCE=1 -- writing the slot the next boot tries" >&2
fi

# The SECOND answer, and the one the check above cannot give. `nv getenv`
# reports the copy U-Boot uses TODAY. If that copy is ever left invalid -- an
# interrupted `nv setenv` is how it happens, since setenv erases the partition
# whole -- U-Boot uses the other one, and on isp2 the two disagree: env2 wins
# and says 1, env is stale and says 0.
#
# Our nv answers for the loser with `fallback`. The VENDOR nv, which is what
# runs the FIRST flash, has no such verb and prints its usage instead, so an
# empty answer means NOT CHECKABLE and must not read as safe.
#
# Exit 1 with its line is ours saying there is no valid second copy, which
# leaves nothing to check. Any other failed read is as for sw_commit above:
# no value, a refusal on our nv, a warning on the vendor one, whose usage
# text exits non-zero too (1, or 22 on the stock base).
alt_out=$(nv_read fallback sw_commit 2>&1)
alt_rc=$?
alt=$(printf '%s\n' "$alt_out" | sed -n "s/^sw_commit=//p")
alt_unread=0
alt_none=0
alt_failed=0
[ "$alt_rc" != 0 ] && alt=
[ "$alt_rc" = 3 ] && alt_unread=1
[ "$alt_rc" -ge 124 ] && alt_unread=1
[ "$alt_rc" = 1 ] && [ "$alt_out" = "nv: no valid second copy of the environment" ] && alt_none=1
[ "$alt_rc" != 0 ] && [ "$alt_unread$alt_none" = 00 ] && alt_failed=1
case "$alt" in
0|1)
	if [ "$alt" = "$slot" ]; then
		echo "fwu: the FALLBACK env copy says sw_commit=$slot, the slot being" >&2
		echo "     written. The active copy is fine, so this is not today's" >&2
		echo "     boot -- it is the one after an interrupted nv setenv, and" >&2
		echo "     boot_by_commit never runs en_wdt, so a hung image hangs" >&2
		echo "     forever rather than being reset. REFUSING." >&2
		echo "     Make the two copies agree first; nv commit writes the one" >&2
		echo "     that differs:" >&2
		echo "       nv commit $running" >&2
		[ "${FWU_FORCE:-0}" = 1 ] || exit 1
		echo "fwu: FWU_FORCE=1 -- writing anyway, with a bad fallback" >&2
	else
		echo "fwu: the fallback env copy says $alt too -- ok"
	fi
	;;
*)
	if [ "$alt_unread" = 1 ] && [ "$nv_unread$nv_silent" = 00 ]; then
		# Read in full a moment ago, not now: what the fallback copy
		# says is as unknown as an unread sw_commit above. The same
		# for a fallback read that gave no answer.
		if [ "$alt_rc" = 3 ]; then
			echo "fwu: nv could not read the fallback env copy in full, so" >&2
		else
			echo "fwu: nv fallback gave no answer (exit $alt_rc), so" >&2
		fi
		echo "     where U-Boot goes after an interrupted nv setenv is" >&2
		echo "     UNKNOWN. REFUSING. Run it again; if it stays" >&2
		echo "     unreadable, see docs/FLASHING.md, \"Restore\"." >&2
		[ "${FWU_FORCE:-0}" = 1 ] || exit 1
		echo "fwu: FWU_FORCE=1 -- writing anyway, with an unknown fallback" >&2
	elif [ "$alt_none" = 1 ]; then
		echo "fwu: no valid second env copy -- nothing to check"
	elif [ "$alt_failed" = 1 ] && [ "$own_nv" = 1 ] &&
	     [ "$nv_unread$nv_silent$nv_failed" = 000 ]; then
		echo "fwu: nv fallback failed (exit $alt_rc), so where U-Boot goes" >&2
		echo "     after an interrupted nv setenv is UNKNOWN. REFUSING." >&2
		echo "     Check it with: nv fallback sw_commit" >&2
		[ "${FWU_FORCE:-0}" = 1 ] || exit 1
		echo "fwu: FWU_FORCE=1 -- writing anyway, with an unknown fallback" >&2
	elif [ "$alt_rc" = 0 ] && [ -n "$alt" ]; then
		echo "fwu: the fallback env copy says sw_commit=$alt, not a slot -- NOT checked." >&2
	elif [ "$alt_rc" = 0 ]; then
		echo "fwu: the fallback env copy sets no sw_commit -- NOT checked." >&2
	else
		echo "fwu: the fallback env copy was not readable -- NOT checked." >&2
		if [ "$nv_unread" = 1 ]; then
			echo "     A copy could not be read in full, as above." >&2
		elif [ "$nv_silent" = 1 ]; then
			echo "     nv gave no answer, as above." >&2
		elif [ "$nv_failed" = 1 ]; then
			echo "     nv getenv failed too, as above." >&2
		else
			echo "     Expected on the vendor nv, which has no fallback verb." >&2
		fi
	fi
	;;
esac

# From the stock web page, what brings the stick back from a bad image is
# sw_commit naming the running slot, so anything short of that in either
# copy of the environment is a refusal, with no override. The stock nv reads
# one copy only, so each copy is also read from its partition. An entry ends
# in a NUL, which the sed of the stock busybox takes as a line end. The CRC
# is not checked: the stock image has no tool for it. Only the first
# sw_commit of a copy counts: the list in use comes first, and what a shorter
# rewrite left behind its end can name an old value. A copy that gives no
# value refuses too.
env_commit() {
	_ec=$(mtd_of "$1")
	[ -n "$_ec" ] || return 0
	sed -n 's/^sw_commit=\(.*\)$/\1/p' "$DEV_DIR/$_ec" 2>/dev/null | sed -n '1p'
}
if [ "$web" = 1 ]; then
	why=
	if [ -z "$running" ]; then
		why="the running slot is not known"
	elif [ "$commit" != "$running" ]; then
		why="nv getenv does not say sw_commit=$running"
	elif [ "$(env_commit env)" != "$running" ]; then
		why="the env partition does not say sw_commit=$running"
	elif [ "$(env_commit env2)" != "$running" ]; then
		why="the env2 partition does not say sw_commit=$running"
	fi
	if [ -n "$why" ]; then
		echo "fwu: install from the stock web page: $why." >&2
		echo "     A trial of the new image could not be sure to come back." >&2
		echo "     REFUSING. Nothing has been written. Install from the stock" >&2
		echo "     shell: see docs/FLASHING.md." >&2
		exit 1
	fi
	echo "fwu: both env copies say sw_commit=$running -- ok"
fi

# The tool that does the erasing. Checked BEFORE anything is verified or
# written: a missing applet here used to surface as an erase failure, and the
# message for that says the slot is unbootable.
if ! have_cmd flash_eraseall; then
	echo "fwu: flash_eraseall is not on this image. Nothing has been" >&2
	echo "     touched. Flash from an image that has it." >&2
	exit 1
fi

# Sizes, before the erase rather than after it. /proc/mtd is in hex.
nl='
'
part_size() {
	sed -n "s/^$1: \([0-9a-f]*\) .*/\1/p" "$PROC_MTD" | sed -n '1p'
}
fits() {
	# cksum prints "<crc> <bytes>". Split it with parameter expansion: `cut`
	# is on the V1.0-220923 stock image but NOT on every vendor stock (the
	# other has none), and a missing applet here made the size empty.
	#
	# cksum counts what tar sent, and a tar that fails halfway sends a
	# prefix that fits. There is no pipefail, so tar's status comes back on
	# fd 3 as a line of its own, as in the read-back below, and the count is
	# only taken when tar finished.
	ck=$({ { tar -xf "$tarball" "$1" -O; echo "fwu-tar-rc=$?" >&3; } | cksum; } 3>&1)
	case $ck in
	*fwu-tar-rc=0 | *"fwu-tar-rc=0$nl"*) ;;
	*)
		echo "fwu: cannot read $1 from $tarball (tar failed). Nothing has been" >&2
		echo "     touched." >&2
		return 1
		;;
	esac
	case $ck in
	fwu-tar-rc=*"$nl"*) ck=${ck#*"$nl"} ;;
	*) ck=${ck%"$nl"fwu-tar-rc=*} ;;
	esac
	have=${ck#* }
	have=${have%% *}
	case $have in
	"" | *[!0-9]*)
		echo "fwu: cannot size $1 (cksum said: ${ck:-nothing}). Nothing has been" >&2
		echo "     touched." >&2
		return 1
		;;
	0)
		echo "fwu: $1 is empty. REFUSING." >&2
		return 1
		;;
	esac
	cap=$((0x$(part_size "$2")))
	if [ "$have" -gt "$cap" ]; then
		echo "fwu: $1 is $have bytes and /dev/$2 holds $cap. REFUSING." >&2
		return 1
	fi
	echo "fwu: $1 $have of $cap bytes"
}
fits uImage "$k_mtd" || exit 1
fits rootfs "$r_mtd" || exit 1

# Verify BOTH members before writing EITHER. A tarball whose rootfs is corrupt
# must not get as far as erasing the kernel partition.
check() {
	want=$(sed -n "s/^\([0-9a-f]*\) [ *]\{0,1\}$1\$/\1/p" md5.txt | sed -n '1p')
	if [ -z "$want" ]; then
		echo "fwu: md5.txt has no line for $1" >&2
		return 1
	fi
	got=$(tar -xf "$tarball" "$1" -O | md5sum)
	got=${got%% *}
	if [ "$want" != "$got" ]; then
		echo "fwu: $1 md5 mismatch -- expected $want, got $got" >&2
		return 1
	fi
	echo "fwu: $1 ok ($got)"
}

check uImage || exit 1
check rootfs || exit 1

# A pair cut out of a whole-flash file (fwu_starter.sh --slot-image) has no
# release checksums behind it: md5.txt was made from the same bytes. So the
# content is checked too, by the nv of this image, before anything is erased:
# the uImage header and data CRC, and the squashfs superblock and length.
content() {
	# shellcheck disable=SC2086 # empty, or timeout and its number
	if tar -xf "$tarball" "$1" -O | $content_bound nv imgcheck "$slot" "$2"; then
		return 0
	fi
	echo "fwu: $1 is not a whole image. REFUSING. Nothing has been touched." >&2
	return 1
}
if [ "${FWU_CHECK_CONTENT:-0}" = 1 ]; then
	content_bound=
	[ -z "$nv_bound" ] || content_bound="timeout 60"
	content uImage kernel || exit 1
	content rootfs rootfs || exit 1
fi

# From here a failure leaves a partition unbootable, so say which.
#
# THE ORDER IS THE SAFETY. U-Boot's bootm checks the uImage magic, header CRC
# and data CRC before it boots anything ("Bad Magic Number", "Bad Header
# Checksum", "Bad Data CRC" are in its binary), so a kernel that is erased or
# short is refused by the bootloader itself. This uses that as the marker for
# "the write finished": the kernel is invalidated FIRST (both partitions are
# erased before anything is written), the rootfs is written, and the kernel is
# written LAST. A power cut or a failed write anywhere in between leaves the
# kernel erased or incomplete, which U-Boot refuses, and never the state the
# old order (kernel, then rootfs) could leave: a valid new kernel over an
# erased or half-written rootfs, or over the previous image's rootfs.
erase() {
	dev=$DEV_DIR/$2
	echo "fwu: erasing $dev"
	flash_eraseall "$dev" || {
		echo "fwu: ERASE FAILED on $dev -- slot $slot is now UNBOOTABLE" >&2
		exit 1
	}
}

write() {
	dev=$DEV_DIR/$2
	echo "fwu: writing $1 to $dev"
	tar -xf "$tarball" "$1" -O > "$dev" || {
		echo "fwu: WRITE FAILED on $dev -- slot $slot is now UNBOOTABLE" >&2
		exit 1
	}
	# Read it back. The NOR write path in this kernel has never been
	# exercised on this part -- the driver's three JEDEC probes match none
	# of it and it falls through to a generic profile -- so "the write
	# returned success" is not the same as "the flash holds what we sent".
	# Compare only the bytes written: the rest of the partition is 0xff.
	# This was `dd | head -c $len | md5sum`, and NEITHER dd NOR head is on
	# the stock image this has to run from. `cmp` against the device needs
	# no length at all: the member ends first, so cmp stops there and says
	# so. Measured on the stock busybox 1.12.4 under qemu-mips, all three
	# outcomes:
	#
	#   prefix matches, device longer   rc=1  "cmp: EOF on - after byte N"
	#   identical length and content    rc=0  no output
	#   a byte differs                  rc=1  "- /dev/mtdN differ: char N"
	#
	# so EOF-on-stdin is the success case and anything else is not. Note
	# the match is on "EOF on -", naming stdin: an EOF on the DEVICE would
	# mean the partition is shorter than the member, which fits() already
	# refused, and must not be read as success.
	#
	# EOF-on-stdin is only the success case when tar sent the whole member.
	# A tar that dies halfway (the OOM killer, on a 32 MB device) ends
	# cmp's input early too, and cmp says the same "EOF on -" for the
	# prefix it saw. This shell has no pipefail, so tar's exit status
	# travels on the captured stream as a line of its own, and tar's own
	# stderr goes around the capture (fd 4) so a warning from it is not
	# read as a cmp result.
	exec 4>&2
	out=$({ { tar -xf "$tarball" "$1" -O 2>&4; echo "fwu-tar-rc=$?" >&2; } | cmp - "$dev"; } 2>&1)
	exec 4>&-
	# Split the status line from what cmp said; either can come first.
	trc=${out##*fwu-tar-rc=}
	[ "$trc" != "$out" ] || trc=""
	digits=${trc%%[!0-9]*}
	rest=${trc#"$digits"}
	trc=$digits
	rb=${out%%fwu-tar-rc=*}$rest
	nl='
'
	rb=${rb#"$nl"}; rb=${rb%"$nl"}
	# A byte that differs first: cmp stops there, and tar then ends on the
	# closed pipe, which is not the news.
	case $rb in
	*differ*)
		echo "fwu: READ-BACK MISMATCH on $dev -- $rb" >&2
		echo "     slot $slot is NOT trustworthy. Do not boot it." >&2
		exit 1
		;;
	esac
	if [ "$trc" != 0 ]; then
		echo "fwu: READ-BACK INCOMPLETE on $dev -- tar ended with status ${trc:-unknown} before the whole of $1 was compared" >&2
		echo "     slot $slot is NOT trustworthy. Do not boot it." >&2
		exit 1
	fi
	case $rb in
	"" | *"EOF on -"*)
		;;
	*)
		echo "fwu: READ-BACK MISMATCH on $dev -- $rb" >&2
		echo "     slot $slot is NOT trustworthy. Do not boot it." >&2
		exit 1
		;;
	esac
	echo "fwu: $1 verified on $dev"
}

erase uImage "$k_mtd"
erase rootfs "$r_mtd"
write rootfs "$r_mtd"
write uImage "$k_mtd"

# Record the version, if this image carries a tool that can. Failing here does
# not undo a successful flash, so it is a warning.
#
# OFF by default, and that is the change: `nv setenv` erases the environment
# partition and rewrites it, and a power cut in that window can leave the stick
# with no bootable environment at all. Spending that risk on a cosmetic version
# string is a bad trade. FWU_RECORD_VERSION=1 restores the old behaviour.
if [ "${FWU_RECORD_VERSION:-0}" = 1 ] &&
   tar -xf "$tarball" fwu_ver -O > /tmp/fwu_ver 2>/dev/null; then
	ver=$(cat /tmp/fwu_ver)
	if have_cmd nv; then
		nv setenv "sw_version$slot" "$ver" ||
			echo "fwu: could not record the version (image is written)" >&2
	else
		echo "fwu: no nv on this image; version $ver not recorded" >&2
	fi
	rm -f /tmp/fwu_ver
fi

# From the stock firmware only: /etc/odi-build is on every image of ours. The
# stock LAN_SDS_MODE says which mode that firmware was set to for the host
# port: 4 is HiSGMII and 6 is 2500BASE-X, both 2.5G; 7 is SGMII at 1G with no
# negotiation, at the line rate of Fiber 1G. Our image starts in Fiber
# 1G and a stick that ran Fiber 1G can hold another value, so this only prints
# the line the owner may add. Nothing is set.
ODI_BUILD=${ODI_BUILD:-/etc/odi-build}
STOCK_CONF=${STOCK_CONF:-/var/config}
if [ ! -f "$ODI_BUILD" ] &&
   ! grep '^HOST_SERDES=.' "$STOCK_CONF/odi.conf" >/dev/null 2>&1; then
	sds=$(sed -n 's/.*Name="LAN_SDS_MODE" Value="\([0-9]*\)".*/\1/p' "$STOCK_CONF/lastgood_hs.xml" 2>/dev/null | sed -n '1p')
	serdes=
	case $sds in
	4) serdes=hisgmii name=HiSGMII ;;
	6) serdes=2500basex name=2500BASE-X ;;
	esac
	if [ "$sds" = 7 ]; then
		echo "fwu: hint: the stock LAN_SDS_MODE is 7, SGMII with no negotiation (1G). This"
		echo "     image starts the host port in Fiber 1G and does not use that value. If"
		echo "     your router port runs at 1G with auto-negotiation off, or has no link in"
		echo "     Fiber 1G, add this line before the trial boot (a 1G port that"
		echo "     auto-negotiates needs nothing):"
		echo "       echo HOST_SERDES=sgmii >> $STOCK_CONF/odi.conf"
	elif [ -n "$serdes" ]; then
		echo "fwu: hint: the stock LAN_SDS_MODE is $sds, a 2.5G host link. This image starts"
		echo "     the host port in Fiber 1G and does not use that value. If your router"
		echo "     port runs in $name, add this line before the trial boot (a 1G"
		echo "     port needs nothing):"
		echo "       echo HOST_SERDES=$serdes >> $STOCK_CONF/odi.conf"
		[ "$serdes" = 2500basex ] ||
			echo "     HiSGMII is not 2500BASE-X: for a port in that mode use 2500basex."
	fi
fi

# Armed last, after both partitions read back. The exit status is 1 whatever
# happens here: 0 would make the stock firmware commit the slot. The write is
# not bounded, as the one above. On a value that does not read back, the
# trial is cancelled, and the cancel is read back too.
if [ "$web" = 1 ]; then
	nv setenv sw_tryactive "$slot"
	try_out=$(nv_read getenv sw_tryactive 2>/dev/null) || try_out=
	if [ "$(printf '%s\n' "$try_out" | sed -n "s/^sw_tryactive=//p")" = "$slot" ]; then
		echo "fwu: slot $slot written. NOT AN ERROR: the next boot is ONE TRIAL of it."
		echo "fwu: this script exits 1 on purpose, so that the stock firmware does not"
		echo "     commit the new image. To keep it, open its web page within 300 s"
		echo "     and press Commit to this image. Until then any reboot returns to"
		echo "     slot $running."
	else
		nv setenv sw_tryactive 2
		try_out=$(nv_read getenv sw_tryactive 2>/dev/null) || try_out=
		echo "fwu: slot $slot written, but the trial boot could NOT be armed:" >&2
		echo "     sw_tryactive did not read back as $slot." >&2
		if [ "$(printf '%s\n' "$try_out" | sed -n "s/^sw_tryactive=//p")" = 2 ]; then
			echo "     Cancelled: the reboot returns to slot $running and the new" >&2
			echo "     image is not started." >&2
		else
			echo "     The cancel did not read back either: the next boot may try" >&2
			echo "     slot $slot once. After that the stick returns to slot $running." >&2
		fi
	fi
	exit 1
fi

echo "fwu: slot $slot written."
echo "fwu: it is NOT active yet. 'nv setenv sw_tryactive $slot' boots it once,"
echo "     with the watchdog armed, and reverts by itself if it does not come up."

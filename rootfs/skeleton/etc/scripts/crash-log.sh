#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# crash-log.sh -- the log of a crash, kept on the config partition so that a
# second reboot or a power cycle does not lose it. /proc/odi_ramlog_prev is
# in DRAM and reaches one boot back.
#
#     crash-log.sh save       safe-mode.sh, in the background, on a boot
#                             whose previous one ended in a watchdog reset
#                             (reason=wdt_*, but not wdt_client:trial),
#                             a panic or an oops
#     crash-log.sh lines FILE the ramlog text of FILE without the lines the
#                             two ends of its pages cut in the middle
#
# One file, CRASH_FILE, the previous boot ramlog gzipped, at most CRASH_MAX
# (4096) bytes; older text goes first when it does not fit. It is written to
# a temporary name and renamed. One write for a series of crashes: the
# marker CRASH_MARK says this series is saved, and safe-mode.sh removes it
# when the series ends (a boot that ended in a reboot, halt or poweroff, or
# one that lived WDT_OK_S). Nothing is written with less than CRASH_FLOOR_KB
# (64) free: the partition is 240 KiB and holds the identity and every
# setting. MAC addresses are masked as the file is written: the file can
# outlive the identity of the stick, and diag-bundle.sh, which masks it like
# the other logs, only knows the MACs of today. A failure is logged and changes nothing else. save always exits 0.
set -u

PATH=${PATH:+$PATH:}/sbin:/usr/sbin:/bin:/usr/bin
export PATH

CONFIG_DIR=${CONFIG_DIR:-/etc/config}
PREV=${PREV:-/proc/odi_ramlog_prev}
CRASH_FILE=${CRASH_FILE:-$CONFIG_DIR/crash-log.gz}
CRASH_MARK=${CRASH_MARK:-$CONFIG_DIR/crash-log.saved}
CRASH_MAX=${CRASH_MAX:-4096}
CRASH_FLOOR_KB=${CRASH_FLOOR_KB:-64}
TIMEOUT=${TIMEOUT:-timeout}
DF=${DF:-df}
IO_S=${IO_S:-5}
WORK=${WORK:-/tmp/crash-log.$$}

say() { echo "crash-log: $*"; }

# lines FILE: the previous boot ramlog has two places where a line is cut:
# page A ends where it is full, from 3984 bytes on (when page B did not
# wrap, it has that line whole), and page B begins anywhere once it wrapped.
# Both are left out, since the rest of a serial or a password there is no
# value a scrub knows. The last line of a page A that is not full is whole.
lines() {
	"$TIMEOUT" "$IO_S" awk '/^---- page A: / { a = ($5 >= 3984) }
	/^---- page B: last / { if (have && !a) print l; print; have = a = 0; skip = ($5 != $7); next }
	skip { skip = 0; next }
	have { print l }
	{ l = $0; have = 1 }
	END { if (have && !a) print l }' "$1"
}

size_of() { wc -c < "$1" | tr -d ' '; }

# pack: the text in $WORK/log, gzipped into $WORK/log.gz, within CRASH_MAX.
# When the whole does not fit, the two "boot" lines and the newest text,
# whole lines only, from a tail that fits even if it did not compress.
pack() {
	"$TIMEOUT" "$IO_S" gzip -c < "$WORK/log" > "$WORK/log.gz" || return 1
	[ "$(size_of "$WORK/log.gz")" -gt "$CRASH_MAX" ] || return 0
	grep -e '^this boot:' -e '^previous boot:' "$WORK/log" > "$WORK/head"
	{
		cat "$WORK/head"
		echo "---- older text left out ----"
		tail -c "$(( CRASH_MAX - $(size_of "$WORK/head") - 128 ))" "$WORK/log" | sed 1d
	} > "$WORK/short"
	"$TIMEOUT" "$IO_S" gzip -c < "$WORK/short" > "$WORK/log.gz" || return 1
	[ "$(size_of "$WORK/log.gz")" -le "$CRASH_MAX" ]
}

save() {
	if [ -f "$CRASH_MARK" ]; then
		say "a log of this series of crashes is saved already"
		return 0
	fi
	# A leftover of a write that a reset cut.
	rm -f "$CRASH_FILE".new.*
	mkdir -m 700 "$WORK" 2>/dev/null || { say "cannot make $WORK, nothing saved"; return 0; }
	if ! lines "$PREV" > "$WORK/raw" ||
		! "$TIMEOUT" "$IO_S" sed 's/\([0-9a-fA-F]\{2\}:\)\{5\}[0-9a-fA-F]\{2\}/MASKED/g' "$WORK/raw" > "$WORK/log" ||
		! grep -q '^previous boot:' "$WORK/log"; then
		say "no previous boot log in $PREV, nothing saved"
		return 0
	fi
	if ! pack; then
		say "the log could not be packed, nothing saved"
		return 0
	fi
	free=$("$TIMEOUT" "$IO_S" "$DF" -P -k "$CONFIG_DIR" 2>/dev/null | awk 'NR == 2 { print $4 }')
	case $free in
	''|*[!0-9]*)
		say "free space of $CONFIG_DIR not known, nothing saved"
		return 0
		;;
	esac
	if [ "$free" -lt "$CRASH_FLOOR_KB" ]; then
		say "$free KiB free on $CONFIG_DIR, under $CRASH_FLOOR_KB: nothing saved"
		return 0
	fi
	# A directory where the file should be: mv would move into it.
	if [ ! -d "$CRASH_FILE" ] && (umask 077 && cp "$WORK/log.gz" "$CRASH_FILE.new.$$") 2>/dev/null &&
		mv "$CRASH_FILE.new.$$" "$CRASH_FILE" 2>/dev/null; then
		: > "$CRASH_MARK" || say "could not write $CRASH_MARK"
		say "the log of the crashed boot is saved in $CRASH_FILE ($(size_of "$WORK/log.gz") bytes)"
	else
		rm -f "$CRASH_FILE.new.$$"
		say "could not write $CRASH_FILE"
	fi
	return 0
}

case "${1:-}" in
save)
	trap 'rm -rf "$WORK"' EXIT
	save
	exit 0
	;;
lines)	lines "$2" ;;
*)	echo "usage: $0 save|lines FILE" >&2; exit 1 ;;
esac

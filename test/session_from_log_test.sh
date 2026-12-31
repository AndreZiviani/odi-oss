#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# src/omci/tools/session-from-log.py: a --accept or --fill rule by tTCI was
# written for one message. An OLT reuses its TCIs, so a TCI that names
# different messages is refused; the same message sent again is one.
set -u
tool=$(dirname "$0")/../src/omci/tools/session-from-log.py
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
fail=0

check() {
	if [ "$2" = "$3" ]; then
		echo "ok    $1"
	else
		echo "FAIL  $1: expected $3, got $2"
		fail=1
	fi
}

# set_msg <inst> <contents>: a Set with tci 7, as the log has it.
set_msg() {
	printf '<- set  tci 7  class 45  MacBriServProf  inst %s\n' "$1"
	printf '   type 8 contents %s\n' "$2"
}

# run <args>: exit status and number of frames printed.
run() {
	out=$(python3 "$tool" "$@" "$tmp/log" 2>"$tmp/err")
	rc=$?
	echo "$rc:$(printf '%s\n' "$out" | grep -c '^00')"
}

# "abc", "def": printable bytes, made up.
set_msg 1 "61 62 63" > "$tmp/log"
check "printable bytes stop the conversion" "$(run)" "1:0"
check "--accept keeps the one message of that tci" "$(run --accept t7)" "0:1"
set_msg 1 "61 62 63" >> "$tmp/log"
check "a repeat of it is the same message" "$(run --accept t7)" "0:2"
check "and --fill covers both" "$(run --accept t7 --fill t7@0=00)" "0:2"
set_msg 2 "64 65 66" >> "$tmp/log"
check "--accept of a tci that names two messages is refused" "$(run --accept t7)" "1:0"
check "and says so" "$(grep -c 't7 names different messages' "$tmp/err")" "1"
check "--fill of such a tci is refused too" "$(run --fill t7@0=00)" "1:0"
exit "$fail"

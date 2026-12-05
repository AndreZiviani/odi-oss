#!/bin/sh
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# What oamd does with no kernel side to talk to, under qemu-user in the
# toolchain container (`make test` here): its command line, and that it
# does not start without an address for the link. The protocol itself is
# tested on the host (test/epon_*_test.sh).
set -u
BIN=build/oamd
fail=0

check() {
	if [ "$2" = "$3" ]; then
		echo "  ok    $1"
	else
		echo "  FAIL  $1: got '$2', want '$3'"
		fail=1
	fi
}

out=$(qemu-mips-static "$BIN" -h 2>&1); rc=$?
check "-h exits 0" "$rc" 0
check "-h says what it is" "$(echo "$out" | grep -c 'usage: oamd')" 1
check "-h names the trace option" "$(echo "$out" | grep -c -- '-t  log every OAMPDU')" 1

qemu-mips-static "$BIN" --bogus >/dev/null 2>&1; rc=$?
check "an unknown option exits 2" "$rc" 2

out=$(qemu-mips-static "$BIN" -s 2>&1); rc=$?
check "-s with no daemon exits 1" "$rc" 1
check "-s with no daemon says so" "$(echo "$out" | grep -c 'not running')" 1

# No config store in the container: no address, no start, and nothing is
# asked of the kernel.
out=$(qemu-mips-static "$BIN" 2>&1); rc=$?
check "no EPON_MAC_ADDR exits 1" "$rc" 1
check "no EPON_MAC_ADDR says so" "$(echo "$out" | grep -c 'no usable EPON_MAC_ADDR')" 1

[ "$fail" = 0 ] && echo "oamd: ok"
exit "$fail"

# shellcheck shell=sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by the host tests that run /etc/scripts/flash, from the repo root.
# flash needs flock (a busybox applet on the stick); a host without one gets
# test/bin/flock, which takes the same kernel lock through python.
command -v flock >/dev/null 2>&1 || PATH="$PWD/test/bin:$PATH"
export PATH

# hold_lock FILE: a live process holding the flock of FILE, its pid in HOLDER.
# kill -9 "$HOLDER" is a holder that died; lock_state FILE says free or held.
hold_lock() {
	rm -f "$1.held"
	sh -c 'exec 9>>"$1"; flock -n 9 && : > "$1.held"; exec "$2" 300' _ "$1" "$REAL_SLEEP" > /dev/null 2>&1 &
	HOLDER=$!
	_n=0
	while [ ! -f "$1.held" ] && [ "$_n" -lt 100 ]; do "$REAL_SLEEP" 0.05; _n=$((_n + 1)); done
}
free_lock() {   # free_lock FILE: ends HOLDER and waits until FILE is free
	kill -9 "$HOLDER" 2>/dev/null
	_n=0
	while ! flock -n "$1" true && [ "$_n" -lt 100 ]; do "$REAL_SLEEP" 0.05; _n=$((_n + 1)); done
}
lock_state() { if flock -n "$1" true; then echo free; else echo held; fi; }
# Taken before a test puts a sleep stub on PATH.
REAL_SLEEP=$(command -v sleep)

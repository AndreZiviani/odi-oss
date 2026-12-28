#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# rootfs/skeleton/etc/scripts/host-autoneg.sh, off the device.
#
# The kernel parameter files are plain files here, /proc/uptime is a file
# the sleep stub advances, and the host is a link model the sleep stub
# applies after every second: "forced" has a link only while the stick
# runs auto-negotiation off (param 0), "an" only while it runs it on, "none"
# never, and "late:<uptime>:<model>" behaves as "none" until that uptime.
# The real flash wrapper stores the key, in a temporary odi.conf. setsid
# only records what would be spawned; each test runs the spawned verb
# itself, so the order of events is the test's, not the scheduler's.
#
# What is checked: the key parsing, the boot (default, off, a safe-mode
# boot), the boot watch (forced link, fallback, a host that comes up late,
# no host at all), the trial (expiry, confirm, revert, a state file that
# cannot be written after the switch, every refusal),
# status, and the stale lock. The boot counter and the safe mode itself are
# test/safe_mode_test.sh.
set -u
cd "$(dirname "$0")/.." || exit 1
# shellcheck source=test/host-flock.sh
. test/host-flock.sh
S=$PWD/rootfs/skeleton/etc/scripts/host-autoneg.sh
F=$PWD/rootfs/skeleton/etc/scripts/flash
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0 fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; [ -n "${2:-}" ] && printf '%s\n' "$2" | sed 's/^/        /'; fail=$((fail + 1)); }
# t NAME PATTERN TEXT: TEXT matches the extended regex PATTERN.
t() { if [[ $3 =~ $2 ]]; then ok "$1"; else no "$1" "wanted /$2/, got: $3"; fi; }
# n NAME PATTERN TEXT: TEXT does not match.
n() { if [[ $3 =~ $2 ]]; then no "$1" "did not want /$2/, got: $3"; else ok "$1"; fi; }

mkdir -p "$T/bin"
# model: the host link as the model says, for the uptime and the mode the
# stick runs now. Run by the sleep stub after every second and by the
# timeout stub before every command, as a real link is always current.
cat > "$T/bin/model" <<EOF
#!/bin/sh
[ -f "$T/model" ] && [ -f "$T/param/host_link" ] || exit 0
up=\$(cut -d. -f1 "$T/uptime")
p=\$(cat "$T/param/host_autoneg" 2>/dev/null)
m=\$(cat "$T/model")
case \$m in late:*)
	at=\${m#late:}; rest=\${at#*:}; at=\${at%%:*}
	if [ "\$up" -ge "\$at" ]; then m=\$rest; else m=none; fi ;;
esac
l=0
case \$m in
forced) [ "\$p" = 0 ] && l=1 ;;
an)     [ "\$p" = 1 ] && l=1 ;;
esac
echo \$l > "$T/param/host_link"
EOF
# An iohook, when present, runs once before the next command: the moment
# of a hardware write, between the load of the state file and its save.
cat > "$T/bin/timeout" <<EOF
#!/bin/sh
shift
"$T/bin/model"
[ -x "$T/iohook" ] && { mv "$T/iohook" "$T/iohook.run"; "$T/iohook.run"; }
exec "\$@"
EOF
cat > "$T/bin/setsid" <<EOF
#!/bin/sh
shift 2
echo "\$*" >> "$T/spawned"
EOF
# sleep N: N seconds pass. A hook, when present, runs once inside a sleep
# longer than a second: the trial window, where a confirm or a revert
# would arrive.
cat > "$T/bin/sleep" <<EOF
#!/bin/sh
up=\$(cut -d. -f1 "$T/uptime")
echo "\$((up + \$1)).00 1.00" > "$T/uptime"
"$T/bin/model"
[ -x "$T/hook" ] && [ "\$1" -gt 1 ] && { "$T/hook"; rm -f "$T/hook"; }
exit 0
EOF
chmod +x "$T/bin/"*

export PATH="$T/bin:$PATH"
export FLASH=$F SELF=$S PARAM_DIR=$T/param STATE=$T/run/state LOCKFILE=$T/run/lock
export SAFE_FLAG=$T/run/safe-mode SERDES_STATE=$T/run/host-serdes
export UPTIME=$T/uptime KMSG=$T/kmsg LOG=$T/services.log SLEEP=$T/bin/sleep TIMEOUT=$T/bin/timeout
export BUILD=$T/odi-build
export ODI_CONF=$T/config/odi.conf CS=$T/config/lastgood.xml HS=$T/config/lastgood_hs.xml TMPDIR_=$T
export WATCH_S=5 WATCH_MAX_S=40 TRIAL_S=20
mkdir -p "$T/config" "$T/run" "$T/param"
echo "image=test-image" > "$BUILD"

st() { sed -n "s/^$1=//p" "$STATE" 2>/dev/null; }
key() { sed -n 's/^HOST_AUTONEG=//p' "$ODI_CONF" 2>/dev/null; }
setkey() { "$F" set HOST_AUTONEG "$1" > /dev/null; }

# A fresh boot: /var/run is a tmpfs, the uptime starts again, the kernel
# runs auto-negotiation; the config partition is kept.
newboot() {
	rm -rf "$T/run" "$T/spawned" "$T/hook" "$T/model"
	mkdir -p "$T/run"
	echo "15.00 1.00" > "$T/uptime"
	echo Y > "$T/param/host_autoneg"
	echo "${1:-0}" > "$T/param/host_link"
	: > "$T/kmsg"
}
# spawn runs setsid in the background, so the stub can record it a moment
# after the script returned. A spawn that is expected is polled for (bounded,
# 5 s) as safe_mode_test.sh does; one that is not has nothing to poll for and
# waits a short fixed time on purpose (spawned_none).
spawned() {
	_i=0
	while [ ! -s "$T/spawned" ] && [ "$_i" -lt 100 ]; do /bin/sleep 0.05; _i=$((_i + 1)); done
	cat "$T/spawned" 2>/dev/null
}
spawned_none() { /bin/sleep 0.3; cat "$T/spawned" 2>/dev/null; }

# ---- the key
for v in on off "" OFF yes 0; do
	got=$(sh "$S" parse "$v")
	case $v in off) want=off ;; *) want=on ;; esac
	[ "$got" = "$want" ] && ok "parse '$v' -> $want" || no "parse '$v' -> $want" "got $got"
done

# ---- boot, key absent: nothing written, nothing spawned
newboot 1
out=$(sh "$S" boot)
t "default boot: setting on, running on" "^on on$" "$(st setting) $(st running)"
t "default boot: the kernel parameter untouched" "^Y$" "$(cat "$T/param/host_autoneg")"
t "default boot: nothing spawned" "^$" "$(spawned_none)"
t "default boot: nothing logged to the kernel" "^$" "$(cat "$T/kmsg")"
n "default boot: no output" "." "$out"

# ---- boot, HOST_AUTONEG=off, a forced host
setkey off
newboot 0
echo forced > "$T/model"
sh "$S" boot > /dev/null
t "off boot: the kernel parameter is written 0" "^0$" "$(cat "$T/param/host_autoneg")"
t "off boot: running off, phase watch" "^off watch$" "$(st running) $(st phase)"
t "off boot: the watch spawned" "^watch$" "$(spawned)"
t "off boot: event=applied in the kernel log" "event=applied setting=off running=off" "$(cat "$T/kmsg")"
out=$(sh "$S" try on 2>&1); rc=$?
t "a trial is refused during the boot watch" "boot watch" "$out"
[ "$rc" = 1 ] && ok "  ... with exit 1" || no "  ... with exit 1" "rc $rc"
sh "$S" watch > /dev/null
t "watch, forced host: forced_link, no fallback" "^forced_link 0 off steady$" "$(st event) $(st fallback) $(st running) $(st phase)"
t "watch, forced host: the parameter stays 0" "^0$" "$(cat "$T/param/host_autoneg")"
t "watch, forced host: the key stays off" "^off$" "$(key)"

# ---- the boot fallback: the host negotiates
newboot 0
echo an > "$T/model"
sh "$S" boot > /dev/null
sh "$S" watch > /dev/null
t "watch, negotiating host: fallback, running on" "^fallback 1 on steady$" "$(st event) $(st fallback) $(st running) $(st phase)"
t "watch, negotiating host: the parameter is back to 1" "^1$" "$(cat "$T/param/host_autoneg")"
t "watch, negotiating host: HOST_AUTONEG stays off" "^off$" "$(key)"
t "watch, negotiating host: switched after WATCH_S" "event=watch_switch .*trying auto-negotiation on" "$(cat "$T/kmsg")"
t "status shows the fallback" "fallback=1" "$(sh "$S" status)"
# The fallback clears with the next boot that brings the forced link up.
newboot 0
echo forced > "$T/model"
sh "$S" boot > /dev/null; sh "$S" watch > /dev/null
t "the next boot with a forced host: the fallback is gone" "^forced_link 0$" "$(st event) $(st fallback)"

# ---- a forced host that comes up late: alternate, then off again
newboot 0
echo late:30:forced > "$T/model"
sh "$S" boot > /dev/null; sh "$S" watch > /dev/null
t "late forced host: back to off, link, no fallback" "^forced_link 0 off$" "$(st event) $(st fallback) $(st running)"
t "late forced host: it went on, then off again" "trying auto-negotiation on.*trying auto-negotiation off" "$(tr '\n' ' ' < "$T/kmsg")"

# ---- no host at all: bounded, ends on auto-negotiation
newboot 0
echo none > "$T/model"
sh "$S" boot > /dev/null; sh "$S" watch > /dev/null
t "no host: fallback_nolink, running on" "^fallback_nolink 1 on steady$" "$(st event) $(st fallback) $(st running) $(st phase)"
up=$(cut -d. -f1 "$T/uptime")
[ "$up" -le $((15 + 40 + 5 + 1)) ] && ok "no host: the watch ended within WATCH_MAX_S (uptime $up)" || no "no host: bounded" "uptime $up"


# ---- a value that is neither: on, logged
setkey sideways 2>/dev/null
newboot 1
sh "$S" boot > /dev/null
t "HOST_AUTONEG=sideways runs on" "^on on$" "$(st setting) $(st running)"
t "  ... and says so" "event=bad_value" "$(cat "$T/kmsg")"
setkey ""

# ---- a safe-mode boot (safe-mode.sh set the flag): nothing applied, no trial
setkey off
newboot 1
echo "short_boots=3" > "$SAFE_FLAG"
sh "$S" boot > /dev/null
t "safe-mode boot: auto-negotiation, nothing written" "^on Y steady safe_mode_boot$" "$(st running) $(cat "$T/param/host_autoneg") $(st phase) $(st event)"
t "safe-mode boot: no watch" "^$" "$(spawned_none)"
out=$(sh "$S" try off 2>&1)
t "safe-mode boot: a trial is refused" "safe-mode boot" "$out"
t "status says so" "safe_mode_boot=1" "$(sh "$S" status)"
rm -f "$SAFE_FLAG"
setkey ""

# ---- the trial
newboot 1
echo forced > "$T/model"
sh "$S" boot > /dev/null
out=$(sh "$S" try off)
t "try off: started" "event=trial_started .*trying auto-negotiation off for 20 s" "$out"
t "try off: nothing written yet (the answer leaves first)" "^Y$" "$(cat "$T/param/host_autoneg")"
t "try off: phase trial, deadline uptime+21" "^trial 36$" "$(st phase) $(st trial_deadline)"
id=$(st trial_id)
t "try off: trial-run spawned with its id" "^trial-run $id 20$" "$(spawned)"
out=$(sh "$S" confirm 2>&1)
t "confirm before the write is refused" "not applied yet" "$out"
out=$(sh "$S" try on 2>&1)
t "a second trial is refused" "already running" "$out"
sh "$S" trial-run "$id" 20 > /dev/null
t "expiry: back to on" "^trial_expired on steady$" "$(st event) $(st running) $(st phase)"
t "expiry: the parameter is 1 again" "^1$" "$(cat "$T/param/host_autoneg")"
t "expiry: the key is not stored" "^$" "$(key)"
t "expiry: logged" "event=trial_expired .*not confirmed in time" "$(cat "$T/kmsg")"

# confirm inside the window: stored, and the expiry that follows is a no-op
: > "$T/spawned"
sh "$S" try off > /dev/null
id=$(st trial_id)
printf '#!/bin/sh\nsh "%s" confirm >> "%s/confirm.out" 2>&1\n' "$S" "$T" > "$T/hook"; chmod +x "$T/hook"
sh "$S" trial-run "$id" 20 > /dev/null
t "confirm: stored HOST_AUTONEG=off" "^off$" "$(key)"
t "confirm: state" "^trial_confirmed off off steady$" "$(st event) $(st setting) $(st running) $(st phase)"
t "confirm: the expiry after it changed nothing" "^0$" "$(cat "$T/param/host_autoneg")"
out=$(sh "$S" confirm 2>&1); rc=$?
t "confirm with no trial is refused" "no trial is running" "$out"
[ "$rc" = 1 ] && ok "  ... with exit 1" || no "  ... with exit 1" "rc $rc"

# revert inside the window, from off back to off; then trying on
: > "$T/spawned"
sh "$S" try on > /dev/null
id=$(st trial_id)
printf '#!/bin/sh\nsh "%s" revert >> "%s/revert.out" 2>&1\n' "$S" "$T" > "$T/hook"; chmod +x "$T/hook"
sh "$S" trial-run "$id" 20 > /dev/null
t "revert: back to off, the key unchanged" "^trial_reverted off off$" "$(st event) $(st running) $(key)"
t "revert: the parameter is 0 again" "^0$" "$(cat "$T/param/host_autoneg")"

# confirming on removes the key
sh "$S" try on > /dev/null
id=$(st trial_id)
printf '#!/bin/sh\nsh "%s" confirm >> "%s/confirm.out" 2>&1\n' "$S" "$T" > "$T/hook"; chmod +x "$T/hook"
sh "$S" trial-run "$id" 20 > /dev/null
t "confirm on: the key is removed" "^$" "$(key)"
t "confirm on: setting on" "^trial_confirmed on on$" "$(st event) $(st setting) $(st running)"

# The state file cannot be written after the switch (/var full). The file
# still says the mode before, and expire and revert go by it, so the port
# has to go back at once. The state directory is the link $T/varlink to
# $T/run here: the iohook takes it away at the hardware write and the trial
# window puts it back, which stops root too (a read-only directory would
# not).
newboot 1
ln -s run "$T/varlink"
STATE=$T/varlink/state sh "$S" boot > /dev/null
STATE=$T/varlink/state sh "$S" try off > /dev/null
id=$(st trial_id)
printf '#!/bin/sh\nmv "%s/varlink" "%s/varlink.off"\n' "$T" "$T" > "$T/iohook"; chmod +x "$T/iohook"
printf '#!/bin/sh\ncat "%s/param/host_autoneg" > "%s/window.param"\nmv "%s/varlink.off" "%s/varlink"\n' "$T" "$T" "$T" "$T" > "$T/hook"; chmod +x "$T/hook"
out=$(STATE=$T/varlink/state sh "$S" trial-run "$id" 20 2>&1)
t "no state file after the switch: said so" "could not write" "$out"
t "  the port is back before the window" "^1$" "$(cat "$T/window.param")"
t "  and after it" "^1$" "$(cat "$T/param/host_autoneg")"
t "  logged" "event=trial_failed .*could not write .*back to auto-negotiation on" "$(cat "$T/kmsg")"
t "  the expiry clears the trial once the file can be written" "^on steady $" "$(st running) $(st phase) $(st trial_id)"

# The parameter cannot be written back (a directory stands in for it):
# revert says so in the event, not "back to", and exits 1.
sh "$S" try off > /dev/null
id=$(st trial_id)
printf '#!/bin/sh\nrm -f "%s/param/host_autoneg"; mkdir "%s/param/host_autoneg"\nsh "%s" revert > /dev/null 2>&1; echo $? > "%s/revert.rc"\n' "$T" "$T" "$S" "$T" > "$T/hook"; chmod +x "$T/hook"
sh "$S" trial-run "$id" 20 > /dev/null 2>&1
t "a way back that cannot be written: revert exits 1" "^1$" "$(cat "$T/revert.rc")"
t "  logged as such" "event=trial_reverted .*could not write odi_switch.host_autoneg back to auto-negotiation on; it stays off" "$(cat "$T/kmsg")"
t "  the trial is over" "^steady $" "$(st phase) $(st trial_id)"
t "  running is the trial mode the port was left in, not the way back" "^off$" "$(st running)"
rmdir "$T/param/host_autoneg"; echo 1 > "$T/param/host_autoneg"
# The port is on again by hand; a boot brings the state file back in line.
sh "$S" boot > /dev/null

# the refusals
out=$(sh "$S" try on 2>&1)
t "try on while on: nothing to try" "already on" "$out"
out=$(sh "$S" try sideways 2>&1)
t "try with a bad mode is refused" "usage" "$out"
out=$(sh "$S" try off 5 2>&1)
t "try with too short a window is refused" "10 to" "$out"
out=$(sh "$S" try off 9999 2>&1)
t "try with too long a window is refused" "10 to" "$out"
sh "$S" try off > /dev/null
sh "$S" expire "1.1" > /dev/null
t "an expiry with a stale id does nothing" "^trial$" "$(st phase)"
sh "$S" revert > /dev/null

# ---- status
out=$(sh "$S" status)
t "status: the fields" "setting=on.*running=on.*owner=host-autoneg.*phase=steady.*uptime=[0-9]+.*link=[01].*safe_mode_boot=0" "$(printf '%s' "$out" | tr '\n' ' ')"
rm -f "$T/param/host_link"
t "status: link unknown without the parameter" "link=unknown" "$(sh "$S" status)"
echo 1 > "$T/param/host_link"

# ---- the lock: a holder that was killed leaves nothing to take over, and a
# live one makes the caller give up
newboot 1
sh "$S" boot > /dev/null
hold_lock "$LOCKFILE"
out=$(LOCK_S=2 sh "$S" try off 2>&1)
t "a lock held by a live process makes the caller give up, bounded" "busy" "$out"
free_lock "$LOCKFILE"
out=$(sh "$S" try off 2>&1)
t "a holder killed with SIGKILL leaves the lock free" "trial_started" "$out"
sh "$S" revert > /dev/null
# No directory can be made for the lock once try has run: the trial still
# ends. timeout in the path is a stub, so the run is ended by the mkdir one.
newboot 1
sh "$S" boot > /dev/null
sh "$S" try off > /dev/null
mkdir -p "$T/nomkdir"
printf '#!/bin/sh\necho x >> "%s/mkdirs"\n[ "$(wc -l < "%s/mkdirs")" -lt 50 ] || kill "$PPID"\nexit 1\n' "$T" "$T" > "$T/nomkdir/mkdir"
chmod +x "$T/nomkdir/mkdir"
PATH="$T/nomkdir:$PATH" sh "$S" trial-run "$(st trial_id)" 20 > /dev/null 2>&1
t "no new directory to be had: the trial still ends" "^trial_expired on steady$" "$(st event) $(st running) $(st phase)"
rm -f "$T/mkdirs"

# A child of a bounded command that outlives it (a timeout watcher does, for
# up to a second) has a copy of fd 9: unlock lets the lock go all the same.
newboot 1
sh "$S" boot > /dev/null
printf '#!/bin/sh\n"%s" 30 > /dev/null 2>&1 &\necho $! > "%s/linger"\n' "$REAL_SLEEP" "$T" > "$T/iohook"
chmod +x "$T/iohook"
# The first bounded command under the lock is the write of the trial run.
sh "$S" try off > /dev/null
sh "$S" trial-run "$(st trial_id)" 20 > /dev/null 2>&1
t "a child still holds the descriptor" "^alive$" "$(kill -0 "$(cat "$T/linger")" 2>/dev/null && echo alive)"
t "  and the lock is free all the same" "^free$" "$(lock_state "$LOCKFILE")"
kill "$(cat "$T/linger")" 2>/dev/null

# ---- the lock is busy when the trial runs out: the expiry waits for it. The
# sleep stub hands the lock back once the uptime reaches $T/free_at, and runs
# $T/atfree then, if there is one. $T/slept has each sleep with the port
# parameter and the deadline it began with.
cat > "$T/bin/sleep-lock" <<EOF
#!/bin/sh
echo "\$1 \$(cat "$T/param/host_autoneg") \$(sed -n 's/^trial_deadline=//p' "$T/run/state")" >> "$T/slept"
"$T/bin/sleep" "\$@"
[ -f "$T/free_at" ] || exit 0
[ "\$(cut -d. -f1 "$T/uptime")" -ge "\$(cat "$T/free_at")" ] || exit 0
kill -9 "\$(cat "$T/holder")" 2>/dev/null
rm -f "$T/free_at"
# The holder is gone once its lock can be had.
n=0; while ! flock -n "$LOCKFILE" true && [ \$n -lt 100 ]; do "$REAL_SLEEP" 0.05; n=\$((n + 1)); done
[ ! -x "$T/atfree" ] || "$T/atfree"
EOF
chmod +x "$T/bin/sleep-lock"
# take: a live process takes the lock, its pid in $T/holder.
cat > "$T/take" <<EOF
#!/bin/sh
exec 9>&-
rm -f "$T/held"
sh -c 'exec 9>>"\$1"; flock -n 9 && : > "\$2"; exec "\$3" 300' _ "$LOCKFILE" "$T/held" "$REAL_SLEEP" > /dev/null 2>&1 &
echo \$! > "$T/holder"
n=0; while [ ! -f "$T/held" ] && [ \$n -lt 100 ]; do "$REAL_SLEEP" 0.05; n=\$((n + 1)); done
EOF
chmod +x "$T/take"
# busy_trial WHEN FREE: a trial of 20 s whose lock a live process takes in the
# window (WHEN = window) or before the apply (start), and frees FREE s later.
busy_trial() {
	newboot 1
	sh "$S" boot > /dev/null
	sh "$S" try off > /dev/null
	id=$(st trial_id)
	up=$(cut -d. -f1 "$T/uptime")
	if [ "$1" = window ]; then
		cp "$T/take" "$T/hook"
		up=$((up + 21))
	else
		"$T/take"
	fi
	echo $((up + $2)) > "$T/free_at"
	rm -f "$T/slept"
	SLEEP=$T/bin/sleep-lock sh "$S" trial-run "$id" 20 > "$T/run.out" 2>&1
}
setkey ""
busy_trial window 25
t "lock busy at the expiry: the trial still ends" "^trial_expired on steady 1$" "$(st event) $(st running) $(st phase) $(cat "$T/param/host_autoneg")"
t "  and the lock is free after it" "^free$" "$(lock_state "$LOCKFILE")"

# The holder was a confirm: the expiry that waited for it changes nothing.
printf '#!/bin/sh\nsh "%s" confirm > /dev/null 2>&1\n' "$S" > "$T/atfree"; chmod +x "$T/atfree"
busy_trial window 25
t "lock held by a confirm at the expiry: the confirm stands" "^trial_confirmed off steady 0$" "$(st event) $(st running) $(st phase) $(cat "$T/param/host_autoneg")"
setkey ""

# The confirm is over, and the next holder has the lock already: the expiry
# ends without it, and leaves it alone.
printf '#!/bin/sh\nsh "%s" confirm > /dev/null 2>&1\n"%s"\n' "$S" "$T/take" > "$T/atfree"
busy_trial window 25
rm -f "$T/atfree"
t "trial over while the lock is busy: the expiry ends" "^trial_confirmed off steady 0$" "$(st event) $(st running) $(st phase) $(cat "$T/param/host_autoneg")"
t "  and the lock is left to its holder" "^held$" "$(lock_state "$LOCKFILE")"
HOLDER=$(cat "$T/holder"); free_lock "$LOCKFILE"
setkey ""

# A long holder: no number of tries ends the wait.
busy_trial window 900
t "lock busy for 15 minutes: the trial ends after it" "^trial_expired on steady 1$" "$(st event) $(st running) $(st phase) $(cat "$T/param/host_autoneg")"
t "  not before" "^yes$" "$([ "$(cut -d. -f1 "$T/uptime")" -ge $((up + 900)) ] && echo yes || echo no)"

# Busy when the trial is to be applied: applied once the lock is free, with
# its whole window after that.
busy_trial start 15
t "lock busy at the apply: applied late, the deadline moved with it" "20 0 $(cut -d. -f1 "$T/uptime")" "$(cat "$T/slept")"
t "  and ended by its expiry" "^trial_expired on steady 1$" "$(st event) $(st running) $(st phase) $(cat "$T/param/host_autoneg")"
t "  after the whole window" "^yes$" "$([ "$(cut -d. -f1 "$T/uptime")" -ge $((up + 15 + 20)) ] && echo yes || echo no)"

# A free lock: a trial run that starts late keeps the deadline try announced.
newboot 1
sh "$S" boot > /dev/null
sh "$S" try off > /dev/null
dl=$(st trial_deadline)
echo $(($(cut -d. -f1 "$T/uptime") + 5)) > "$T/uptime"
rm -f "$T/slept"
SLEEP=$T/bin/sleep-lock sh "$S" trial-run "$(st trial_id)" 20 > "$T/run.out" 2>&1
t "lock free at the apply: the deadline of try stands" "^20 0 $dl\$" "$(sed -n '/^20 /p' "$T/slept")"

# ---- no kernel support: off is not applied
rm -f "$T/param/host_autoneg"
setkey off
newboot 0 2>/dev/null; rm -f "$T/param/host_autoneg"
sh "$S" boot > /dev/null
t "no kernel parameter: running on, logged" "^no_kernel on$" "$(st event) $(st running)"

echo
echo "host_autoneg_test: $pass passed, $fail failed"
[ "$fail" = 0 ]

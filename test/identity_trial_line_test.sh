#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# rootfs/skeleton/etc/scripts/identity-trial.sh on a line that goes dark, does
# not register, or loses its omcid, off the device.
#
# identity_trial_test.sh checks the script against an apply.sh stub that always
# answers. Here the real apply.sh signals a model of omcid (below), so what is
# checked is the three together: who waits for how long, and what a refusal of
# apply.sh does to the trial. The model does what src/omci/respond/reload.c
# does with a reload: the store with the RAM file of the trial over it is
# compared with what runs; a change goes to the driver ($T/driver) after the
# 3 s hold, and the wait for O5 is 150 s, moved out while the line is dark, up
# to 600 s. It takes no second signal before the first reload is done, and a
# new one starts from the store and the RAM file, with the driver given the
# store alone, as omci-respawn-reprovision.sh does ("reprovision"), or left as
# it is ("resumed").
#
# Time is $T/clock: the sleep stub adds to it and returns, so 600 s pass in
# seconds, and the model only looks at it. $T/line is the line: dark, noreg
# (light, and the OLT ranges nobody), any (it ranges every serial number), or
# a serial number, the only one it ranges.
#
# After every case the same is asked: does the driver hold what the store
# holds, and does status say what happened?
set -u
cd "$(dirname "$0")/.." || exit 1
# shellcheck source=test/host-flock.sh
. test/host-flock.sh
S=$PWD/rootfs/skeleton/etc/scripts/identity-trial.sh
A=$PWD/rootfs/skeleton/etc/scripts/apply.sh
T=$(mktemp -d) || exit 1
omcid_kill() { [ -s "$T/omcid.pid" ] && { kill -9 "$(cat "$T/omcid.pid")"; rm -f "$T/omcid.pid"; } 2>/dev/null; }
trap 'omcid_kill; pkill -f "$T" 2>/dev/null; rm -rf "$T"' EXIT

pass=0 fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; [ -n "${2:-}" ] && printf '%s\n' "$2" | sed 's/^/        /'; fail=$((fail + 1)); }
t() { if [[ $3 =~ $2 ]]; then ok "$1"; else no "$1" "wanted /$2/, got: $3"; fi; }

OLD=ODIT00000001 NEW=ODIT0000ABCD
mkdir -p "$T/bin"
cat > "$T/bin/flash" <<EOF
#!/bin/sh
f="$T/store"
case \$1 in
get) grep "^\$2=" "\$f" || { echo "GET fail."; exit 1; } ;;
set) grep "^\$2=" "\$f" > /dev/null || exit 1
     [ ! -f "$T/no-writes" ] || exit 1
     sed "s/^\$2=.*/\$2=\$3/" "\$f" > "\$f.new.\$\$"; mv "\$f.new.\$\$" "\$f"
     echo "\$2" >> "$T/sets"
     # A power cut after this many sets: the shell that asked is gone.
     if [ -s "$T/cut-after" ] && [ "\$(wc -l < "$T/sets")" -ge "\$(cat "$T/cut-after")" ]; then kill -9 \$PPID; fi ;;
esac
EOF
cat > "$T/bin/omcli" <<EOF
#!/bin/sh
# An omcid slow to answer: seconds of the clock for each call.
[ ! -s "$T/omcli-slow" ] || "$T/bin/sleep" "\$(cat "$T/omcli-slow")"
case \$1 in
state) cat "$T/omcli-state" 2>/dev/null ;;
conn)  grep -q ': O5' "$T/omcli-state" 2>/dev/null && printf 'SERVID 0: Used: 1\nSERVID 1: Used: 1\n' ;;
esac
exit 0
EOF
cat > "$T/bin/timeout" <<'EOF'
#!/bin/sh
shift
exec "$@"
EOF
cat > "$T/bin/setsid" <<'EOF'
#!/bin/sh
exec "$@"
EOF
cat > "$T/bin/pidof" <<EOF
#!/bin/sh
p=\$(cat "$T/omcid.pid" 2>/dev/null) && kill -0 "\$p" 2>/dev/null && echo "\$p"
EOF
# sleep N: N seconds of the clock, one step at a time. The two processes a
# step costs are the time the model has to look at it.
cat > "$T/bin/sleep" <<EOF
#!/bin/sh
n=\$1
while [ "\$n" -gt 0 ]; do
	read -r c _ < "$T/clock"
	echo "\$((\${c%%.*} + 1)).00 0.00" > "$T/clock.\$\$" && mv "$T/clock.\$\$" "$T/clock"
	n=\$((n - 1))
done
EOF
chmod +x "$T/bin/"*

cat > "$T/omcid.py" <<'EOF'
import os, signal, sys, time
T, mode = sys.argv[1], sys.argv[2]
IDS = ("GPON_SN", "GPON_PLOAM_PASSWD", "LOID", "LOID_PASSWD")
HOLD, WAIT, CAP = 3, 150, 600
hup = False
def on_hup(*_):
    global hup
    hup = True
signal.signal(signal.SIGHUP, on_hup)
def rd(name):
    try:
        with open(os.path.join(T, name)) as f:
            return f.read()
    except OSError:
        return ""
def wr(name, text):
    p = os.path.join(T, name)
    with open(p + ".m", "w") as f:
        f.write(text)
    os.rename(p + ".m", p)
def kv(name):
    return dict(l.split("=", 1) for l in rd(name).splitlines() if "=" in l)
def clock():
    return int(rd("clock").split(".")[0])
def config():
    c = {k: v for k, v in kv("store").items() if k in IDS}
    c.update(kv("trial.conf"))
    return c
def driver(c):
    wr("driver", "".join("%s=%s\n" % (k, c.get(k, "")) for k in IDS))
def registers():
    line = rd("line").strip()
    return line == "any" or line == kv("driver").get("GPON_SN")
def show():
    dark = rd("line").strip() == "dark"
    wr("omcli-state", "onu state  : O%d\nmib resets : olt 0  local 0  olt in last 600 s 0  loop no  (loops 0)\n"
       % (5 if up else 1))
    wr("gpon", "state %d\nlast_los_ms 5 state %d\n" % (5 if up else 1, dark))
base = config()
seq, phase, up = 0, "idle", False
try:
    os.unlink(os.path.join(T, "status"))
except OSError:
    pass
if mode == "reprovision":
    driver(kv("store"))
elif mode == "resumed":
    base = kv("driver")
else:
    driver(base)
if mode != "first":
    wr("decision", mode + "\n")
up = registers()
show()
wr("omcid.pid", "%d\n" % os.getpid())
def status(state, changed, result):
    wr("status", "id=%d.%d\nstate=%s\nchanged=%s\naction=x\nresult=%s\nkeys=GPON_SN\nduration_ms=1\nservices=2\nrefusals=0\n"
       % (os.getpid(), seq, state, changed, result))
while True:
    time.sleep(0.002)
    now = clock()
    if phase == "idle":
        up = registers()
        if hup:
            hup = False
            seq += 1
            new = config()
            if new == base:
                status("done", "none", "ok")
            else:
                base, phase, t0, up = new, "hold", now, False
                status("running", "identity", "deactivated")
    elif phase == "hold":
        if now - t0 >= HOLD:
            driver(base)
            status("running", "identity", "activated")
            phase, last, deadline, cap = "wait", now, now + WAIT, now + CAP
    elif now != last:
        dark = rd("line").strip() == "dark"
        if dark:
            deadline = min(deadline + now - last, cap)
        last = now
        if registers():
            up, phase = True, "idle"
            show()
            status("done", "identity", "ok")
        elif now >= deadline:
            phase = "idle"
            status("done", "identity", "no_light" if dark and now >= cap else "timeout")
    show()
EOF

omcid_start() {   # omcid_start first|resumed|reprovision
	rm -f "$T/omcid.pid" "$T/decision"
	python3 -I "$T/omcid.py" "$T" "$1" > /dev/null 2>> "$T/omcid.err" &
	disown $!
	for _ in $(seq 200); do [ -s "$T/omcid.pid" ] && return 0; "$REAL_SLEEP" 0.05; done
	no "the omcid model did not start" "$(cat "$T/omcid.err")"
}
run() {
	env PATH="$T/bin:$PATH" FLASH="$T/bin/flash" APPLY="$A" OMCLI="$T/bin/omcli" SELF="$S" \
	    STATE="$T/state" TRIAL="$T/trial.conf" REQ="$T/req" LOCKFILE="$T/lock" \
	    RELOAD_STATUS="$T/status" UPTIME="$T/clock" KMSG="$T/kmsg" LOG="$T/log" \
	    REREG_CONFIRM="$T/confirm" OMCI_LOCK="$T/omci.lock" MODULES_OFF="$T/modules.off" \
	    GPON="$T/gpon" RESUME_DECISION="$T/decision" KEEP="$T/keep" SAFE_FLAG="$T/safe-mode" \
	    sh "$S" "$@" 2>&1
}
st() { sed -n "s/^$1=//p" "$T/state" 2>/dev/null | head -n 1; }
drv() { sed -n "s/^$1=//p" "$T/driver"; }
sto() { sed -n "s/^$1=//p" "$T/store"; }
fresh() {   # fresh LINE: a stick on OLD, on that line
	omcid_kill
	rm -f "$T/state" "$T/trial.conf"* "$T/req" "$T/status" "$T/confirm" "$T/driver" "$T/keep" \
	      "$T/sets" "$T/cut-after" "$T/omcli-slow" "$T/modules.off" "$T/log" "$T/kmsg" "$T/omci.lock"
	printf 'GPON_SN=%s\nGPON_PLOAM_PASSWD=oldsecret\nLOID=olduser\nLOID_OLD=olduser\nLOID_PASSWD=oldpw\nLOID_PASSWD_OLD=oldpw\n' "$OLD" > "$T/store"
	echo "1000.00 0.00" > "$T/clock"
	echo "$1" > "$T/line"
	omcid_start first
}
line() { echo "$1" > "$T/line.new"; mv "$T/line.new" "$T/line"; }
uptime_now() { cut -d. -f1 "$T/clock"; }
# until_clock N: the clock reaches N, in at most 60 s of real time.
until_clock() { for _ in $(seq 6000); do [ "$(uptime_now)" -ge "$1" ] && return; "$REAL_SLEEP" 0.01; done; no "the clock did not reach $1"; }
until_phase() { for _ in $(seq 6000); do [ "$(st phase)" = "$1" ] && return; "$REAL_SLEEP" 0.01; done; no "phase $1 never came" "$(cat "$T/state" "$T/log")"; }
# gone: the watcher has ended. It removes its last file after the state it
# writes, so what is left behind can only be looked at then.
gone() { for _ in $(seq 100); do kill -0 "$(st watcher)" 2>/dev/null || return 0; "$REAL_SLEEP" 0.05; done; no "the watcher is still there"; }
# over: the trial ended, one way or the other, in at most 120 s of real time.
over() {
	for _ in $(seq 1200); do
		case $(st phase) in steady|revert_failed) gone; return ;; esac
		"$REAL_SLEEP" 0.1
	done
	no "the trial did not end" "$(cat "$T/state" "$T/log")"
}
# back NAME REASON: the trial went back for REASON, says so, and the driver
# and the store hold the identity from before.
back() {
	over
	t "$1: reverted, and why" "^steady reverted $2$" "$(st phase) $(st outcome) $(st reason)"
	t "$1: the driver has the identity from before" "^$OLD oldsecret$" "$(drv GPON_SN) $(drv GPON_PLOAM_PASSWD)"
	t "$1: so has the store" "^$OLD oldsecret$" "$(sto GPON_SN) $(sto GPON_PLOAM_PASSWD)"
	t "$1: no value of the trial left in RAM" "^$" "$(ls "$T"/trial.conf* 2>/dev/null)"
}

# ---- the bounds that have to agree: apply.sh is given longer than the
# longest reload of omcid, the hold and the wait in the dark
R=src/omci/respond/reload.c
num() { sed -n "s/^#define $1  *\([0-9]*\)\$/\1/p" "$R"; }
dflt() { _d=$(sed -n "s/^$1=\${$1:-\([0-9]*\)}.*/\1/p" "$S"); echo "${_d:-0}"; }
longest=$(( $(num RL_DEACT_HOLD_S) + $(num RL_O5_WAIT_S) * $(num RL_DARK_CAP_X) ))
t "apply.sh is given longer ($(dflt APPLY_S) s) than omcid can take ($longest s)" "^1$" "$(($(dflt APPLY_S) > longest))"
t "a revert is asked for again for longer ($(dflt REVERT_WAIT_S) s) than that" "^1$" "$(($(dflt REVERT_WAIT_S) > longest))"

# ---- 1. no light, from the start to the end
fresh dark
run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret > /dev/null
# The time left counts down on the uptime, whatever the wall clock says.
until_clock 1100
out=$(run status)
left=$(printf '%s\n' "$out" | sed -n 's/^seconds_left=//p')
t "status: the deadline is the start and 620 s" "trial_deadline=1620" "$out"
t "status: the seconds left at 1100 s or a little later" "^1$" "$((${left:-0} <= 520 && ${left:-0} > 300))"
t "status: no light" "light=no" "$out"
back "dark" no_light
t "dark: the line has not come back, and status says so" "^activated O1$" "$(st revert_result) $(st after_onu)"

# omcid waits for light with the identity from before now, and takes nothing
# else until it is done.
out=$(run try GPON_SN=$NEW); rc=$?
t "dark: a second trial while omcid waits is refused" "^1 .*still applies the last change" "$rc $out"
t "dark: and the outcome of the first still stands" "^steady reverted no_light$" "$(st phase) $(st outcome) $(st reason)"

# ---- 2. the light goes in the middle of the registration
fresh $OLD
run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret > /dev/null
until_clock 1050
line dark
back "dark from the middle" no_light

# and comes back too late for the trial: the stored identity registers
fresh dark
run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret > /dev/null
until_clock 1500
line $OLD
back "light at the end, for the old identity" timeout
t "light at the end: the line is up again" "^ok O5 2$" "$(st revert_result) $(st after_onu) $(st after_services)"

# ---- 3. light, and the OLT registers nobody, whatever the identity: going
# back is done all the same, and the result says the line is not up
fresh noreg
run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret > /dev/null
back "light and no registration" timeout
t "light and no registration: how the way back went" "^timeout O1$" "$(st revert_result) $(st after_onu)"

# kept NAME: the trial ended with the new identity in the driver and the store.
kept() {
	over
	t "$1: kept" "^steady kept$" "$(st phase) $(st outcome)"
	t "$1: in the driver and the store" "^$NEW $NEW$" "$(drv GPON_SN) $(sto GPON_SN)"
	t "$1: no value of the trial left in RAM" "^$" "$(ls "$T"/trial.conf* 2>/dev/null)"
}

# ---- 4. the line comes up: 600 s of watch by the uptime, also with an omcid
# that takes 4 s for each answer
fresh any
run try GPON_SN=$NEW > /dev/null
until_phase watching
from=$(uptime_now)
echo 4 > "$T/omcli-slow"
kept "a good line"
t "a good line: the watch took 600 s and not much more" "^1$" "$(( $(uptime_now) - from < 640 ))"

# ---- 5. the line goes down during the watch, after the OLT took the trial
# identity: short, and the trial goes on; at the end of the watch, and the
# identity is not stored
fresh any
run try GPON_SN=$NEW > /dev/null
until_phase watching
line dark
until_clock $(( $(uptime_now) + 100 ))
out=$(run keep); rc=$?
t "dark in the watch: keep is refused" "^1 .*not in O5 with services" "$rc $out"
line any
kept "dark in the watch, and back"

fresh any
run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret > /dev/null
until_phase watching
line dark
back "dark at the end of the watch" no_light

fresh any
run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret > /dev/null
until_phase watching
line $OLD
back "the OLT drops the new identity during the watch" line_down
t "the OLT drops the new identity: the line is up with the old one" "^ok O5 2$" "$(st revert_result) $(st after_onu) $(st after_services)"

# ---- 6. omcid is restarted: in the middle of the registration, while the
# line registers nobody
fresh noreg
run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret > /dev/null
until_clock 1060
omcid_kill
omcid_start reprovision
back "omcid restarted while it registers" no_answer

# during the watch, without a resume: the driver has the stored identity, the
# line is up with that one, and nothing of the trial is stored
fresh any
run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret > /dev/null
until_phase watching
omcid_kill
omcid_start reprovision
back "omcid restarted in the watch" omcid_restarted

# with a resume the ONU never left the trial identity
fresh any
run try GPON_SN=$NEW > /dev/null
until_phase watching
omcid_kill
omcid_start resumed
kept "omcid resumed in the watch"

# omcid is gone for a while when the trial is to go back: asked for again
# until there is one to take it
fresh noreg
run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret > /dev/null
until_clock 1060
omcid_kill
until_phase reverting
until_clock $(( $(uptime_now) + 60 ))
t "no omcid: still going back" "^reverting$" "$(st phase)"
omcid_start reprovision
back "no omcid for a while" no_answer

# ---- 7. a power cut while the values are being stored: whatever the number
# of keys written by then, the next boot has the old identity whole or the
# new one whole
power_cut() {   # what a reboot leaves: the store and the note
	omcid_kill
	rm -f "$T/state" "$T/trial.conf"* "$T/req" "$T/status" "$T/confirm" "$T/driver" "$T/cut-after" "$T/omci.lock"
}
dead() { for _ in $(seq 600); do kill -0 "$1" 2>/dev/null || return 0; "$REAL_SLEEP" 0.05; done; no "watcher $1 is still there"; }
whole_new="GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret LOID=newuser LOID_OLD=newuser LOID_PASSWD=newpw LOID_PASSWD_OLD=newpw"
whole_old=$(printf 'GPON_SN=%s GPON_PLOAM_PASSWD=oldsecret LOID=olduser LOID_OLD=olduser LOID_PASSWD=oldpw LOID_PASSWD_OLD=oldpw' "$OLD")
all() { tr '\n' ' ' < "$T/store" | sed 's/ $//'; }
cut_at() {   # cut_at N: a trial of all four keys, killed after N writes
	fresh any
	run try GPON_SN=$NEW GPON_PLOAM_PASSWD=newsecret LOID=newuser LOID_PASSWD=newpw > /dev/null
	until_phase watching
	echo "$1" > "$T/cut-after"
	w=$(st watcher)
	run keep > /dev/null
	dead "$w"
}
for n in 1 3 5; do
	cut_at $n
	t "cut after $n writes: the store is in between" "^storing 1$" "$(st phase) $([ "$(all)" != "$whole_old" ] && [ "$(all)" != "$whole_new" ] && echo 1)"
	power_cut
	run boot > /dev/null
	t "cut after $n writes, and booted: the new identity whole" "^$whole_new$" "$(all)"
	t "cut after $n writes, and booted: said, and the note is gone" "^kept state=kept at=boot absent$" "$(st outcome) $(st message) $([ -e "$T/keep" ] && echo present || echo absent)"
	t "cut after $n writes, and booted: no value left in RAM" "^$" "$(ls "$T"/trial.conf* 2>/dev/null)"
done

# the store changed between the cut and the boot (the stock firmware, a
# store recreated): that identity stands
cut_at 2
power_cut
sed "s/^GPON_SN=.*/GPON_SN=ODIT0000BEEF/" "$T/store" > "$T/s.n" && mv "$T/s.n" "$T/store"
before=$(all)
run boot > /dev/null
t "changed after the cut: not written over" "^$before$" "$(all)"
t "changed after the cut: said, and the note is gone" "keep_dropped changed=GPON_SN absent$" "$(st message) $([ -e "$T/keep" ] && echo present || echo absent)"

# the owner put the old identity back whole before that boot (from the stock
# firmware, or from the web UI with the watcher gone): it stands too
cut_at 2
power_cut
printf '%s\n' $whole_old > "$T/store"
run boot > /dev/null
t "the old identity put back after the cut: it stands" "^$whole_old$" "$(all)"
t "the old identity put back after the cut: said, and the note is gone" "keep_dropped changed=none absent$" "$(st message) $([ -e "$T/keep" ] && echo present || echo absent)"

# the store takes no write at that boot: the note waits, and the next boot
# has one identity whole
cut_at 2
power_cut
: > "$T/no-writes"
run boot > /dev/null
t "store not writable: mixed, and the note waits" "^store_mixed present$" "$(st outcome) $([ -e "$T/keep" ] && echo present || echo absent)"
rm -f "$T/no-writes"
run boot > /dev/null
t "writable at the next boot: the new identity whole" "^$whole_new$" "$(all)"

# a note that is empty, or names a key that is not of the identity: nothing
# is written, and it does not come back at every boot
power_cut
printf '%s\n' $whole_old HOST_SERDES= > "$T/store"
for note in '' 'garbage' 'new nonsense' "new GPON_SN=$OLD|new HOST_SERDES=x"; do
	printf '%s\n' "$note" "old HOST_SERDES=" | tr '|' '\n' > "$T/keep"
	run boot > /dev/null
	t "an odd note ($note): dropped, nothing written" "^$whole_old HOST_SERDES= absent$" "$(all) $([ -e "$T/keep" ] && echo present || echo absent)"
done

# the store cannot be read at that boot: the note waits
cut_at 2
power_cut
mv "$T/store" "$T/store.away"
run boot > /dev/null
t "store not readable: the note waits" "keep_waits unreadable=GPON_SN present$" "$(st message) $([ -e "$T/keep" ] && echo present || echo absent)"
mv "$T/store.away" "$T/store"
run boot > /dev/null
t "readable at the next boot: the new identity whole" "^$whole_new$" "$(all)"

# only the watcher was killed, the stick runs on: revert and keep both end it
for verb in revert keep; do
	cut_at 3
	rm -f "$T/cut-after"
	run $verb > /dev/null
	"$REAL_SLEEP" 0.3
	over
	case $verb in revert) want=$whole_old out=reverted ;; *) want=$whole_new out=kept ;; esac
	t "watcher killed while it stored, $verb: one identity whole" "^$out $want$" "$(st outcome) $(all)"
	t "watcher killed while it stored, $verb: nothing left behind" "^$" "$(ls "$T"/trial.conf* "$T/keep" 2>/dev/null)"
done

# and the watcher that puts it back is killed too: the next revert goes on
cut_at 3
echo 4 > "$T/cut-after"
run revert > /dev/null
dead "$(st watcher)"
t "killed again while it goes back: in between" "^1$" "$([ "$(all)" != "$whole_old" ] && [ "$(all)" != "$whole_new" ] && echo 1)"
rm -f "$T/cut-after"
run revert > /dev/null
"$REAL_SLEEP" 0.3
over
t "killed again while it goes back, revert: the old identity whole" "^reverted $whole_old$" "$(st outcome) $(all)"
t "killed again while it goes back, revert: nothing left behind" "^$" "$(ls "$T"/trial.conf* "$T/keep" 2>/dev/null)"

# rcS runs it, after the store is there and before anything reads the identity
order=$(grep -oE '^	(timeout 20 )?/etc/scripts/(config-reseed.sh run|identity-trial.sh boot|identity.sh snapshot)' \
	rootfs/skeleton/etc/init.d/rcS | sed 's/.*scripts.//' | tr '\n' ' ')
t "rcS: finished before the identity is read" "^config-reseed.sh run identity-trial.sh boot identity.sh snapshot $" "$order"

# a power cut before the values are stored: nothing to do, nothing written
fresh any
run try GPON_SN=$NEW > /dev/null
until_phase watching
kill -9 "$(st watcher)"
power_cut
run boot > /dev/null
t "cut in the watch: the stored identity" "^$whole_old$" "$(all)"

echo
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]

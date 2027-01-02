#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# rootfs/skeleton/etc/scripts/identity-trial.sh, off the device.
#
# apply.sh, flash and omcli are stubs: apply.sh writes the status file the way
# omcid does (src/omci/reload-test.sh checks omcid itself) with the result the
# case names, flash keeps KEY=value lines in a file, omcli prints the state and
# connections the case names. What is checked is the script: the values stay
# in the RAM file until the outcome is good, a bad outcome or a new MIB reset
# loop goes back with apply.sh omci --revert, a good one is stored (LOID_OLD
# too, where the store has it) after the watch, keep and revert from outside,
# a held change, the checks of try, and that no value reaches the state file,
# the log or the kernel log.
set -u
cd "$(dirname "$0")/.." || exit 1
# shellcheck source=test/host-flock.sh
. test/host-flock.sh
S=$PWD/rootfs/skeleton/etc/scripts/identity-trial.sh
T=$(mktemp -d)
trap 'pkill -f "$T" 2>/dev/null; rm -rf "$T"' EXIT

pass=0 fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; [ -n "${2:-}" ] && printf '%s\n' "$2" | sed 's/^/        /'; fail=$((fail + 1)); }
# t NAME PATTERN TEXT: TEXT matches the extended regex PATTERN.
t() { if [[ $3 =~ $2 ]]; then ok "$1"; else no "$1" "wanted /$2/, got: $3"; fi; }
n() { if [[ $3 =~ $2 ]]; then no "$1" "did not want /$2/, got: $3"; else ok "$1"; fi; }

mkdir -p "$T/bin"
# flash get/set over a KEY=value file; a key not in it is no key at all.
cat > "$T/bin/flash" <<EOF
#!/bin/sh
f="$T/store"
case \$1 in
get) grep "^\$2=" "\$f" || { echo "GET fail."; exit 1; } ;;
set) shift
     [ -f "$T/flash-fails" ] && exit 1
     [ -f "$T/flash-slow" ] && sleep "\$(cat "$T/flash-slow")"
     # The sets numbered in flash-breaks write the first pair only and fail,
     # as when the rename of the second file is refused; those in
     # flash-refuses write nothing.
     c=\$(( \$(cat "$T/flash-count" 2>/dev/null || echo 0) + 1 )); echo \$c > "$T/flash-count"
     breaks=\$(cat "$T/flash-breaks" 2>/dev/null || echo 0)
     case " \$(cat "$T/flash-refuses" 2>/dev/null) " in *" \$c "*) exit 1 ;; esac
     while [ \$# -gt 0 ]; do
     case " \$breaks " in *" \$c "*) half=1 ;; *) half= ;; esac
     sed "s/^\$1=.*/\$1=\$2/" "\$f" > "\$f.new"; mv "\$f.new" "\$f"; echo "\$1=\$2"
     [ -z "\$half" ] || exit 1
     shift 2
     done ;;
esac
EOF
# apply.sh omci [--confirm|--revert] SECONDS: logs its arguments; a revert
# answers ok or what $T/revert-result says, anything else what $T/next says ("changed result refusals",
# after $T/delay seconds), as a new run in the status file.
cat > "$T/bin/apply" <<EOF
#!/bin/sh
echo "\$*" >> "$T/apply.log"
# fd 9 is the state lock: the watcher, and so apply.sh, must not have it.
if (: >&9) 2>/dev/null; then : > "$T/apply.fd9"; fi
n=\$(( \$(cat "$T/seq" 2>/dev/null || echo 0) + 1 )); echo \$n > "$T/seq"
if [ "\$2" = --revert ]; then [ -f "$T/revert-fails" ] && exit 1; set -- identity "\$(cat "$T/revert-result" 2>/dev/null || echo ok)" 0
else [ -f "$T/delay" ] && sleep "\$(cat "$T/delay")"; set -- \$(cat "$T/next"); fi
printf 'id=1.%s\nstate=done\nchanged=%s\naction=reregister\nresult=%s\nrefusals=%s\n' \$n "\$1" "\$2" "\$3" > "$T/status"
[ "\$2" = ok ]
EOF
cat > "$T/bin/omcli" <<EOF
#!/bin/sh
# A child that outlives the call, with whatever descriptors it was given.
if [ -f "$T/linger-next" ]; then rm -f "$T/linger-next"; sleep 30 > /dev/null 2>&1 & echo \$! > "$T/linger"; fi
case \$1 in
state) cat "$T/omcli-state" ;;
conn)  cat "$T/omcli-conn" ;;
ident) cat "$T/omcli-ident" 2>/dev/null ;;
esac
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
[ -f "$T/no-omcid" ] || echo 1
EOF
cat > "$T/bin/identity" <<EOF
#!/bin/sh
echo "\$1 trial=\$([ -e "$T/trial.conf" ] && echo present || echo absent)" >> "$T/identity.log"
EOF
chmod +x "$T/bin/"*

omcli_state() {   # omcli_state <onu> <loop>
	printf 'serial     : ODIT00000001\nonu state  : %s\nmib resets : olt 2  local 0  olt in last 600 s 1  loop %s  (loops 0)\n' "$1" "$2" > "$T/omcli-state"
}
run() {
	env PATH="$T/bin:$PATH" FLASH="${FLASH:-$T/bin/flash}" APPLY="$T/bin/apply" OMCLI="$T/bin/omcli" \
	    SELF="$S" IDENTITY="$T/bin/identity" STATE="$T/state" TRIAL="$T/trial.conf" REQ="$T/req" LOCKFILE="$T/lock" \
	    RELOAD_STATUS="$T/status" UPTIME="$T/uptime" KMSG="$T/kmsg" LOG="$T/log" \
	    GPON="$T/gpon" SAFE_FLAG="$T/safe-mode" \
	    WATCH_S="${WATCH:-2}" POLL_S=1 REVERT_WAIT_S=2 UP_S=2 \
	    sh "$S" "$@" 2>&1
}
st() { sed -n "s/^$1=//p" "$T/state" 2>/dev/null | head -n 1; }
# gone: the watcher has ended. It removes its last file after the state it
# writes, so what is left behind can only be looked at then.
gone() { for _ in $(seq 100); do kill -0 "$(st watcher)" 2>/dev/null || return 0; "$REAL_SLEEP" 0.05; done; no "the watcher is still there"; }
# settle: the background watcher ended (the phase is steady again).
settle() {
	for _ in $(seq 600); do [ "$(st phase)" = steady ] && { gone; return; }; sleep 0.1; done
	no "the trial did not end" "$(cat "$T/state" "$T/log" 2>/dev/null)"
	return 1
}
fresh() {
	rm -f "$T/state" "$T/trial.conf"* "$T/req" "$T/apply.log" "$T/delay" "$T/flash-fails" \
	      "$T/flash-breaks" "$T/flash-refuses" "$T/flash-count" "$T/revert-fails" "$T/revert-result" "$T/flash-slow" "$T/no-omcid" "$T/omcli-ident" "$T/status" "$T/identity.log"
	printf 'GPON_SN=ODIT00000001\nGPON_PLOAM_PASSWD=oldsecret\nLOID=olduser\nLOID_OLD=olduser\nLOID_PASSWD=oldpw\n' > "$T/store"
	printf 'SERVID 0: Used: 1\nSERVID 1: Used: 1\n' > "$T/omcli-conn"
	omcli_state O5 no
	echo "1000.00 1.00" > "$T/uptime"
}

# ---- 1. a good change: watched, then stored
fresh
echo "identity ok 1" > "$T/next"
out=$(run try GPON_SN=ODIT0000ABCD LOID=newuser GPON_PLOAM_PASSWD=newsecret); rc=$?
t "good: try returns at once" "re-registers with the new values" "$out"
t "good: exit 0" "^0$" "$rc"
settle
t "good: kept" "^kept$" "$(st outcome)"
t "good: identity.sh told to note what runs, after the RAM file went" "^candidate trial=absent$" "$(cat "$T/identity.log" 2>/dev/null)"
t "good: the reload result and its deactivations" "^ok 1$" "$(st result) $(st refusals)"
t "good: the serial is stored" "GPON_SN=ODIT0000ABCD" "$(cat "$T/store")"
t "good: LOID_OLD follows, as the store has it" "LOID_OLD=newuser" "$(cat "$T/store")"
n "good: no LOID_PASSWD_OLD made up" "LOID_PASSWD_OLD" "$(cat "$T/store")"
t "good: the RAM file is gone" "^absent$" "$([ -e "$T/trial.conf" ] && echo present || echo absent)"
t "good: apply.sh was told once, without a flag" "^omci 620$" "$(cat "$T/apply.log")"
t "good: before and after" "^O5 2 O5 2$" "$(st before_onu) $(st before_services) $(st after_onu) $(st after_services)"
n "good: no value in the state file" "newsecret|ODIT0000ABCD|newuser" "$(cat "$T/state")"
n "good: no value in the log or the kernel log" "newsecret|ODIT0000ABCD|newuser" "$(cat "$T/log" "$T/kmsg")"
t "good: the key names are logged" "event=identity_trial keys=GPON_SN,LOID,GPON_PLOAM_PASSWD state=kept" "$(cat "$T/kmsg")"

# With another LOID_OLD than LOID the line answers LOID_PASSWD_OLD, and so did
# the trial of a new LOID: stored in both keys, LOID_PASSWD is what is answered.
fresh
printf 'LOID=a\nLOID_OLD=b\nLOID_PASSWD=pwnew\nLOID_PASSWD_OLD=pwran\n' > "$T/store"
run try LOID=c > /dev/null
settle
t "good, LOID_OLD differed: the password that ran is stored" "^kept LOID=c LOID_OLD=c LOID_PASSWD=pwran LOID_PASSWD_OLD=pwran $" \
	"$(st outcome) $(tr '\n' ' ' < "$T/store")"
fresh
printf 'LOID=a\nLOID_OLD=b\nLOID_PASSWD=pwnew\nLOID_PASSWD_OLD=pwran\n' > "$T/store"
run try LOID=c LOID_PASSWD=pwtry > /dev/null
settle
t "good, LOID_OLD differed: a password that was tried is stored" "^kept LOID=c LOID_OLD=c LOID_PASSWD=pwtry LOID_PASSWD_OLD=pwtry $" \
	"$(st outcome) $(tr '\n' ' ' < "$T/store")"

# ---- 2. refused by the OLT: back, with --revert
for r in refused timeout no_services sn_not_applied pw_not_applied failed; do
	fresh
	echo "identity $r 3" > "$T/next"
	run try GPON_PLOAM_PASSWD=wrong > /dev/null
	settle
	t "$r: reverted, and why" "^reverted $r$" "$(st outcome) $(st reason)"
	t "$r: the store is untouched" "GPON_PLOAM_PASSWD=oldsecret" "$(cat "$T/store")"
	t "$r: the RAM file is gone" "^absent$" "$([ -e "$T/trial.conf" ] && echo present || echo absent)"
	t "$r: the revert went through the guard" "omci --revert 170$" "$(tail -n 1 "$T/apply.log")"
done

# ---- 3. a MIB reset loop that starts during the watch
fresh
echo "identity ok 0" > "$T/next"
WATCH=4 run try GPON_SN=ODIT0000ABCD > /dev/null
for _ in $(seq 50); do [ "$(st phase)" = watching ] && break; sleep 0.1; done
omcli_state O5 yes
settle
t "loop: reverted" "^reverted mib_reset_loop$" "$(st outcome) $(st reason)"
t "loop: the store is untouched" "GPON_SN=ODIT00000001" "$(cat "$T/store")"
t "loop: shown after" "^no yes$" "$(st before_loop) $(st after_loop)"

# A loop that was on before the trial is not the trial's.
fresh
omcli_state O5 yes
echo "identity ok 0" > "$T/next"
run try GPON_SN=ODIT0000ABCD > /dev/null
settle
t "loop before: kept" "^kept$" "$(st outcome)"

# ---- 4. keep and revert from outside
fresh
echo "identity ok 0" > "$T/next"
echo 2 > "$T/delay"
WATCH=30 run try LOID=newuser > /dev/null
out=$(run keep)
t "keep while applying: refused" "not yet" "$out"
for _ in $(seq 50); do [ "$(st phase)" = watching ] && break; sleep 0.1; done
out=$(run keep)
t "keep while watching: handed over" "keep handed to the trial" "$out"
settle
t "keep: stored before the window ends" "^kept$" "$(st outcome)"

fresh
echo "identity ok 0" > "$T/next"
WATCH=30 run try LOID=newuser > /dev/null
for _ in $(seq 50); do [ "$(st phase)" = watching ] && break; sleep 0.1; done
out=$(run try LOID=other)
t "a second try while one runs: refused" "already running" "$out"
run revert > /dev/null
settle
t "revert: asked" "^reverted asked$" "$(st outcome) $(st reason)"
t "revert: the store is untouched" "LOID=olduser" "$(cat "$T/store")"

# ---- 5. held by the re-registration guard
fresh
echo "identity held 0" > "$T/next"
run try --confirm GPON_SN=ODIT0000ABCD > /dev/null
settle
t "held: outcome" "^held$" "$(st outcome)"
t "--confirm reaches apply.sh" "^omci --confirm 620$" "$(cat "$T/apply.log")"
t "held: the RAM file is gone, no revert" "^absent 1$" "$([ -e "$T/trial.conf" ] && echo present || echo absent) $(wc -l < "$T/apply.log" | tr -d ' ')"

# ---- 6. the store refuses the keep
fresh
echo "identity ok 0" > "$T/next"
touch "$T/flash-fails"
out=$(run try GPON_SN=ODIT0000ABCD)
settle
t "store refused: said so, the RAM file stays" "^store_failed present$" "$(st outcome) $([ -e "$T/trial.conf" ] && echo present || echo absent)"

# ---- 6b. all keys go to the store in one flash set. When that writes a part
# only, the identity from before is put back, so a reboot does not register
# with a mix; empty stored values go back too.
fresh
echo "identity ok 0" > "$T/next"
run try GPON_SN=ODIT0000ABCD GPON_PLOAM_PASSWD=newsecret LOID=newuser > /dev/null
settle
t "four keys: kept, with one flash set" "^kept 1$" "$(st outcome) $(cat "$T/flash-count")"

fresh
printf 'GPON_SN=ODIT00000001\nGPON_PLOAM_PASSWD=\nLOID=\nLOID_OLD=\nLOID_PASSWD=\n' > "$T/store"
cp "$T/store" "$T/store.was"
echo "identity ok 0" > "$T/next"
echo 1 > "$T/flash-breaks"
run try GPON_SN=ODIT0000ABCD GPON_PLOAM_PASSWD=newsecret LOID=newuser LOID_PASSWD=newpw > /dev/null
settle
t "partial store: store_failed, the RAM file stays" "^store_failed present$" "$(st outcome) $([ -e "$T/trial.conf" ] && echo present || echo absent)"
t "partial store: the store is as it was" "^same$" "$(cmp -s "$T/store" "$T/store.was" && echo same)"
n "partial store: no value in the log" "newsecret|ODIT0000ABCD|oldsecret|ODIT00000001" "$(cat "$T/log" "$T/kmsg")"

# The key that cannot go back is named, and the outcome says the store is mixed.
fresh
echo "identity ok 0" > "$T/next"
echo 1 > "$T/flash-breaks"
echo 2 > "$T/flash-refuses"
run try GPON_PLOAM_PASSWD=newsecret GPON_SN=ODIT0000ABCD > /dev/null
settle
t "mixed store: store_mixed" "^store_mixed$" "$(st outcome)"
t "mixed store: the log names the key" "state=store_mixed new=GPON_PLOAM_PASSWD" "$(cat "$T/kmsg")"

# ---- 6c. a revert whose reload fails: not reported as reverted, and a
# second revert goes through.
fresh
echo "identity refused 3" > "$T/next"
touch "$T/revert-fails"
run try GPON_PLOAM_PASSWD=wrong > /dev/null
for _ in $(seq 100); do [ "$(st phase)" = revert_failed ] && break; sleep 0.1; done
t "revert failed: phase and outcome" "^revert_failed revert_failed refused$" "$(st phase) $(st outcome) $(st reason)"
t "revert failed: the RAM file is gone" "^absent$" "$([ -e "$T/trial.conf" ] && echo present || echo absent)"
for _ in $(seq 50); do run status | grep -q '^warning=.' && break; sleep 0.1; done
t "revert failed: status asks for a revert" "warning=the stored identity is not back" "$(run status)"
out=$(run try GPON_PLOAM_PASSWD=wrong); rc=$?
t "revert failed: a new trial is refused, omcid may run the last one" "^1 .*did not end .revert_failed" "$rc $out"
t "revert failed: and keep too" "cannot be kept any more" "$(run keep)"
rm -f "$T/revert-fails"
out=$(run revert)
t "revert again: handed to a new watcher" "revert handed to the trial" "$out"
settle
t "revert again: reverted" "^steady reverted asked$" "$(st phase) $(st outcome) $(st reason)"
t "revert again: through the guard" "omci --revert 170$" "$(tail -n 1 "$T/apply.log")"

# A driver that kept a trial value: nothing to try again, and not reverted.
fresh
echo "identity refused 3" > "$T/next"
echo sn_not_applied > "$T/revert-result"
run try GPON_SN=ODIT0000ABCD > /dev/null
for _ in $(seq 100); do [ "$(st phase)" = revert_failed ] && break; sleep 0.1; done
t "the driver kept the trial serial: revert_failed, and why" "^revert_failed refused sn_not_applied$" "$(st outcome) $(st reason) $(st revert_result)"
t "the driver kept the trial serial: asked once" "^1$" "$(grep -c -- --revert "$T/apply.log")"
# A reload that did not run on the stored values is asked for again, three
# times in all.
fresh
echo "identity refused 3" > "$T/next"
echo failed > "$T/revert-result"
run try GPON_SN=ODIT0000ABCD > /dev/null
for _ in $(seq 100); do [ "$(st phase)" = revert_failed ] && break; sleep 0.1; done
t "a revert whose reload fails: revert_failed after three" "^revert_failed failed 3$" "$(st outcome) $(st revert_result) $(grep -c -- --revert "$T/apply.log")"

# ---- 6d. the watcher is killed during the watch: status says so, no trial
# starts over it, and keep and revert still end it.
for verb in keep revert; do
	fresh
	echo "identity ok 0" > "$T/next"
	WATCH=60 run try GPON_SN=ODIT0000ABCD > /dev/null
	for _ in $(seq 100); do [ "$(st phase)" = watching ] && break; sleep 0.1; done
	kill -9 "$(st watcher)"
	sleep 0.2
	t "watcher killed: status says so" "watcher=none.warning=the trial watcher is gone" "$(run status)"
	t "watcher killed: a new trial is refused" "did not end .watching" "$(run try GPON_SN=ODIT0000ABCE)"
	t "watcher killed: $verb is taken" "$verb handed to the trial" "$(run "$verb")"
	settle
	case $verb in
	keep)   t "watcher killed, keep: stored" "^kept GPON_SN=ODIT0000ABCD$" "$(st outcome) $(grep '^GPON_SN' "$T/store")" ;;
	revert) t "watcher killed, revert: back" "^reverted GPON_SN=ODIT00000001 absent$" "$(st outcome) $(grep '^GPON_SN' "$T/store") $([ -e "$T/trial.conf" ] && echo present || echo absent)" ;;
	esac
done

# ---- 6e. a revert once the store is being written: refused, not handed to a
# watcher that no longer looks.
fresh
echo "identity ok 0" > "$T/next"
echo 2 > "$T/flash-slow"
WATCH=60 run try GPON_SN=ODIT0000ABCD > /dev/null
for _ in $(seq 100); do [ "$(st phase)" = watching ] && break; sleep 0.1; done
run keep > /dev/null
for _ in $(seq 100); do [ "$(st phase)" = storing ] && break; sleep 0.1; done
out=$(run revert); rc=$?
# What is to be stored is in no file of its own: on a full /var that one came
# out short, and the trial read as kept without the keys missing from it.
t "while storing: no other file with values" "^trial.conf trial.conf.before $" "$(cd "$T" && ls trial.conf* | tr '\n' ' ')"
t "revert while storing: refused, and why" "^1 .*is being stored" "$rc $out"
settle
t "revert while storing: kept" "^kept$" "$(st outcome)"

# ---- 6f. the lock is taken when the trial ends: the watcher waits for it
# past LOCK_S instead of leaving the trial where it is.
fresh
echo "identity refused 3" > "$T/next"
echo 2 > "$T/delay"
LOCK_S=1 run try GPON_PLOAM_PASSWD=wrong > /dev/null
hold_lock "$T/lock"
sleep 5
t "the lock is taken: the trial has not ended yet" "^applying$" "$(st phase)"
free_lock "$T/lock"
settle
t "the lock is free again: reverted" "^reverted refused$" "$(st outcome) $(st reason)"

# ---- 6g. omcid ran these values already and the line is down: nothing shows
# that they work, so they are not stored.
fresh
omcli_state O1 no
echo "none ok 0" > "$T/next"
run try GPON_SN=ODIT0000ABCD > /dev/null
settle
t "nothing changed on a line that is down: not stored" "^reverted line_down GPON_SN=ODIT00000001$" "$(st outcome) $(st reason) $(grep '^GPON_SN' "$T/store")"
fresh
echo "none ok 0" > "$T/next"
run try GPON_SN=ODIT0000ABCD > /dev/null
settle
t "nothing changed on a line that is up: stored" "^kept GPON_SN=ODIT0000ABCD$" "$(st outcome) $(grep '^GPON_SN' "$T/store")"

# omcid took a changed VLAN setting at the same time and the identity is what
# it ran: as "nothing changed", not a failure called ok.
fresh
echo "vlan ok 0" > "$T/next"
run try GPON_SN=ODIT0000ABCD > /dev/null
settle
t "only the VLAN changed for omcid: stored" "^kept GPON_SN=ODIT0000ABCD$" "$(st outcome) $(grep '^GPON_SN' "$T/store")"

# ---- 6h. someone saves another identity during the watch: the trial does not
# write over it, at the end or at keep, and it is the one gone back to.
for key in GPON_SN LOID_PASSWD; do
	fresh
	echo "identity ok 0" > "$T/next"
	WATCH=60 run try GPON_SN=ODIT0000ABCD > /dev/null
	for _ in $(seq 100); do [ "$(st phase)" = watching ] && break; sleep 0.1; done
	env PATH="$T/bin:$PATH" "$T/bin/flash" set $key ODIT0000BEEF > /dev/null
	run keep > /dev/null
	settle
	t "another $key saved during the trial: reverted, and why" "^reverted store_changed$" "$(st outcome) $(st reason)"
	t "another $key saved during the trial: it stands" "^$key=ODIT0000BEEF$" "$(grep "^$key=" "$T/store")"
	n "another $key saved during the trial: no trial value stored" "ODIT0000ABCD" "$(cat "$T/store")"
	t "another $key saved during the trial: no value left in RAM" "^$" "$(ls "$T"/trial.conf* 2>/dev/null)"
done
# ---- 6i. with the real flash: the serial number in one file, the rest in the
# other, and values with a space, a slash and a backslash in them.
fresh
echo "identity ok 0" > "$T/next"
xml() { sed 's/\([^=]*\)=\(.*\)/<Value Name="\1" Value="\2"\/>/' "$T/store"; }
{ echo '<Config>'; xml | grep -v GPON_SN; echo '</Config>'; } > "$T/cs.xml"
{ echo '<Config>'; xml | grep GPON_SN; echo '</Config>'; } > "$T/hs.xml"
export CS="$T/cs.xml" HS="$T/hs.xml" TMPDIR_="$T" ODI_CONF="$T/odi.conf" REREG_HOLD="$T/hold"
FLASH=$PWD/rootfs/skeleton/etc/scripts/flash
export FLASH
run try GPON_SN=ODIT0000ABCD 'GPON_PLOAM_PASSWD=a b/c\d' LOID=newuser > /dev/null
settle
unset FLASH
t "real flash: kept" "^kept$" "$(st outcome)"
t "real flash: the serial number" 'GPON_SN" Value="ODIT0000ABCD"' "$(cat "$T/hs.xml")"
t "real flash: the password" 'GPON_PLOAM_PASSWD" Value="a b/c\\d"' "$(cat "$T/cs.xml")"
t "real flash: LOID and LOID_OLD" "^2$" "$(grep -c 'Value="newuser"' "$T/cs.xml")"

# The second file is refused, and a key the trial does not touch holds an
# entity, as the stock firmware writes a & or a quote: flash set takes no such
# value, and the way back of the other keys must not hang on it.
fresh
echo "identity ok 0" > "$T/next"
sed 's/^LOID_PASSWD=.*/LOID_PASSWD=p\&amp;w/' "$T/store" > "$T/store.n" && mv "$T/store.n" "$T/store"
{ echo '<Config>'; xml | grep -v GPON_SN; echo '</Config>'; } > "$T/cs.xml"
{ echo '<Config>'; xml | grep GPON_SN; echo '</Config>'; } > "$T/hs.xml"
cat "$T/cs.xml" "$T/hs.xml" > "$T/xml.was"
printf '#!/bin/sh\ncase $2 in *hs.xml) exit 1 ;; esac\nexec /bin/mv "$@"\n' > "$T/bin/mv"
chmod +x "$T/bin/mv"
FLASH=$PWD/rootfs/skeleton/etc/scripts/flash
export FLASH
run try GPON_SN=ODIT0000ABCD GPON_PLOAM_PASSWD=newsecret > /dev/null
settle
unset FLASH
rm -f "$T/bin/mv"
t "real flash, an entity in another key: the partial store goes back" "^store_failed same$" \
	"$(st outcome) $(cat "$T/cs.xml" "$T/hs.xml" | cmp -s - "$T/xml.was" && echo same)"

# A key the store does not have could never be stored.
fresh
grep -v '^LOID=' "$T/store" > "$T/store.n"
mv "$T/store.n" "$T/store"
out=$(run try LOID=x); rc=$?
t "a key the store does not have: refused" "^1 .*has no LOID" "$rc $out"
t "a key the store does not have: no value left in RAM" "^$" "$(ls "$T"/trial.conf* 2>/dev/null)"

# ---- 6b. a stored identity the working line does not run: going back would
# take the line down, so nothing is tried. With the line down there is nothing
# to lose, and other keys that wait do not count.
fresh
echo "identity ok 0" > "$T/next"
echo "not applied GPON_ONU_MODEL,LOID,LOID_PASSWD (apply.sh omci)" > "$T/omcli-ident"
out=$(run try GPON_SN=ODIT0000ABCD); rc=$?
t "stored, not running: refused, the identity keys named" "another LOID,LOID_PASSWD than this working line runs" "$out"
t "stored, not running: exit 1, no apply, no RAM file" "^1 none none$" \
	"$rc $([ -f "$T/apply.log" ] && echo apply || echo none) $([ -f "$T/trial.conf" ] && echo file || echo none)"
t "stored, not running: nothing runs, and the lock is free" "re-registers with the new values" \
	"$(rm -f "$T/omcli-ident"; run try GPON_SN=ODIT0000ABCD)"
settle
fresh
echo "not applied GPON_ONU_MODEL (apply.sh omci)" > "$T/omcli-ident"
t "stored, not running: another key that waits is no reason" "re-registers with the new values" "$(run try GPON_SN=ODIT0000ABCD)"
settle
fresh
omcli_state O1 no
echo "timeout" > "$T/revert-result"
echo "identity timeout 1" > "$T/next"
echo "not applied LOID (apply.sh omci)" > "$T/omcli-ident"
t "stored, not running: a line that is down is tried" "re-registers with the new values" "$(run try GPON_SN=ODIT0000ABCD)"
settle

# A stored value the driver refused: omcid holds it, the line runs the old one.
for r in sn:GPON_SN pw:GPON_PLOAM_PASSWD; do
	fresh
	printf 'id=1.0\nstate=done\nchanged=identity\nresult=%s_not_applied\n' "${r%%:*}" > "$T/status"
	t "stored, refused by the driver (${r%%:*}): refused" "another ${r#*:} than this working line runs" "$(run try LOID=newuser)"
done
rm -f "$T/status"

# After store_failed omcid reads the RAM file over the store, so omcli ident
# names nothing, and the store still holds the identity from before.
fresh
echo "identity ok 0" > "$T/next"
touch "$T/flash-fails"
run try GPON_SN=ODIT0000ABCD LOID=newuser > /dev/null
settle
t "not stored by the last trial: store_failed" "^store_failed$" "$(st outcome)"
rm -f "$T/flash-fails" "$T/apply.log"
out=$(run try GPON_SN=ODIT0000ABCE); rc=$?
t "not stored by the last trial: another value is refused, the keys named" \
	"^1 .*could not store the GPON_SN,LOID,LOID_OLD this working line runs" "$rc $out"
t "not stored by the last trial: no apply, the RAM file as it was" "^none GPON_SN=ODIT0000ABCD LOID=newuser $" \
	"$([ -f "$T/apply.log" ] && echo apply || echo none) $(tr '\n' ' ' < "$T/trial.conf")"
echo "none ok 0" > "$T/next"
t "not stored by the last trial: the same values are taken" "re-registers with the new values" \
	"$(run try LOID=newuser GPON_SN=ODIT0000ABCD)"
settle
t "not stored by the last trial: and stored" "^kept GPON_SN=ODIT0000ABCD$" "$(st outcome) $(grep '^GPON_SN=' "$T/store")"
# Stored by hand instead: nothing is in the way of the next one.
fresh
printf 'GPON_SN=ODIT00000001\n' > "$T/trial.conf"
echo "identity ok 0" > "$T/next"
t "a RAM file the store agrees with: tried" "re-registers with the new values" "$(run try GPON_SN=ODIT0000ABCD)"
settle

# ---- 7. what try refuses, and the RAM file itself
fresh
t "a serial number the driver would refuse" "four letters or digits and eight hex" "$(run try GPON_SN=ODIT00000G01)"
t "a key that is not an identity key" "not an identity key" "$(run try VLAN_MANU_TAG_VID=10)"
t "not KEY=VALUE" "is not KEY=VALUE" "$(run try GPON_SN)"
t "nothing asked for" "usage" "$(run try)"
: > "$T/no-omcid"
t "no omcid to try it with" "no omcid is running" "$(run try GPON_SN=ODIT0000ABCD)"
rm -f "$T/no-omcid"
t "a key given twice" "GPON_SN is given twice" "$(run try GPON_SN=ODIT0000ABCD GPON_SN=ODIT0000ABCE)"
# 0x123 is text: an odd number of hex digits after 0x is not hex to the
# driver, and five characters are text it takes.
for value in 0123456789a 0123456789abcdefghij 0x0123456789abcdef012345 0123456789abcdef012g \
	' leading' 'trailing ' '   ' "$(printf 'tab\tin')" "$(printf 'cr\r')" 'éééééé'; do
	out=$(run try "GPON_PLOAM_PASSWD=$value"); rc=$?
	t "a password the driver would refuse ($value): rejected" "^1$" "$rc"
	t "a password the driver would refuse ($value): explains" "1 to 10 bytes of text" "$out"
done
# The check runs per value, the twice check on the second: a first value
# that passes the form ends at the second, never at the form.
for value in '' 0123456789 0123456789abcdefABCD 0x12 0x0123456789abcdefABCD 0x123 'a b' 'ééééé'; do
	t "a password the driver takes ('$value'): passes the form check" "is given twice" \
		"$(run try "GPON_PLOAM_PASSWD=$value" GPON_PLOAM_PASSWD=x)"
done
for key in GPON_PLOAM_PASSWD LOID LOID_PASSWD; do
	for value in 'test"value' 'test<value' 'test&value'; do
		out=$(run try "$key=$value"); rc=$?
		t "unstoreable $key: rejected before applying" "^1$" "$rc"
		t "unstoreable $key: explains the character restriction" "cannot hold a quote, < or &" "$out"
	done
done
t "invalid values: no reload requested" "^absent$" "$([ -e "$T/apply.log" ] && echo present || echo absent)"
t "invalid values: no trial file written" "^absent$" "$([ -e "$T/trial.conf" ] && echo present || echo absent)"
t "invalid values: stored password unchanged" "^GPON_PLOAM_PASSWD=oldsecret$" "$(grep '^GPON_PLOAM_PASSWD=' "$T/store")"

echo "identity ok 0" > "$T/next"
echo 2 > "$T/delay"
run try GPON_PLOAM_PASSWD=newsecret > /dev/null
t "the RAM file: root only, the values" "^-rw------- GPON_PLOAM_PASSWD=newsecret$" \
	"$(ls -l "$T/trial.conf" | cut -c1-10) $(cat "$T/trial.conf")"
out=$(run status)
t "status: the phase and the file" "phase=applying" "$out"
t "status: the RAM file is there" "trial_file=present" "$out"
n "status: no value" "newsecret" "$out"
t "status: the seconds left of the first wait" "seconds_left=620" "$out"
t "status: the watcher" "watcher=[0-9]+" "$out"
printf 'state 1\nlast_los_ms 5 state 1\n' > "$T/gpon"
t "status: no light" "light=no" "$(run status)"
printf 'state 1\nlast_los_ms 5 state 0\n' > "$T/gpon"
t "status: light" "light=yes" "$(run status)"
rm -f "$T/gpon"
t "status: a driver that does not say" "light=unknown" "$(run status)"
settle
# A page reads status line by line: every line KEY=VALUE, every key once, and
# the same keys in every state, as docs/TOOLS.md lists them.
out=$(run status)
t "status: every line is key=value" "^$" "$(printf '%s\n' "$out" | grep -v '^[a-z_]*=')"
t "status: every key once" "^$" "$(printf '%s\n' "$out" | cut -d= -f1 | sort | uniq -d)"
t "status: steady, nothing left to wait for, no watcher" "phase=steady.*seconds_left=.outcome=kept.*watcher=none.warning=.trial_file=absent" "$out"
keys_of() { run status | cut -d= -f1; }
steady=$(keys_of)
fresh
t "status: the same keys before any trial" "^same$" "$([ "$(keys_of)" = "$steady" ] && echo same)"
section=$(sed -n '/^### `identity-trial.sh`/,/^### `config-reseed.sh`/p' docs/TOOLS.md)
for k in $steady; do
	t "status: $k is documented" "^[1-9]" "$(printf '%s\n' "$section" | grep -c "^|[^|]*\`$k\`")"
done
: > "$T/safe-mode"
t "a safe-mode boot: refused" "safe-mode boot" "$(run try LOID=x)"
t "a safe-mode boot: status says so" "safe_mode_boot=1" "$(run status)"
rm -f "$T/safe-mode"

# ---- the lock descriptor: the watcher is started without it, and unlock
# lets go while a child of a bounded command still has a copy
t "the watcher and apply.sh hold no lock descriptor" "^absent$" "$([ -f "$T/apply.fd9" ] && echo present || echo absent)"
fresh
echo "identity ok 1" > "$T/next"
echo 2 > "$T/delay"
: > "$T/linger-next"
run try LOID=x > /dev/null
t "a child still holds the descriptor" "^alive$" "$(kill -0 "$(cat "$T/linger")" 2>/dev/null && echo alive)"
t "  and the lock is free all the same" "^free$" "$(lock_state "$T/lock")"
kill "$(cat "$T/linger")" 2>/dev/null
settle

# ---- the lock: a live holder makes the caller give up, a killed one leaves
# nothing to take over, and a lock that cannot be opened is said
fresh
echo "identity ok 1" > "$T/next"
hold_lock "$T/lock"
out=$(LOCK_S=2 run try LOID=x); rc=$?
t "a lock held by a live process makes the caller give up, bounded" "^1 .*busy" "$rc $out"
free_lock "$T/lock"
out=$(run try LOID=x); rc=$?
t "a holder killed with SIGKILL leaves the lock free" "^0 .*re-registers" "$rc $out"
settle
fresh
out=$(env PATH="$T/bin:$PATH" SELF="$S" STATE="$T/state" TRIAL="$T/trial.conf" REQ="$T/req" \
	LOCKFILE="$T/no/such/lock" KMSG="$T/kmsg" UPTIME="$T/uptime" FLASH="$T/bin/flash" \
	OMCLI="$T/bin/omcli" sh "$S" try LOID=x 2>&1); rc=$?
t "a lock that cannot be made: the caller is told" "^1 .*cannot make the lock" "$rc $out"
# The lock needs no new directory: where none can be made, a trial still runs.
fresh
echo "identity ok 1" > "$T/next"
mkdir -p "$T/nomkdir"
printf '#!/bin/sh\nexit 1\n' > "$T/nomkdir/mkdir"
chmod +x "$T/nomkdir/mkdir"
out=$(env PATH="$T/nomkdir:$T/bin:$PATH" FLASH="$T/bin/flash" APPLY="$T/bin/apply" OMCLI="$T/bin/omcli" \
	SELF="$S" STATE="$T/state" TRIAL="$T/trial.conf" REQ="$T/req" LOCKFILE="$T/lock2" LOCK_S=2 \
	RELOAD_STATUS="$T/status" UPTIME="$T/uptime" KMSG="$T/kmsg" LOG="$T/log" WATCH_S=2 POLL_S=1 \
	sh "$S" try LOID=x 2>&1); rc=$?
t "no directory to be had: the trial starts" "^0 .*re-registers" "$rc $out"
settle

echo
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]

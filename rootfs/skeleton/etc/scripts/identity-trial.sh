#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# identity-trial.sh -- a change of the line identity (GPON_SN,
# GPON_PLOAM_PASSWD, LOID, LOID_PASSWD) as a trial that goes back by itself.
# A wrong serial number or password leaves the line down until someone
# changes it back by hand, so nothing here stores a value the OLT has not
# taken:
#
#     identity-trial.sh try [--confirm] KEY=VALUE...
#                                   a trial: the new values go to
#                                   /var/run/identity-trial.conf, in RAM,
#                                   where omcid reads them over the store,
#                                   and omcid re-registers with them
#                                   (apply.sh omci). Returns at once; a
#                                   watcher in the background judges the
#                                   outcome. --confirm is passed to
#                                   apply.sh, for a change omcid holds back
#                                   after refused ones (docs/TOOLS.md,
#                                   "Re-registrations are counted")
#     identity-trial.sh keep        end the watch now and store the values;
#                                   only while the ONU is in O5 with services
#     identity-trial.sh revert      end the trial now, back to the stored
#                                   identity
#     identity-trial.sh status      the state as key=value lines, for a page:
#                                   the phase and the seconds left, the
#                                   outcome and why, the before and after
#                                   summary. Key names, never values
#
# The trial goes back (the RAM file removed, apply.sh omci --revert, so the
# re-registration guard lets it through and does not count it) when:
#
#   - the re-registration does not end with the ONU in O5 and services:
#     result refused (the OLT deactivated the ONU three times, or disabled
#     it), timeout (no O5 within the 150 s omcid waits), no_services,
#     sn_not_applied, pw_not_applied, failed, or no_light (still dark when
#     omcid gives up, 600 s after the activation: its wait does not run
#     while there is no light);
#   - within WATCH_S (600 s, the MIB reset loop window) of a good result, a
#     MIB reset loop starts on a line that had none before the trial
#     (omcli state, "mib resets");
#   - the line is not up, O5 with services, when the values would be stored:
#     at the end of WATCH_S, at a keep, or when omcid already ran the values.
#     It is given UP_S (60 s) to come back. What took it down, a fibre pulled
#     or an OLT that changed its mind, cannot be told from here, and only an
#     identity seen to work is stored;
#   - the store no longer holds the identity from before the trial when the
#     values would be stored: someone saved or restored another one
#     meanwhile, and that is the one the owner asked for last;
#   - omcid is restarted during the watch and does not resume: the ONU then
#     registers again, with the trial values (omci-respawn-reprovision.sh),
#     and that registration is not one this script judged;
#   - someone says revert.
#
# After WATCH_S without any of that (or at keep), the values are written to
# the store with one flash set and the RAM file removed: omcid then reads from
# the store what it already runs, and nothing is re-registered. LOID and
# LOID_PASSWD go to LOID_OLD and LOID_PASSWD_OLD as well, where the store
# has them, so the LOID rule of docs/SETTINGS.md answers the new values.
#
# A reboot during the trial undoes it: the RAM file is gone, and rcS and
# omcid read the store, which still holds the identity before the trial. A
# copy of that, $BEFORE, is kept beside the RAM file for the comparison. An
# omcid respawned during the watch that resumes keeps the ONU, and the trial,
# as they are. The RAM file holds the values themselves (mode 0600, root only, on
# a tmpfs); the state file and the log hold key names, never values.
#
# What the trial changed shows in status: before and after, the ONU state,
# the services, the MIB resets from the OLT and whether they were a loop,
# and after it the reload result and the deactivations omcid counted.
#
# Going back is judged by what omcid did, not by whether the line came up:
# once omcid gave the driver the stored identity the trial is reverted, also
# on a line that is dark or that no identity brings up (revert_result says
# how that registration went). omcid takes no reload while it runs one, and
# none while it is being respawned, so the revert is asked for again until
# it is taken, for REVERT_WAIT_S at most.
#
# A revert asked for during the first apply is handed to the watcher, which
# takes it once apply.sh omci has returned (at most APPLY_S, on a dark line).
# A trial goes back to the stored identity, so none starts on a line that is up
# while the store holds another one than it runs (saved and never applied, in
# the dark for one): the way back would take that line down.
# keep and revert always return at once: with no watcher left (it was killed,
# or the revert failed) they start one for the end of the trial. A new trial
# starts only from steady, never over one that did not end.
# Every wait is bounded, on the uptime and never on the wall clock; every
# state change is one rename of the state file, under a flock.
set -u

# confd starts its children with no environment; export a PATH so that
# commands started through busybox timeout find /sbin and /usr/sbin too.
PATH=${PATH:+$PATH:}/sbin:/usr/sbin:/bin:/usr/bin
export PATH

FLASH=${FLASH:-/etc/scripts/flash}
APPLY=${APPLY:-/etc/scripts/apply.sh}
OMCLI=${OMCLI:-omcli}
SELF=${SELF:-/etc/scripts/identity-trial.sh}
STATE=${STATE:-/var/run/identity-trial}
TRIAL=${TRIAL:-/var/run/identity-trial.conf}
BEFORE=${BEFORE:-$TRIAL.before}
REQ=${REQ:-/var/run/identity-trial.req}
LOCKFILE=${LOCKFILE:-/var/run/identity-trial.lock}
RELOAD_STATUS=${RELOAD_STATUS:-/var/run/omcid-reload}
GPON=${GPON:-/proc/odi_gpon/status}
RESUME_DECISION=${RESUME_DECISION:-/var/run/omcid-resume-decision}
HELPER=${HELPER:-/etc/scripts/omci-respawn-reprovision.sh}
SAFE_FLAG=${SAFE_FLAG:-/var/run/safe-mode}
IDENTITY=${IDENTITY:-/etc/scripts/identity.sh}
UPTIME=${UPTIME:-/proc/uptime}
KMSG=${KMSG:-/dev/kmsg}
LOG=${LOG:-/var/log/services.log}
SLEEP=${SLEEP:-sleep}
TIMEOUT=${TIMEOUT:-timeout}

# apply.sh omci, the trial: omcid holds the ONU down for 3 s and then waits
# 150 s for O5, or up to 600 s in the dark (reload.c, RL_DARK_CAP_X). A bound
# under that sees a reload that still runs, and no revert is taken then.
APPLY_S=${APPLY_S:-620}
# apply.sh omci --revert: the plain wait. Past it the line is dark, and the
# stored identity is in the driver already.
REVERT_S=${REVERT_S:-170}
REVERT_WAIT_S=${REVERT_WAIT_S:-660}  # asking again for a revert omcid did not take
WATCH_S=${WATCH_S:-600}   # after a good result, the MIB reset loop window
POLL_S=${POLL_S:-5}       # how often the watch looks
UP_S=${UP_S:-60}          # at the end, a line that is down may come back
DECISION_S=${DECISION_S:-6}  # a new omcid says whether it resumed
HELPER_S=${HELPER_S:-45}  # the longest the respawn helper can take
IO_S=${IO_S:-5}           # one flash or omcli call
LOCK_S=${LOCK_S:-10}      # waiting for the lock

KEYS="GPON_SN GPON_PLOAM_PASSWD LOID LOID_PASSWD"

say() { echo "identity-trial: $*"; }
die() { echo "identity-trial: $*" >&2; exit 1; }

# ---- the state file, the lock, the event line and spawn (trial-lib.sh). The
# phase is steady, applying, watching, storing (keep writes the store),
# reverting or revert_failed; key names only.
TAG=identity-trial
LOCK_OWNER=identity-trial.sh
STATE_KEYS="phase keys watcher started trial_deadline outcome reason result
	refusals revert_result before_onu before_services before_olt_resets
	before_loop after_onu after_services after_olt_resets after_loop
	omcid event:ev event_uptime:ev_up message:ev_msg"
case $0 in */*) TRIAL_LIB=${TRIAL_LIB:-${0%/*}/trial-lib.sh} ;; *) TRIAL_LIB=${TRIAL_LIB:-./trial-lib.sh} ;; esac
# shellcheck source=rootfs/skeleton/etc/scripts/trial-lib.sh
. "$TRIAL_LIB"

event_fields() { echo "keys=${keys:-}"; }

clear_after() {
	outcome='' reason='' result='' refusals='' revert_result=''
	after_onu='' after_services='' after_olt_resets='' after_loop=''
}

load() {
	phase=steady keys='' watcher='' started='' trial_deadline=''
	before_onu='' before_services='' before_olt_resets='' before_loop=''
	omcid='' ev='' ev_up='' ev_msg=''
	clear_after
	state_load
}
save() { state_save; }

# lock_end: the lock for the process that ends the trial, which cannot give up
# after LOCK_S as lock does: nothing comes after it, and the stick would stay
# on a trial identity. Every holder is bounded, and a dead one holds nothing;
# past 30 tries it goes on without the lock, since going back matters more.
lock_end() {
	_n=0
	until lock_try; do
		_n=$((_n + 1))
		[ "$_n" -lt 30 ] || { say "no lock ($LOCKFILE), ending the trial without it" >&2; return 0; }
		"$SLEEP" 1
	done
}

# deadline SECONDS: the uptime this phase ends at, for the seconds left.
deadline() {
	trial_deadline=$(uptime_s)
	[ -z "$trial_deadline" ] || trial_deadline=$((trial_deadline + $1))
}

# ---- what the line looks like, from omcid

# look: the ONU state, the services, the MIB resets from the OLT and whether
# they are a loop, from omcid, into look_onu, look_services, look_olt and
# look_loop. Unknown is empty.
look() {
	_st=$("$TIMEOUT" "$IO_S" "$OMCLI" state 2>/dev/null)
	look_onu=$(echo "$_st" | sed -n 's/^onu state  *: *//p' | sed -n 1p)
	look_olt=$(echo "$_st" | sed -n 's/^mib resets : olt \([0-9]*\) .*/\1/p' | sed -n 1p)
	look_loop=$(echo "$_st" | sed -n 's/^mib resets : .* loop \([a-z]*\) .*/\1/p' | sed -n 1p)
	look_services=$("$TIMEOUT" "$IO_S" "$OMCLI" conn 2>/dev/null | grep -c '^SERVID')
}
line_up() { look; [ "$look_onu" = O5 ] && [ "${look_services:-0}" -gt 0 ]; }
look_before() {
	look
	before_onu=$look_onu before_services=$look_services
	before_olt_resets=$look_olt before_loop=$look_loop
}
look_after() {   # after a look
	after_onu=$look_onu after_services=$look_services
	after_olt_resets=$look_olt after_loop=$look_loop
}

# light: yes, no or unknown, from the downstream LOS bit of the driver.
light() {
	case $("$TIMEOUT" "$IO_S" cat "$GPON" 2>/dev/null | sed -n 's/^last_los_ms [0-9]* state \([01]\)$/\1/p' | sed -n 1p) in
	0) echo yes ;;
	1) echo no ;;
	*) echo unknown ;;
	esac
}

# not_running: the identity keys whose stored value omcid does not run, named
# with commas, or nothing (also when omcid does not say). omcli ident compares
# the store with omcid; a stored value the driver refused is in omcid and not
# on the line, which the result of the last reload says (after reload_read).
not_running() {
	{
		case $rl_result in
		sn_not_applied) echo GPON_SN ;;
		pw_not_applied) echo GPON_PLOAM_PASSWD ;;
		esac
		"$TIMEOUT" "$IO_S" "$OMCLI" ident 2>/dev/null | sed -n 's/^not applied \([^ ]*\) .*/\1/p'
	} | tr ',' '\n' | sort -u | grep -xE "$(echo "$KEYS LOID_OLD LOID_PASSWD_OLD" | tr ' ' '|')" | tr '\n' ',' | sed 's/,$//'
}

# reload_read: the reload status of omcid, in one read (omcid replaces the
# file by rename), into rl_id, rl_state, rl_changed, rl_result, rl_refusals.
reload_read() {
	_rl=$(cat "$RELOAD_STATUS" 2>/dev/null)
	rl_id=$(rl_get id) rl_state=$(rl_get state) rl_changed=$(rl_get changed)
	rl_result=$(rl_get result) rl_refusals=$(rl_get refusals)
}
rl_get() { printf '%s\n' "$_rl" | sed -n "s/^$1=//p" | sed -n 1p; }

# omcid_same: the ONU still runs the trial identity as far as omcid goes: the
# omcid that registered it runs, or one that resumed from it. No omcid at all
# is one being respawned, and the line is not up meanwhile.
omcid_same() {
	_p=$(pidof omcid 2>/dev/null)
	[ -n "$_p" ] && [ -n "$omcid" ] && [ "$_p" != "$omcid" ] || return 0
	# svc-omcid.sh moved the decision of the last one away before it started
	# this one, which writes its own first thing.
	_d=0
	while [ ! -s "$RESUME_DECISION" ] && [ "$_d" -lt "$DECISION_S" ]; do
		"$SLEEP" 1
		_d=$((_d + 1))
	done
	[ "$(cat "$RESUME_DECISION" 2>/dev/null)" = resumed ] || return 1
	omcid=$_p
}

# ---- the trial

# stored: the identity the store holds now, a line for each key: KEY=value, or
# KEY alone when the store has no such key. The two OLD keys count: they
# decide which LOID is answered (docs/SETTINGS.md).
stored() {
	for _k in $KEYS LOID_OLD LOID_PASSWD_OLD; do
		_v=$(store_line "$_k")
		printf '%s\n' "${_v:-$_k}"
	done
}
# store_same: the store holds what it held when the trial started.
store_same() { [ "$(stored)" = "$(cat "$BEFORE" 2>/dev/null)" ]; }

# watcher_alive: the background watcher of this trial still runs.
watcher_alive() { [ -n "$watcher" ] && kill -0 "$watcher" 2>/dev/null; }

# ploam_ok VALUE: the password is one the driver takes (see try), counted in
# bytes as the driver counts it. Spaces at either end and control characters
# are refused too: /proc/odi_init drops some of them on the way, so the
# driver would test other bytes than the store keeps.
ploam_ok() {
	case $1 in " "* | *" ") return 1 ;; esac
	[ "$(printf '%s' "$1" | tr -d '\001-\037\177')" = "$1" ] || return 1
	n=$(printf '%s' "$1" | wc -c) || return 1
	n=$((n))
	case $1 in
	0[xX]*)
		h=${1#??}
		case $h in *[!0-9A-Fa-f]*) ;; ?*)
			[ $(((n - 2) % 2)) = 0 ] && [ "$n" -le 22 ] && return 0 ;;
		esac ;;
	esac
	[ "$n" -le 10 ] && return 0
	[ "$n" = 20 ] && case $1 in *[!0-9A-Fa-f]*) return 1 ;; *) return 0 ;; esac
	return 1
}

try() {
	confirm=
	if [ "${1:-}" = --confirm ]; then confirm=--confirm; shift; fi
	[ $# -gt 0 ] || die "usage: identity-trial.sh try [--confirm] KEY=VALUE..."
	seen=
	for a in "$@"; do
		case $a in *=*) ;; *) die "$a is not KEY=VALUE" ;; esac
		k=${a%%=*} v=${a#*=}
		case " $KEYS " in *" $k "*) ;; *) die "$k is not an identity key ($KEYS)" ;; esac
		# omcid answers the first of two, the store would keep the last.
		case " $seen " in *" $k "*) die "$k is given twice" ;; esac
		seen="$seen $k"
		# Reject values the persistent XML store cannot accept, before
		# any trial can interrupt the line. Keep this in step with flash.
		case $v in
		*[\"\<\&]*) die "$k: a value cannot hold a quote, < or &" ;;
		*"
"*) die "$k: a value cannot hold a newline" ;;
		esac
		# What the driver takes (gponsn): four characters, eight hex
		# digits. Anything else would leave the old serial in force.
		if [ "$k" = GPON_SN ]; then
			case $v in
			[A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f]) ;;
			*) die "GPON_SN must be four letters or digits and eight hex digits" ;;
			esac
		fi
		# What the driver takes (gponpw, odi_gpon_pw.c): empty, 1 to 10
		# characters of text, 20 hex digits, or 0x and an even number of
		# hex digits up to 20. Anything else would leave the old
		# password in force while the trial reads as passed.
		if [ "$k" = GPON_PLOAM_PASSWD ] && ! ploam_ok "$v"; then
			die "GPON_PLOAM_PASSWD must be 1 to 10 bytes of text without spaces at either end, 20 hex digits, or 0x and up to 20 hex digits (an even number)"
		fi
	done

	[ ! -f "$SAFE_FLAG" ] || die "this is a safe-mode boot, with the fibre side off: reboot first"
	lock
	load
	if [ "$phase" != steady ]; then
		unlock
		watcher_alive || die "the last trial did not end ($phase, keys $keys); identity-trial.sh revert first"
		die "a trial is already running ($phase, keys $keys); keep or revert it first"
	fi
	if [ -z "$(pidof omcid 2>/dev/null)" ]; then
		unlock
		die "no omcid is running, so nothing can be tried; init starts it again unless it is turned off"
	fi
	# omcid takes one reload at a time; on a dark line one runs for up to
	# 600 s, the one of the last revert included.
	reload_read
	if [ "$rl_state" = running ] && kill -0 "${rl_id%%.*}" 2>/dev/null; then
		unlock
		die "omcid still applies the last change (on a line without light for up to 10 minutes); nothing was tried. Try again once it is done"
	fi
	look_before
	if [ "$before_onu" = O5 ] && [ "${before_services:-0}" -gt 0 ]; then
		_nr=$(not_running)
		if [ -n "$_nr" ]; then
			unlock
			die "the store holds another $_nr than this working line runs, and a failed trial would go back to it; nothing was tried. Apply it first (apply.sh omci, or a reboot), or store the one that runs (flash set, or Setup in the web UI)"
		fi
	fi
	keys=
	for a in "$@"; do
		case " $keys " in *" ${a%%=*} "*) ;; *) keys="${keys:+$keys,}${a%%=*}" ;; esac
	done
	( umask 077; stored > "$BEFORE.new.$$" ) && put_in_place "$BEFORE" ||
		{ rm -f "$BEFORE.new.$$"; unlock; die "could not write $BEFORE, nothing was tried"; }
	for a in "$@"; do
		grep -q "^${a%%=*}=" "$BEFORE" && continue
		rm -f "$BEFORE"
		unlock
		die "the config store has no ${a%%=*} or cannot be read, so the value could not be stored later; nothing was tried"
	done
	# After store_failed or store_mixed the RAM file is still there, and omcid
	# reads it over the store: omcli ident names nothing then. The same values
	# again change nothing on the line, and may be stored this time.
	if [ -f "$TRIAL" ] && [ "$before_onu" = O5 ] && [ "${before_services:-0}" -gt 0 ] &&
	   [ "$(printf '%s\n' "$@" | sort)" != "$(sort "$TRIAL")" ]; then
		_nr=$(sets_make | sed 's/=.*//' | tr '\n' ',' | sed 's/,$//')
		if [ -n "$_nr" ]; then
			rm -f "$BEFORE"
			unlock
			die "the last trial could not store the $_nr this working line runs, and a failed trial would go back to the stored one; nothing was tried. Store what runs first: the values of the last trial again (try, flash set, or Setup in the web UI)"
		fi
	fi
	clear_after
	started=$(uptime_s)
	rm -f "$REQ"
	phase=applying
	deadline "$APPLY_S"
	watcher=
	# The state before the values: a trial cut short here is seen, and
	# reverted, from status.
	save || { rm -f "$BEFORE"; unlock; die "nothing was tried"; }
	# The values: RAM only, readable by root alone.
	( umask 077; for a in "$@"; do printf '%s\n' "$a"; done > "$TRIAL.new.$$" ) &&
		mv "$TRIAL.new.$$" "$TRIAL" || {
		rm -f "$TRIAL.new.$$" "$BEFORE"
		phase=steady trial_deadline=''
		save
		unlock
		die "could not write $TRIAL, nothing was tried"
	}
	# shellcheck disable=SC2086 # empty or --confirm
	spawn _watch $confirm
	watcher=$!
	event identity_trial "state=start before_onu=$before_onu before_services=$before_services"
	save
	unlock
	say "omcid re-registers with the new values now; the line drops for a while. identity-trial.sh status shows the outcome"
}

# restore_identity: the stored identity into omcid and the driver, with the RAM
# file already gone. Judged by the reload omcid ran, whose result goes to
# revert_result: once the values are in the driver the identity is back,
# whether or not the line came up with it. Fails when omcid says the driver
# kept a trial value, when three reloads did not run on the stored values
# (failed, held, unreadable), or when none was taken within REVERT_WAIT_S.
# The helper of an omcid just respawned is waited out first: it activates the
# ONU at its end, and in the 3 s hold of the reload that leaves the ONU active,
# where the driver takes no serial number.
restore_identity() {
	_h=0
	while pgrep -f " $HELPER" > /dev/null 2>&1 && [ "$_h" -lt "$HELPER_S" ]; do
		"$SLEEP" 1
		_h=$((_h + 1))
	done
	reload_read
	_seen=$rl_id _tries=0 _t=0
	while :; do
		"$APPLY" omci --revert "$REVERT_S"
		reload_read
		if [ -n "$rl_id" ] && [ "$rl_id" != "$_seen" ]; then
			case $rl_state:$rl_result in
			# Past REVERT_S and still waiting for light.
			running:activated) revert_result=activated; return 0 ;;
			running:*) ;;
			*:ok|*:no_services|*:timeout|*:refused|*:no_light|*:no_serial)
				revert_result=$rl_result
				return 0 ;;
			*:sn_not_applied|*:pw_not_applied)
				revert_result=$rl_result
				return 1 ;;
			*)
				_seen=$rl_id revert_result=$rl_result
				_tries=$((_tries + 1))
				[ "$_tries" -lt 3 ] || return 1 ;;
			esac
		fi
		[ "$_t" -lt "$REVERT_WAIT_S" ] || return 1
		"$SLEEP" "$POLL_S"
		_t=$((_t + POLL_S))
	done
}

# finish_revert REASON: back to the store. The RAM file goes first, so the
# reload finds the stored identity; --revert, so the guard lets it through.
# One that could not be done leaves phase and outcome at revert_failed, not
# steady: omcid may still run the trial values, and identity-trial.sh revert
# tries again.
finish_revert() {
	lock_end
	load
	phase=reverting trial_deadline='' outcome='' reason=$1 revert_result=''
	rm -f "$TRIAL" "$BEFORE" "$REQ"
	event identity_trial "state=revert reason=$reason"
	save
	unlock
	reverted=yes
	restore_identity || reverted=no
	_rr=$revert_result
	look
	lock_end
	load
	look_after
	revert_result=$_rr
	if [ "$reverted" = no ]; then
		phase=revert_failed trial_deadline=''
		outcome=revert_failed
		event identity_trial "state=revert_failed reason=$reason revert_result=$revert_result after_onu=$after_onu after_services=$after_services"
		save
		unlock
		say "the revert did not end well (apply.sh output above, /var/log/omcid.log): omcid may still run the trial values. identity-trial.sh revert tries again" >&2
		return 1
	fi
	phase=steady trial_deadline=''
	outcome=reverted
	event identity_trial "state=reverted reason=$reason revert_result=$revert_result after_onu=$after_onu after_services=$after_services"
	save
	unlock
}

# store_line KEY: KEY=value as the store holds it, or nothing.
store_line() {
	"$TIMEOUT" "$IO_S" "$FLASH" get "$1" 2>/dev/null | sed -n "/^$1=/p" | sed -n 1p
}
# store_set LINES: the KEY=value lines into the store, all in one flash set,
# which checks every one of them before it writes. What it refuses, and why,
# goes to the log: key names, no values.
store_set() {
	_lines=$1
	set --
	while IFS= read -r a; do
		case $a in *=*) set -- "$@" "${a%%=*}" "${a#*=}" ;; esac
	done <<EOF_LINES
$_lines
EOF_LINES
	[ $# -eq 0 ] || "$TIMEOUT" "$IO_S" "$FLASH" set "$@" > /dev/null
}
# store_new: the keys whose value is not the one from before the trial.
store_new() { stored | grep -vxF -f "$BEFORE" | sed 's/=.*//' | tr '\n' ',' | sed 's/,$//'; }
# store_back: the identity from before the trial into the store, the keys that
# differ alone. flash set takes all of them or none, and refuses an entity such
# as &amp; in a value the stock firmware wrote: one in a key that still holds it
# is no reason to leave the others.
store_back() { store_set "$(stored | grep -vxF -f - "$BEFORE")" || store_same; }

# sets_make: what the store has to change, a line for each key, from the RAM
# file and $BEFORE: LOID_OLD and LOID_PASSWD_OLD follow their key where the
# store has them, and a value the store has already costs no write. Held in
# sets and not in a file, which a full /var would cut short: a key missing
# there would not be stored, and the trial would still read as kept.
# Where LOID and LOID_OLD differ the password answered is LOID_PASSWD_OLD
# (docs/SETTINGS.md). A new LOID alone ran with that one, and once stored in
# both keys LOID_PASSWD would be answered: it takes the one that ran.
sets_make() {
	while IFS= read -r a; do
		for k in "${a%%=*}" "${a%%=*}_OLD"; do
			grep -q "^$k=" "$BEFORE" || continue
			grep -qxF -e "$k=${a#*=}" "$BEFORE" || printf '%s\n' "$k=${a#*=}"
		done
	done < "$TRIAL"
	if grep -q '^LOID=' "$TRIAL" && ! grep -q '^LOID_PASSWD=' "$TRIAL" &&
	   grep -q '^LOID_OLD=' "$BEFORE" && grep -q '^LOID_PASSWD=' "$BEFORE" &&
	   [ "$(sed -n 's/^LOID=//p' "$BEFORE")" != "$(sed -n 's/^LOID_OLD=//p' "$BEFORE")" ]; then
		k=$(sed -n 's/^LOID_PASSWD_OLD=//p' "$BEFORE")
		grep -qxF -e "LOID_PASSWD=$k" "$BEFORE" || printf '%s\n' "LOID_PASSWD=$k"
	fi
}

# undo_partial: a watcher killed while it stored may have left the new values
# there, or its flash set still at it, which the writer lock waits for. The
# phase stays storing until the old ones are back: revert tries again.
undo_partial() {
	[ "$phase" = storing ] && [ -f "$BEFORE" ] || return 0
	store_back && return 0
	lock_end
	load
	event identity_trial "state=store_mixed new=$(store_new)"
	save
	unlock
	return 1
}

# finish_keep: the values into the store, then the RAM file away, once the line
# is up with them; one that stays down for UP_S goes back instead. A flash set
# that fails leaves the store as it was, but for one case: the serial number
# and the passwords are in two files, and the second rename can fail after the
# first. The values from before are put back then, and if that fails too the
# keys that hold a new value are named (outcome store_mixed). The RAM file
# stays after a failure, so omcid keeps answering what the OLT took: the next
# reboot reads the store.
finish_keep() {
	_t=0
	until line_up; do
		[ "$(take_req)" != revert ] || { finish_revert asked; return; }
		if [ "$_t" -ge "$UP_S" ]; then
			if [ "$(light)" = no ]; then finish_revert no_light; else finish_revert line_down; fi
			return
		fi
		"$SLEEP" "$POLL_S"
		_t=$((_t + POLL_S))
	done
	omcid_same || { finish_revert omcid_restarted; return; }
	lock_end
	load
	# A revert asked for up to here wins; from here on ask refuses it.
	if [ "$(take_req)" = revert ]; then
		unlock
		finish_revert asked
		return
	fi
	phase=storing trial_deadline=''
	save
	unlock
	# A second look, since one flash get that timed out reads as a change.
	store_same || store_same || { finish_revert store_changed; return; }
	kept=no mixed=''
	sets=$(sets_make) && store_set "$sets" && kept=yes
	# One cut off by the bound may have written, and goes back the same way.
	[ "$kept" = yes ] || store_same || store_back || mixed=$(store_new)
	look
	lock_end
	load
	look_after
	phase=steady trial_deadline=''
	if [ "$kept" = no ]; then
		if [ -n "$mixed" ]; then
			outcome=store_mixed
			event identity_trial "state=store_mixed new=$mixed"
			say "the OLT took the new identity but the store refused a part of it, and $mixed could not go back: the store holds a mix of old and new values. Set them by hand before a reboot" >&2
		else
			outcome=store_failed
			event identity_trial "state=store_failed"
			say "the OLT took the new identity but the store refused it: the store keeps the identity before the trial, and omcid keeps the trial values until a reboot, which reads the store. Set them by hand" >&2
		fi
		save
		rm -f "$BEFORE"
		unlock
		return 1
	fi
	rm -f "$TRIAL"
	# No reload follows a keep, so omcid takes no note of the values the
	# line now runs from the store (docs/SETTINGS.md).
	"$TIMEOUT" "$IO_S" "$IDENTITY" candidate > /dev/null 2>&1
	outcome=kept
	event identity_trial "state=kept after_onu=$after_onu after_services=$after_services"
	save
	rm -f "$BEFORE"
	unlock
}

# seconds_left: until the deadline of this phase, 0 past it, empty with none.
seconds_left() {
	_up=$(uptime_s)
	[ -n "$trial_deadline" ] && [ -n "$_up" ] || return 0
	_left=$((trial_deadline - _up))
	[ "$_left" -gt 0 ] || _left=0
	echo "$_left"
}

# take_req: a keep or revert asked for during the watch, or nothing. Moved
# aside before it is read, so one asked for in between is not lost.
take_req() {
	mv "$REQ" "$REQ.taken" 2>/dev/null || return 0
	cat "$REQ.taken" 2>/dev/null
	rm -f "$REQ.taken"
}

# _watch [--confirm]: the background half. Applies, judges, watches, ends.
watch() {
	reload_read
	before=$rl_id
	"$APPLY" omci ${1:+"$1"} "$APPLY_S"
	reload_read
	# apply.sh reports one reload: it has to be a new one, and done. None is
	# there when omcid was not running, was busy, or died on the way.
	if [ -z "$rl_id" ] || [ "$rl_id" = "$before" ] || [ "$rl_state" != "done" ]; then
		finish_revert no_answer
		return
	fi
	lock_end
	load
	result=$rl_result refusals=$rl_refusals omcid=${rl_id%%.*}
	save
	unlock
	res=$result
	case $rl_changed:$res in
	none:ok|vlan:ok)
		finish_keep
		return ;;
	identity:held)
		# omcid did not re-register: it runs what it ran, and the
		# store holds that too. Nothing to undo but the RAM file.
		rm -f "$TRIAL" "$BEFORE"
		lock_end
		load
		phase=steady trial_deadline=''
		outcome=held
		event identity_trial "state=held"
		save
		unlock
		return ;;
	identity:ok) ;;
	*)
		finish_revert "$res"
		return ;;
	esac

	[ "$(take_req)" != revert ] || { finish_revert asked; return; }
	lock_end
	load
	phase=watching
	deadline "$WATCH_S"
	event identity_trial "state=watching window_s=$WATCH_S"
	save
	unlock
	# The deadline is the uptime; the seconds slept are counted too, so the
	# window ends even without a readable uptime.
	waited=0
	while [ "$waited" -lt "$WATCH_S" ] && [ "$(seconds_left)" != 0 ]; do
		"$SLEEP" "$POLL_S"
		waited=$((waited + POLL_S))
		case $(take_req) in
		revert) finish_revert asked; return ;;
		keep)   break ;;
		esac
		omcid_same || { finish_revert omcid_restarted; return; }
		look
		if [ "$look_loop" = yes ] && [ "$before_loop" = no ]; then
			finish_revert mib_reset_loop
			return
		fi
	done
	finish_keep
}

# ask VERB: hand keep or revert to the watcher, under the lock, so the phase
# read here is the one the request meets. When no watcher runs any more (it
# was killed, or the revert failed), one is started to end the trial.
ask() {
	up=yes
	[ "$1" != keep ] || line_up || up=no
	lock
	load
	no=''
	case $1:$phase in
	*:steady)       no="no trial is running" ;;
	revert:*)       ;;
	keep:watching)
		[ "$up" = yes ] || no="not now: the ONU is not in O5 with services, and only an identity that works is stored" ;;
	keep:applying)  no="not yet: the ONU is not back in O5 with services ($phase)" ;;
	keep:storing)   ;;
	*)              no="this trial cannot be kept any more ($phase)" ;;
	esac
	if [ -z "$no" ] && watcher_alive; then
		case $1:$phase in
		revert:reverting)
			unlock
			say "the trial is already going back; identity-trial.sh status shows when it is done"
			return 0 ;;
		*:storing) no="the new identity is being stored, which takes seconds; see identity-trial.sh status" ;;
		*) echo "$1" > "$REQ" || no="could not write $REQ" ;;
		esac
	elif [ -z "$no" ]; then
		spawn "_$1"
		case $1:$phase in keep:*|*:storing) ;; *) phase=reverting outcome='' ;; esac
		watcher=$!
		save
	fi
	unlock
	[ -z "$no" ] || die "$no"
	say "$1 handed to the trial (pid $watcher); identity-trial.sh status shows when it is done"
}

status() {
	load
	if [ "$phase" != steady ] && ! watcher_alive; then
		# The watcher may have ended between the two looks.
		load
	fi
	warning=''
	if [ "$phase" = steady ]; then
		watcher=none
	elif ! watcher_alive; then
		watcher=none
		case $phase in
		revert_failed) warning="the stored identity is not back: identity-trial.sh revert tries again" ;;
		watching) warning="the trial watcher is gone: identity-trial.sh revert or keep" ;;
		*) warning="the trial watcher is gone: identity-trial.sh revert" ;;
		esac
	fi
	echo "phase=$phase"
	echo "trial_deadline=$trial_deadline"
	echo "uptime=$(uptime_s)"
	echo "seconds_left=$(seconds_left)"
	echo "outcome=$outcome"
	echo "reason=$reason"
	echo "result=$result"
	echo "refusals=$refusals"
	echo "revert_result=$revert_result"
	echo "keys=$keys"
	echo "started=$started"
	echo "watcher=$watcher"
	echo "warning=$warning"
	if [ -f "$TRIAL" ]; then echo "trial_file=present"; else echo "trial_file=absent"; fi
	echo "light=$(light)"
	echo "before_onu=$before_onu"
	echo "before_services=$before_services"
	echo "before_olt_resets=$before_olt_resets"
	echo "before_loop=$before_loop"
	echo "after_onu=$after_onu"
	echo "after_services=$after_services"
	echo "after_olt_resets=$after_olt_resets"
	echo "after_loop=$after_loop"
	echo "event=$ev"
	echo "event_uptime=$ev_up"
	echo "message=$ev_msg"
	[ -f "$SAFE_FLAG" ] && echo "safe_mode_boot=1" || echo "safe_mode_boot=0"
	return 0
}

case "${1:-}" in
try)    shift; try "$@" ;;
keep)   ask keep ;;
revert) ask revert ;;
status) status ;;
_watch) shift; watch "$@" ;;
_keep)  load; undo_partial && finish_keep ;;
_revert) load; undo_partial && finish_revert asked ;;
*)      echo "usage: $0 try [--confirm] KEY=VALUE...|keep|revert|status" >&2; exit 1 ;;
esac

#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# identity.sh -- the way back to the settings the line worked with
# (docs/SETTINGS.md, "The identity snapshot").
#
#     identity.sh snapshot   rcS, every boot: note the settings this boot
#                            applies, and write the first copy when there is
#                            none yet
#     identity.sh candidate  omcid, each time it applies settings: note them
#     identity.sh good       omcid, after 10 minutes of a working line: save
#                            what was noted, when it differs from the saved
#     identity.sh show       the saved identity against the current values,
#                            secrets hidden
#     identity.sh info       confirmed or not, when saved, and which of the
#                            other saved settings differ (names only)
#     identity.sh restore    write the saved values back
#     identity.sh replace --yes
#                            make the current identity the saved one, on
#                            purpose
#
# Two files on the config partition, mode 600, never in lastgood*.xml (the
# stock firmware drops a key it does not know at its first save) and not in
# odi.conf (flash get reads that as live settings):
#
#     /var/config/identity.orig  the 13 identity keys as the first boot found
#                                them (or as replace --yes left them). Not
#                                confirmed: the line may never have worked
#     /var/config/identity.good  the identity and the line settings the line
#                                last worked with. It wins while it exists
#
# One line per key:
#
#     <store> <KEY>=<value>     store is cs, hs, odi or sw (a switch file);
#                               the value is the raw text of the store
#                               (XML-escaped for cs and hs)
#     - <KEY>                   the key was in no store
#
# after the header lines image= (the image that took it) and taken= (orig) or
# saved= (good), UTC, or unknown when the clock was not set yet; the good file
# also has confirmed=yes. A key with no line at all is one the file does not
# know about: restore keeps the current value.
#
# What is saved is what was applied, not what is stored: candidate notes the
# stores in RAM at the moment they are applied, and good saves that note. The
# keys that apply at boot only keep the value of the boot.
#
# Writes go through the writer lock of flash, so a save or a restore can never
# interleave with a `flash set` from the web UI, and every file is built
# beside its target and renamed over it, so a power cut leaves the old file
# whole. restore writes CS, HS, odi.conf and the switch one after the other: a
# power cut between two of them leaves some keys restored, and running restore
# again finishes the job.
#
# restore does not apply anything: it prints what each change needs
# (apply.sh omci, or a reboot).
set -u

PATH=${PATH:+$PATH:}/sbin:/usr/sbin:/bin:/usr/bin
export PATH

CS=${CS:-/var/config/lastgood.xml}
HS=${HS:-/var/config/lastgood_hs.xml}
ODI_CONF=${ODI_CONF:-/var/config/odi.conf}
SNAP=${SNAP:-/var/config/identity.orig}
TMPDIR_=${TMPDIR_:-/var/tmp}
FLASH_LOCK=${FLASH_LOCK:-$TMPDIR_/flash-writer.lock}
LOCK_S=${LOCK_S:-5}
SAFE_FLAG=${SAFE_FLAG:-/var/run/safe-mode}
BUILD=${BUILD:-/etc/odi-build}
VERSION_FILE=${VERSION_FILE:-/etc/version}
OMCI_IDENTITY_ON=${OMCI_IDENTITY_ON:-/etc/config/omci-identity.on}

GOOD=${GOOD:-/var/config/identity.good}
CAND=${CAND:-/var/run/identity.candidate}
BOOT_CAND=${BOOT_CAND:-/var/run/identity.boot}
TRIAL=${TRIAL:-/var/run/identity-trial.conf}

# The identity keys, in the order they are written. ONU_HW_VERSION and
# ONU_VENDOR_ID are odi-only keys (odi.conf); the rest are stock keys.
# MAC_KEY, PON_VENDOR_ID and GPON_PLOAM_FORMAT are read by the stock firmware
# only.
KEYS="GPON_SN GPON_PLOAM_PASSWD ELAN_MAC_ADDR GPON_ONU_MODEL LOID LOID_PASSWD LOID_OLD LOID_PASSWD_OLD ONU_HW_VERSION ONU_VENDOR_ID MAC_KEY PON_VENDOR_ID GPON_PLOAM_FORMAT"
# The settings that can break the line, saved with a working line only. The
# switch of the own line settings comes first, as restore needs it first. The
# last three apply at their next use, with no reload (LIVE_KEYS).
LIVE_KEYS="OMCI_TCONT_ALLOC_UNSET OMCI_GEM_US_RATE OMCI_UNI_LOCK"
SETTINGS="ODI_OWN_LINE omci-identity.on OMCC_VER VLAN_CFG_TYPE VLAN_MANU_MODE VLAN_MANU_TAG_VID VLAN_MANU_TAG_PRI VLAN_EAPOL_UNTAGGED VLAN_MANU_OUTER_VID OMCI_MCAST_VID RTK_DEVINFO_SPECVER SVLAN_TPID_8100 ODI_LASER_UNVERIFIED OMCI_CUSTOM_MCAST OMCI_CUSTOM_ME OMCI_VEIP_SLOT_ID OMCI_VEIP OMCI_PRIVATE_ME OMCI_FIXED_ME OMCI_UNKNOWN_ME_OK OMCI_POTS_PORTS OMCI_POTS_SLOT_ID OMCI_ETH_PORTS OMCI_ONU2G_CAPS OMCI_SW_VER1 OMCI_SW_VER2 OMCI_VENDOR_PRODUCT_CODE $LIVE_KEYS"
ALL="$KEYS $SETTINGS"
ODI_ONLY="ONU_HW_VERSION ONU_VENDOR_ID ODI_OWN_LINE VLAN_EAPOL_UNTAGGED VLAN_MANU_OUTER_VID OMCI_MCAST_VID SVLAN_TPID_8100 ODI_LASER_UNVERIFIED OMCI_VEIP OMCI_PRIVATE_ME OMCI_FIXED_ME OMCI_UNKNOWN_ME_OK OMCI_POTS_PORTS OMCI_POTS_SLOT_ID OMCI_ETH_PORTS OMCI_ONU2G_CAPS $LIVE_KEYS"
# As LINE_KEYS of flash: kept in odi.conf while ODI_OWN_LINE=1.
LINE_KEYS="OMCC_VER VLAN_CFG_TYPE VLAN_MANU_MODE VLAN_MANU_TAG_VID VLAN_MANU_TAG_PRI"
SECRETS="GPON_PLOAM_PASSWD LOID_PASSWD LOID_PASSWD_OLD MAC_KEY OMCI_FIXED_ME"
# Applied at boot only: every note after the boot one keeps the boot value.
BOOT_KEYS="ELAN_MAC_ADDR SVLAN_TPID_8100 ODI_LASER_UNVERIFIED MAC_KEY PON_VENDOR_ID GPON_PLOAM_FORMAT"
# What a change needs to take effect (docs/SETTINGS.md, the key table).
OMCI_KEYS="GPON_SN GPON_PLOAM_PASSWD LOID LOID_PASSWD LOID_OLD LOID_PASSWD_OLD GPON_ONU_MODEL ONU_HW_VERSION ONU_VENDOR_ID omci-identity.on OMCC_VER OMCI_SW_VER1 OMCI_SW_VER2 OMCI_VENDOR_PRODUCT_CODE OMCI_UNKNOWN_ME_OK OMCI_FIXED_ME OMCI_VEIP OMCI_PRIVATE_ME OMCI_VEIP_SLOT_ID OMCI_CUSTOM_ME OMCI_POTS_PORTS OMCI_POTS_SLOT_ID OMCI_ETH_PORTS OMCI_ONU2G_CAPS"
VLAN_KEYS="VLAN_CFG_TYPE VLAN_MANU_MODE VLAN_MANU_TAG_VID VLAN_MANU_TAG_PRI VLAN_EAPOL_UNTAGGED VLAN_MANU_OUTER_VID OMCI_MCAST_VID RTK_DEVINFO_SPECVER OMCI_CUSTOM_MCAST"
OMCI_SWITCHED="GPON_ONU_MODEL ONU_HW_VERSION ONU_VENDOR_ID"
STOCK_ONLY="MAC_KEY PON_VENDOR_ID GPON_PLOAM_FORMAT"
# Keys added after the first snapshot format. An identity.orig taken by an
# earlier image has no line for them, and reads them as absent: show says so,
# and restore keeps the current value. Any other identity key missing is a
# broken file.
LATER_KEYS="ONU_VENDOR_ID"

say() { echo "identity: $*"; }
die() { echo "identity: $*" >&2; exit 1; }

in_list() {  # in_list WORD LIST
	for w_ in $2; do [ "$w_" = "$1" ] && return 0; done
	return 1
}

take_lock() {
	command -v flock >/dev/null 2>&1 || die "no flock to take the writer lock"
	( : >> "$FLASH_LOCK" ) 2>/dev/null || die "cannot open the writer lock $FLASH_LOCK"
	exec 9>>"$FLASH_LOCK"
	_i=0
	while ! flock -n 9; do
		[ "$_i" -lt "$LOCK_S" ] || die "busy, a flash holds $FLASH_LOCK"
		sleep 1
		_i=$((_i + 1))
	done
	# What a killed run left behind, as take_lock of flash does.
	rm -rf "$SNAP".tmp.* "$GOOD".tmp.* "$CS".new.* "$HS".new.* "$ODI_CONF".new.* "$TMPDIR_"/identity.[0-9]*
}

# dump_keys "KEY..." [CSFILE HSFILE ODIFILE SWITCH]: one line per key, as the
# files above hold them. CS before HS, as flash get reads them; a line key is
# read from odi.conf while ODI_OWN_LINE=1 there, as flash and omcid read it.
dump_keys() {
	_c=${2:-$CS} _h=${3:-$HS} _o=${4:-$ODI_CONF} _sw=${5-}
	[ -f "$_o" ] || _o=/dev/null
	[ $# -ge 5 ] || { [ ! -e "$OMCI_IDENTITY_ON" ] || _sw=1; }
	awk -v keys="$1" -v odi_only="$ODI_ONLY" -v line_keys="$LINE_KEYS" -v sw="$_sw" '
		FILENAME == ARGV[3] {
			i = index($0, "=")
			if (i < 2)
				next
			k = substr($0, 1, i - 1)
			if (k == "ODI_OWN_LINE" || index(" " line_keys " ", " " k " "))
				sub(/\r$/, "")
			if (!(k in odi))
				odi[k] = substr($0, i + 1)
			next
		}
		match($0, /Name="[A-Za-z0-9_]*" Value="[^"]*"/) {
			s = substr($0, RSTART + 6, RLENGTH - 7)
			i = index(s, "\"")
			k = substr(s, 1, i - 1)
			v = substr(s, i + 9)
			if (FILENAME == ARGV[1] && !(k in cs))
				cs[k] = v
			if (FILENAME == ARGV[2] && !(k in hs))
				hs[k] = v
		}
		END {
			n = split(keys, key, " ")
			for (j = 1; j <= n; j++) {
				k = key[j]
				only = index(" " odi_only " ", " " k " ")
				line = index(" " line_keys " ", " " k " ")
				if (k == "omci-identity.on")
					print(sw == "" ? "- " k : "sw " k "=1")
				else if (k in odi && (only || line && odi["ODI_OWN_LINE"] == "1"))
					print "odi " k "=" odi[k]
				else if (!only && k in cs)
					print "cs " k "=" cs[k]
				else if (!only && k in hs)
					print "hs " k "=" hs[k]
				else
					print "- " k
			}
		}' "$_c" "$_h" "$_o"
}

# get_line KEY: from the key lines on stdin, "<store> <value>" or "-", and
# nothing when KEY has no line.
get_line() {
	sed -n -e "s/^cs $1=/cs /p" -e "s/^hs $1=/hs /p" -e "s/^odi $1=/odi /p" \
		-e "s/^sw $1=/sw /p" -e "s/^- $1\$/-/p"
}

# The key lines of a file.
body() { grep -E '^(cs|hs|odi|sw|-) ' "$1"; }

# key_line KEY: from the key lines on stdin, the line of KEY. Anchored at the
# start, as a value may hold the text of another key.
key_line() { grep -e "^[a-z]* $1=" -e "^- $1\$"; }

# diff_keys A B: the keys of the key lines A whose value is another one in the
# key lines B. The store a value is in does not count.
diff_keys() {
	printf '%s\n--\n%s\n' "$1" "$2" | awk '
		$0 == "--" { second = 1; next }
		$0 != "" {
			s = substr($0, index($0, " ") + 1)
			i = index(s, "=")
			k = i ? substr(s, 1, i - 1) : s
			v = i ? substr(s, i) : "-"
			if (second) {
				b[k] = v
			} else {
				a[k] = v
				order[++n] = k
			}
		}
		END {
			for (j = 1; j <= n; j++) {
				k = order[j]
				if (a[k] != (k in b ? b[k] : "-"))
					print k
			}
		}'
}

# merge LINES OVER: LINES, each line whose key has a line in OVER replaced by
# that one, in place.
merge() {
	printf '%s\n--\n%s\n' "$2" "$1" | awk '
		$0 == "--" { second = 1; next }
		$0 != "" {
			s = substr($0, index($0, " ") + 1)
			i = index(s, "=")
			k = i ? substr(s, 1, i - 1) : s
			if (!second)
				over[k] = $0
			else
				print(k in over ? over[k] : $0)
		}'
}

# The stores must be there and whole, and carry a serial: a store that does
# not is never frozen as the identity of this stick.
check_stores() {
	[ -f "$CS" ] && [ -f "$HS" ] || die "$CS or $HS is not there -- is the config partition mounted?"
	grep -q '</Config>' "$CS" && grep -q '</Config>' "$HS" || die "$CS or $HS is not a whole config file, no snapshot taken"
	case $(dump_keys GPON_SN | get_line GPON_SN) in
	cs\ ?*|hs\ ?*) ;;
	*) die "no GPON_SN in the config store, no snapshot taken" ;;
	esac
}

image_name() {
	_n=$(sed -n 's/^image=//p' "$BUILD" 2>/dev/null | head -n 1)
	[ -n "$_n" ] || _n=$(head -n 1 "$VERSION_FILE" 2>/dev/null)
	echo "${_n:-unknown}"
}

# The clock: no RTC, so before NTP every boot starts in 1970. A year before
# 2026 means unset.
taken_stamp() {
	_y=$(date -u +%Y 2>/dev/null)
	case "$_y" in
	[0-9][0-9][0-9][0-9]) [ "$_y" -ge 2026 ] && { date -u +%Y-%m-%dT%H:%M:%SZ; return; } ;;
	esac
	echo unknown
}

# put FILE TEXT: TEXT and a newline, mode 600, built beside FILE, compared,
# renamed over it. Non-zero, with FILE untouched, if any step fails.
put() {
	_t="$1.tmp.$$"
	if ! ( umask 077; printf '%s\n' "$2" > "$_t" ) 2>/dev/null ||
	   ! printf '%s\n' "$2" | cmp -s - "$_t" ||
	   ! chmod 600 "$_t" || ! mv "$_t" "$1"; then
		rm -f "$_t"
		return 1
	fi
}

# write_snap: identity.orig with the current identity.
write_snap() {
	put "$SNAP" "# identity snapshot (identity.sh, docs/SETTINGS.md); restore with identity.sh restore
image=$(image_name)
taken=$(taken_stamp)
$(dump_keys "$KEYS")" || die "could not write $SNAP (config partition full?), no snapshot taken"
}

# The file that counts: the confirmed one when there is one.
pick_ref() {
	if [ -f "$GOOD" ]; then REF=$GOOD confirmed=yes; else REF=$SNAP confirmed=no; fi
}

snap_line() {
	l_=$(get_line "$1" < "$REF")
	if [ -z "$l_" ] && [ "$confirmed" = no ] && in_list "$1" "$LATER_KEYS"; then echo -; else printf '%s\n' "$l_"; fi
}

# validate: the file is ours and whole. Every identity key once (a key of
# LATER_KEYS once or not at all), every setting at most once, a known store,
# no quote, < or newline in an XML value, and a serial.
validate() {
	pick_ref
	[ -f "$REF" ] || die "no snapshot at $REF"
	grep -q '^image=' "$REF" || die "$REF has no image= line, not restoring from it"
	# One awk for all keys: show has a few seconds in the web UI.
	bad=$(awk -v all="$ALL" -v may="$LATER_KEYS $SETTINGS" '
		/^(cs|hs|odi|sw) [^=]*=/ { n[substr($2, 1, index($2, "=") - 1)]++ }
		/^- / { n[$2]++ }
		END {
			c = split(all, k, " ")
			for (i = 1; i <= c; i++)
				if (n[k[i]] != 1 && (n[k[i]] || !index(" " may " ", " " k[i] " "))) {
					print n[k[i]] + 0 " lines for " k[i]
					exit
				}
		}' "$REF")
	[ -z "$bad" ] || die "$REF has $bad, not restoring from it"
	l=$(snap_line GPON_SN)
	case "$l" in
	cs\ ?*|hs\ ?*) ;;
	*) die "$REF holds no GPON_SN, not restoring from it" ;;
	esac
	if grep -E '^(cs|hs) [A-Z0-9_]+=.*[<"]' "$REF" >/dev/null; then
		die "$REF holds a value that cannot be an XML attribute, not restoring from it"
	fi
}

show_value() {  # show_value KEY VALUE
	if in_list "$1" "$SECRETS"; then
		if [ -n "$2" ]; then echo "(hidden)"; else echo "(empty)"; fi
	else
		printf '%s\n' "$2"
	fi
}

cmd_snapshot() {
	if [ -e "$SAFE_FLAG" ]; then
		say "safe-mode boot, no snapshot taken"
		return 0
	fi
	if [ ! -e "$SNAP" ]; then
		check_stores
		take_lock
		if [ ! -e "$SNAP" ]; then
			write_snap
			say "snapshot of the identity written to $SNAP"
		fi
	fi
	cmd_candidate boot
}

# candidate [boot]: note in RAM the settings that are being applied. None on a
# safe-mode boot, none while an identity trial runs (the line then runs values
# no store holds), none from a store that is not whole.
cmd_candidate() {
	[ -e "$SAFE_FLAG" ] && return 0
	if [ -e "$TRIAL" ] || ! ( check_stores ) >/dev/null 2>&1; then
		rm -f "$CAND"
		return 0
	fi
	text=$(dump_keys "$ALL")
	if [ "${1:-}" = boot ]; then
		boot_lines=
		for k in $BOOT_KEYS; do
			boot_lines="$boot_lines$(printf '%s\n' "$text" | key_line "$k")
"
		done
		put "$BOOT_CAND" "$boot_lines" || say "could not write $BOOT_CAND"
	else
		text=$(merge "$text" "$(cat "$BOOT_CAND" 2>/dev/null)")
	fi
	put "$CAND" "$text" || { rm -f "$CAND"; say "could not write $CAND"; }
}

# good: the line has worked with what was noted. Written only when it differs
# from the saved file, so a line that keeps working costs no flash write.
cmd_good() {
	[ -e "$SAFE_FLAG" ] && return 0
	[ -e "$TRIAL" ] && return 0
	[ -f "$CAND" ] || return 0
	text=$(cat "$CAND")
	case $(printf '%s\n' "$text" | get_line GPON_SN) in
	cs\ ?*|hs\ ?*) ;;
	*) die "no GPON_SN in $CAND, nothing saved" ;;
	esac
	# A key that applies with no reload may have changed since the note:
	# take it now and leave the save to the next 10 minutes.
	live=$(dump_keys "$LIVE_KEYS")
	if [ -n "$(diff_keys "$live" "$text")" ]; then
		put "$CAND" "$(merge "$text" "$live")" || say "could not write $CAND"
		return 0
	fi
	[ -f "$GOOD" ] && [ "$(body "$GOOD")" = "$text" ] && return 0
	take_lock
	put "$GOOD" "# last known good line settings (identity.sh, docs/SETTINGS.md); restore with identity.sh restore
image=$(image_name)
saved=$(taken_stamp)
confirmed=yes
$text" || die "could not write $GOOD (config partition full?), nothing saved"
	say "the line works: settings saved to $GOOD"
}

cmd_replace() {
	[ "${1:-}" = --yes ] || die "replace overwrites the snapshot with the current values; run identity.sh replace --yes to do that"
	check_stores
	take_lock
	write_snap
	rm -f "$GOOD" || die "could not remove $GOOD"
	say "snapshot replaced with the current values ($SNAP), not confirmed"
}

stamp_of() { sed -n -e 's/^taken=//p' -e 's/^saved=//p' "$REF" | head -n 1; }

cmd_show() {
	validate
	echo "image=$(sed -n 's/^image=//p' "$REF" | head -n 1)"
	echo "taken=$(stamp_of)"
	cur=$(dump_keys "$KEYS")
	for k in $KEYS; do
		l=$(snap_line "$k")
		now=$(printf '%s\n' "$cur" | get_line "$k")
		if [ "$l" = - ]; then
			if [ "$now" = - ]; then st=same; else st="differs (now in ${now%% *})"; fi
			echo "$k: (absent) $st"
			continue
		fi
		s=${l%% *}; v=${l#* }
		if [ "$now" = - ]; then
			st="differs (now absent)"
		elif [ "${now#* }" = "$v" ]; then
			st=same
		else
			st=differs
		fi
		echo "$k: $(show_value "$k" "$v") [$s] $st"
	done
}

# info: names only, never a value.
cmd_info() {
	validate
	echo "confirmed=$confirmed"
	echo "saved=$(stamp_of)"
	echo "image=$(sed -n 's/^image=//p' "$REF" | head -n 1)"
	saved=
	for k in $SETTINGS; do
		saved="$saved$(body "$REF" | key_line "$k")
"
	done
	echo "differs=$(diff_keys "$saved" "$(dump_keys "$SETTINGS")" | tr '\n' ',' | sed 's/,$//')"
}

# set_xml KEY RAW FILE: KEY set to RAW in FILE, in place, checked like flash
# does (the rewrite run twice and compared). RAW is the text of the store,
# so & is escaped for sed as well as \ and /.
set_xml() {
	e_=$(printf '%s' "$2" | sed 's/[\\/&]/\\&/g')
	sed "s/\(Name=\"$1\" Value=\"\)[^\"]*\"/\1$e_\"/" "$3" > "$3.n" 2>/dev/null &&
		[ -s "$3.n" ] &&
		sed "s/\(Name=\"$1\" Value=\"\)[^\"]*\"/\1$e_\"/" "$3" | cmp -s - "$3.n" &&
		mv "$3.n" "$3"
}

# set_odi KEY VALUE FILE: the first KEY= line replaced, every other line kept;
# a new line goes first for the switch and the line keys, which omcid has to
# find in the first 4095 bytes, and last for the others.
set_odi() {
	top=
	{ [ "$1" = ODI_OWN_LINE ] || in_list "$1" "$LINE_KEYS"; } && top=1
	K_="$1" V_="$2" T_="$top" awk '
		BEGIN { k = ENVIRON["K_"] "="; new = k ENVIRON["V_"] }
		FNR == NR { if (index($0, k) == 1) have = 1; next }
		FNR == 1 && ENVIRON["T_"] != "" && !have { print new }
		!done && index($0, k) == 1 { print new; done = 1; next }
		{ print }
		END { if (!have && (ENVIRON["T_"] == "" || FNR == NR)) print new }' "$3" "$3" > "$3.n" 2>/dev/null &&
		[ -s "$3.n" ] && mv "$3.n" "$3"
}

# del_odi KEY FILE: every KEY= line out.
del_odi() {
	grep -v "^$1=" "$2" > "$2.n"
	[ $? -le 1 ] && mv "$2.n" "$2"
}

cmd_restore() {
	validate
	check_stores
	take_lock
	w="$TMPDIR_/identity.$$"
	mkdir -p "$w" || die "cannot create $w"
	trap 'rm -rf "$w"' EXIT
	cp "$CS" "$w/cs" && cp "$HS" "$w/hs" || die "cannot copy the config store"
	if [ -f "$ODI_CONF" ]; then cp "$ODI_CONF" "$w/odi" || die "cannot copy $ODI_CONF"; else : > "$w/odi"; fi
	sw=
	[ ! -e "$OMCI_IDENTITY_ON" ] || sw=1
	before=$(dump_keys "$ALL")
	skipped=0
	# The own line switch first: it decides where a line key is read, so the
	# values are read again once it is done. Writing one key changes no other.
	cur=
	for k in ODI_OWN_LINE $ALL; do
		l=$(snap_line "$k")
		[ -n "$l" ] || continue
		if [ "$k" != ODI_OWN_LINE ] && [ -z "$cur" ]; then
			cur=$(dump_keys "$ALL" "$w/cs" "$w/hs" "$w/odi" "$sw")
		fi
		now=$(printf '%s\n' "${cur:-$before}" | get_line "$k")
		s=${l%% *} v=${l#* }
		if [ "$k" = omci-identity.on ]; then
			if [ "$l" = - ]; then sw=; else sw=1; fi
			continue
		fi
		if [ "$k" = ODI_OWN_LINE ] && [ "$v" != 1 ]; then
			# The copies apply only while the switch is on.
			for c in $LINE_KEYS; do
				del_odi "$c" "$w/odi" || die "could not rewrite $c, nothing installed"
			done
		fi
		if [ "$l" = - ]; then
			[ "$now" = - ] && continue
			if [ "$confirmed" = yes ] && [ "${now%% *}" = odi ]; then
				del_odi "$k" "$w/odi" || die "could not rewrite $k, nothing installed"
				say "$k: removed, it was not set"
			else
				say "$k: kept, the snapshot holds no value for it"
			fi
			continue
		fi
		if [ "$s" = odi ]; then
			[ "$now" = "$l" ] && continue
			set_odi "$k" "$v" "$w/odi" || die "could not rewrite $k, nothing installed"
		else
			# From the shared store, and back there: an own copy
			# of the key must not hide it.
			if in_list "$k" "$LINE_KEYS"; then
				del_odi "$k" "$w/odi" || die "could not rewrite $k, nothing installed"
			fi
			t=$s
			grep -q "Name=\"$k\" Value=" "$w/$t" || { if [ "$t" = cs ]; then t=hs; else t=cs; fi; }
			if ! grep -q "Name=\"$k\" Value=" "$w/$t"; then
				say "$k: not restored, it is in no store now"
				skipped=1
				continue
			fi
			[ "$now" = "$t $v" ] && continue
			set_xml "$k" "$v" "$w/$t" || die "could not rewrite $k, nothing installed"
		fi
		say "$k: restored to $(show_value "$k" "$v")"
	done
	after=$(dump_keys "$ALL" "$w/cs" "$w/hs" "$w/odi" "$sw")
	# Install what changed, each beside its target and renamed over it.
	written=0
	for s in cs hs odi; do
		case "$s" in cs) t=$CS ;; hs) t=$HS ;; odi) t=$ODI_CONF ;; esac
		if [ -f "$t" ]; then cmp -s "$w/$s" "$t" && continue; else [ -s "$w/$s" ] || continue; fi
		n="$t.new.$$"
		if ! cp "$w/$s" "$n" || ! cmp -s "$w/$s" "$n" || ! mv "$n" "$t"; then
			rm -f "$n"
			die "could not install $t; run identity.sh restore again"
		fi
		written=1
	done
	if [ -n "$sw" ] && [ ! -e "$OMCI_IDENTITY_ON" ]; then
		: > "$OMCI_IDENTITY_ON" || die "could not create $OMCI_IDENTITY_ON; run identity.sh restore again"
		written=1
		say "omci-identity.on: switched on"
	elif [ -z "$sw" ] && [ -e "$OMCI_IDENTITY_ON" ]; then
		rm -f "$OMCI_IDENTITY_ON" || die "could not remove $OMCI_IDENTITY_ON; run identity.sh restore again"
		written=1
		say "omci-identity.on: switched off"
	fi
	if [ "$written" = 0 ]; then
		say "nothing to restore, the stores hold the snapshot values"
		[ "$skipped" = 0 ] || exit 1
		return 0
	fi
	# Read back.
	[ "$(dump_keys "$ALL")" = "$after" ] || die "the stores did not read back as restored; run identity.sh restore again"
	omci=0 vlan=0 mac=0 tpid=0 laser=0 model=0 stock=0
	for k in $(diff_keys "$before" "$after"); do
		in_list "$k" "$OMCI_KEYS" && omci=1
		in_list "$k" "$VLAN_KEYS" && vlan=1
		in_list "$k" "$OMCI_SWITCHED" && model=1
		in_list "$k" "$STOCK_ONLY" && stock=1
		[ "$k" = ELAN_MAC_ADDR ] && mac=1
		[ "$k" = SVLAN_TPID_8100 ] && tpid=1
		[ "$k" = ODI_LASER_UNVERIFIED ] && laser=1
	done
	if [ "$omci" = 1 ]; then
		say "next: apply.sh omci (re-registers with the OLT: interrupts internet)"
	elif [ "$vlan" = 1 ]; then
		say "next: apply.sh omci (VLAN handling only, the ONU stays registered)"
	fi
	[ "$model" = 1 ] && [ -z "$sw" ] && say "GPON_ONU_MODEL, ONU_HW_VERSION and ONU_VENDOR_ID reach the OLT only while $OMCI_IDENTITY_ON exists"
	[ "$mac" = 1 ] && say "next: reboot, ELAN_MAC_ADDR takes effect at boot"
	[ "$tpid" = 1 ] && say "next: reboot, SVLAN_TPID_8100 takes effect at boot"
	[ "$laser" = 1 ] && say "next: reboot, ODI_LASER_UNVERIFIED takes effect at boot"
	[ "$stock" = 1 ] && say "MAC_KEY, PON_VENDOR_ID and GPON_PLOAM_FORMAT are read by the stock firmware only"
	[ "$skipped" = 0 ] || exit 1
	return 0
}

case "${1:-}" in
snapshot)  cmd_snapshot ;;
candidate) cmd_candidate ;;
good)      cmd_good ;;
replace)   shift; cmd_replace "$@" ;;
show)      cmd_show ;;
info)      cmd_info ;;
restore)   cmd_restore ;;
*)         echo "usage: identity.sh show|info|restore|replace --yes|snapshot|candidate|good" >&2; exit 2 ;;
esac

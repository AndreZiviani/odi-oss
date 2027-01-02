#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# /etc/scripts/identity.sh, the one-time identity snapshot and its restore.
# Runs on the HOST against sample stores, like test/flash_test.sh; with
# SH=busybox it runs the script under busybox ash instead of the host sh.
# The values are made up: no identity of a real stick belongs in the tree.
set -u
cd "$(dirname "$0")/.." || exit 1
# shellcheck source=test/host-flock.sh
. test/host-flock.sh
SH=${SH:-sh}
I=${I:-rootfs/skeleton/etc/scripts/identity.sh}
F=rootfs/skeleton/etc/scripts/flash
T=$(mktemp -d) || exit 1
trap 'rm -rf "$T"' EXIT

pass=0; fail=0
t() {
	if [ "$2" = "$3" ]; then echo "ok    $1"; pass=$((pass + 1))
	else echo "FAIL  $1"; echo "        want [$2]"; echo "        got  [$3]"; fail=$((fail + 1)); fi
}

fresh() {
	rm -rf "$T/c" "$T/tmp"
	mkdir -p "$T/c" "$T/tmp"
	cat > "$T/c/cs.xml" <<'XML'
<Config Name="ROOT">
	<Dir Name="MIB_TABLE">
		<Value Name="LOID" Value="line-7"/>
		<Value Name="LOID_PASSWD" Value="a&amp;b"/>
		<Value Name="LOID_OLD" Value=""/>
		<Value Name="GPON_PLOAM_PASSWD" Value="0x31323334"/>
		<Value Name="LAN_IP_ADDR" Value="192.168.1.1"/>
	</Dir>
</Config>
XML
	cat > "$T/c/hs.xml" <<'XML'
<Config Name="ROOT">
	<Dir Name="HW_MIB_TABLE">
		<Value Name="GPON_SN" Value="TEST00000001"/>
		<Value Name="ELAN_MAC_ADDR" Value="020000000001"/>
		<Value Name="ELAN_MAC_ADDR2" Value="020000000002"/>
		<Value Name="GPON_ONU_MODEL" Value="MODEL-A"/>
		<Value Name="LOID_PASSWD_OLD" Value="old/pw\x"/>
		<Value Name="MAC_KEY" Value="00112233"/>
		<Value Name="PON_VENDOR_ID" Value="TEST"/>
	</Dir>
</Config>
XML
	printf 'NTP_SERVER=pool.example\nONU_HW_VERSION=HW1\n' > "$T/c/odi.conf"
	echo "image=odi-oss-test" > "$T/build"
}
export CS="$T/c/cs.xml" HS="$T/c/hs.xml" ODI_CONF="$T/c/odi.conf" SNAP="$T/c/identity.orig" \
	TMPDIR_="$T/tmp" SAFE_FLAG="$T/safe-mode" BUILD="$T/build" OMCI_IDENTITY_ON="$T/omci-identity.on" \
	GOOD="$T/c/identity.good" CAND="$T/c/identity.candidate" BOOT_CAND="$T/c/identity.boot" \
	TRIAL="$T/identity-trial.conf"
id() { $SH "$I" "$@"; }
# sed -i and stat -c are GNU: BSD sed wants a suffix argument and BSD stat
# has no -c, so make test-host on macOS failed here. These work on both.
sedi() { sed "$1" "$2" > "$2.sedi" && mv "$2.sedi" "$2"; }
mode_of() { ls -l "$1" | cut -c1-10; }
fl() { $SH "$F" "$@"; }
get() { fl get "$1" 2>/dev/null; }

# ---- snapshot
fresh
out=$(id snapshot 2>&1); rc=$?
t "snapshot succeeds"                       "0" "$rc"
t "and says where it wrote"                 "1" "$(printf '%s\n' "$out" | grep -c 'written to')"
t "the file is mode 600"                    "-rw-------" "$(mode_of "$SNAP")"
t "it names the image that took it"         "image=odi-oss-test" "$(grep '^image=' "$SNAP")"
t "an HS key with its store"                "hs GPON_SN=TEST00000001" "$(grep ' GPON_SN=' "$SNAP")"
t "a CS key, raw XML text kept"             "cs LOID_PASSWD=a&amp;b" "$(grep ' LOID_PASSWD=' "$SNAP")"
t "an empty key is recorded empty"          "cs LOID_OLD=" "$(grep ' LOID_OLD=' "$SNAP")"
t "an odi-only key from odi.conf"           "odi ONU_HW_VERSION=HW1" "$(grep ' ONU_HW_VERSION=' "$SNAP")"
t "a key in no store is recorded absent"    "- GPON_PLOAM_FORMAT" "$(grep 'GPON_PLOAM_FORMAT' "$SNAP")"
t "ELAN_MAC_ADDR2 does not match the MAC"   "hs ELAN_MAC_ADDR=020000000001" "$(grep ' ELAN_MAC_ADDR=' "$SNAP")"
t "thirteen key lines"                      "13" "$(grep -c -E '^(cs|hs|odi|-) ' "$SNAP")"
t "no temp file left"                       "0" "$(find "$T/c" -name '*.tmp.*' | wc -l | tr -d ' ')"

# Never overwritten by a later boot.
fl set GPON_SN TEST00000002 >/dev/null
before=$(cat "$SNAP")
out=$(id snapshot 2>&1); rc=$?
t "a second snapshot is a quiet no-op"      "0:" "$rc:$out"
t "and leaves the first one as it was"      "$before" "$(cat "$SNAP")"

# Guards.
fresh
touch "$SAFE_FLAG"
out=$(id snapshot 2>&1)
t "a safe-mode boot takes none"             "0" "$([ -e "$SNAP" ] && echo 1 || echo 0)"
t "and says so"                             "1" "$(printf '%s\n' "$out" | grep -c 'safe-mode boot')"
rm -f "$SAFE_FLAG"
fresh; rm "$T/c/hs.xml"
t "a missing store takes none, exit 1"      "1:0" "$(id snapshot >/dev/null 2>&1; echo $?):$([ -e "$SNAP" ] && echo 1 || echo 0)"
fresh; head -n 3 "$T/c/hs.xml" > "$T/c/h"; mv "$T/c/h" "$T/c/hs.xml"
t "a cut-off store takes none"              "1:0" "$(id snapshot >/dev/null 2>&1; echo $?):$([ -e "$SNAP" ] && echo 1 || echo 0)"
fresh; sedi 's/Value="TEST00000001"/Value=""/' "$T/c/hs.xml"
t "a store with no serial takes none"       "1:0" "$(id snapshot >/dev/null 2>&1; echo $?):$([ -e "$SNAP" ] && echo 1 || echo 0)"
fresh
t "a held writer lock fails, nothing written" "1:0" \
	"$(exec 9>>"$T/tmp/flash-writer.lock"; flock -n 9; LOCK_S=1 id snapshot >/dev/null 2>&1; echo "$?:$([ -e "$SNAP" ] && echo 1 || echo 0)")"

# ---- a run killed with SIGKILL leaves copies of the store behind; the next
# run that takes the writer lock removes them. The mv stub kills the script
# between its copy and its rename.
mkdir -p "$T/kill"
printf '#!/bin/sh\nkill -9 "$PPID"\n' > "$T/kill/mv"
chmod +x "$T/kill/mv"
left() { find "$T/c" "$T/tmp" -name '*.tmp.*' -o -name '*.new.*' -o -name 'identity.[0-9]*' | wc -l | tr -d ' '; }
fresh; id snapshot >/dev/null
sedi 's/"LOID" Value="[^"]*"/"LOID" Value="other"/' "$CS"
( PATH="$T/kill:$PATH" id restore ) >/dev/null 2>&1
t "a killed restore leaves its copies"       "yes" "$([ "$(left)" -gt 0 ] && echo yes || echo no)"
id restore >/dev/null 2>&1
t "and the next restore removes them"        "0" "$(left)"
rm -f "$SNAP"
( PATH="$T/kill:$PATH" id snapshot ) >/dev/null 2>&1
t "a killed snapshot leaves its copy"        "1" "$(left)"
id snapshot >/dev/null 2>&1
t "and the next snapshot removes it"         "0" "$(left)"

# ---- restore
fresh
id snapshot >/dev/null
cp "$CS" "$T/cs.orig"; cp "$HS" "$T/hs.orig"; cp "$ODI_CONF" "$T/odi.orig"
fl set GPON_SN TEST00000099 >/dev/null
fl set ELAN_MAC_ADDR 02000000ffff >/dev/null
fl set GPON_PLOAM_PASSWD 0x39393939 >/dev/null
fl set ONU_HW_VERSION "" >/dev/null      # an odi key cleared: its line is gone
fl default cs >/dev/null 2>&1 || true    # no defaults file here: nothing changes
sedi 's/Value="line-7"/Value=""/' "$CS"   # what flash default cs does to LOID
fl set NTP_SERVER other.example >/dev/null
out=$(id show 2>&1)
t "show marks a changed key"                "GPON_SN: TEST00000001 [hs] differs" "$(printf '%s\n' "$out" | grep '^GPON_SN:')"
t "show hides a secret"                     "GPON_PLOAM_PASSWD: (hidden) [cs] differs" "$(printf '%s\n' "$out" | grep '^GPON_PLOAM_PASSWD:')"
t "show never prints a secret value"        "0" "$(printf '%s\n' "$out" | grep -c -e 0x31323334 -e 'a&amp;b' -e 00112233)"
t "show reports a cleared odi key"          "ONU_HW_VERSION: HW1 [odi] differs (now absent)" "$(printf '%s\n' "$out" | grep '^ONU_HW_VERSION:')"
out=$(id restore 2>&1); rc=$?
t "restore succeeds"                        "0" "$rc"
t "the serial is back"                      "GPON_SN=TEST00000001" "$(get GPON_SN)"
t "the MAC is back"                         "ELAN_MAC_ADDR=020000000001" "$(get ELAN_MAC_ADDR)"
t "the PLOAM password is back"              "GPON_PLOAM_PASSWD=0x31323334" "$(get GPON_PLOAM_PASSWD)"
t "the LOID a reset emptied is back"        "LOID=line-7" "$(get LOID)"
t "the cleared odi key is back"             "ONU_HW_VERSION=HW1" "$(get ONU_HW_VERSION)"
t "CS is byte for byte the original"        "same" "$(cmp -s "$CS" "$T/cs.orig" && echo same || echo differs)"
t "HS is byte for byte the original"        "same" "$(cmp -s "$HS" "$T/hs.orig" && echo same || echo differs)"
t "an odi key outside the list is kept"     "NTP_SERVER=other.example" "$(get NTP_SERVER)"
t "restore says apply.sh omci is next"      "1" "$(printf '%s\n' "$out" | grep -c 'next: apply.sh omci')"
t "and that the MAC needs a reboot"         "1" "$(printf '%s\n' "$out" | grep -c 'next: reboot')"
t "and that the model needs the switch"     "1" "$(printf '%s\n' "$out" | grep -c 'omci-identity.on exists')"
t "restore never prints a secret value"     "0" "$(printf '%s\n' "$out" | grep -c -e 0x31323334 -e 'a&amp;b')"
t "no work directory left"                  "0" "$(find "$T/tmp" -mindepth 1 -name 'identity.*' | wc -l | tr -d ' ')"
out=$(id restore 2>&1); rc=$?
t "a second restore has nothing to do"      "0:identity: nothing to restore, the stores hold the snapshot values" "$rc:$out"

# Raw values with & \ / round-trip through the sed replacement.
fl set LOID_PASSWD plain >/dev/null
fl set LOID_PASSWD_OLD plain >/dev/null
id restore >/dev/null 2>&1
t "an escaped & is restored as stored"      'a&amp;b' "$(sed -n 's/.*"LOID_PASSWD" Value="\([^"]*\)".*/\1/p' "$CS")"
t "a backslash and a slash too"             'old/pw\x' "$(sed -n 's/.*"LOID_PASSWD_OLD" Value="\([^"]*\)".*/\1/p' "$HS")"

# A key the snapshot has that is in no store now is reported, not invented.
fresh
id snapshot >/dev/null
sedi '/"MAC_KEY"/d' "$HS"
out=$(id restore 2>&1); rc=$?
t "a key gone from every store fails restore" "1" "$rc"
t "and is named"                            "1" "$(printf '%s\n' "$out" | grep -c 'MAC_KEY: not restored')"

# A broken snapshot is refused before anything is written.
fresh
id snapshot >/dev/null
fl set GPON_SN TEST00000099 >/dev/null
cp "$HS" "$T/hs.before"
sedi '/ LOID=/d' "$SNAP"
t "a snapshot missing a key is refused"     "1" "$(id restore >/dev/null 2>&1; echo $?)"
t "and nothing is written"                  "same" "$(cmp -s "$HS" "$T/hs.before" && echo same || echo differs)"
fresh
id snapshot >/dev/null
printf 'cs LOID=x\n' >> "$SNAP"
t "a key twice is refused"                  "1" "$(id restore >/dev/null 2>&1; echo $?)"
fresh
id snapshot >/dev/null
sedi 's/^cs LOID=.*/cs LOID=a"b/' "$SNAP"
t "a quote in a value is refused"           "1" "$(id restore >/dev/null 2>&1; echo $?)"
# A snapshot taken by an image before ONU_VENDOR_ID has no line for it: it
# is read, the key shows as absent, and restore keeps the current value.
fresh
id snapshot >/dev/null
sedi '/ONU_VENDOR_ID/d' "$SNAP"
out=$(id show 2>&1); rc=$?
t "an older snapshot is read"               "0" "$rc"
t "its missing later key shows absent"      "ONU_VENDOR_ID: (absent) same" "$(printf '%s\n' "$out" | grep '^ONU_VENDOR_ID:')"
fl set ONU_VENDOR_ID HWTC >/dev/null
fl set GPON_SN TEST00000099 >/dev/null
out=$(id show 2>&1)
t "and differs once it is set"              "ONU_VENDOR_ID: (absent) differs (now in odi)" "$(printf '%s\n' "$out" | grep '^ONU_VENDOR_ID:')"
out=$(id restore 2>&1); rc=$?
t "restore from it succeeds"                "0" "$rc"
t "and puts the serial back"                "GPON_SN=TEST00000001" "$(get GPON_SN)"
t "and keeps the later key as it is"        "ONU_VENDOR_ID=HWTC" "$(get ONU_VENDOR_ID)"
t "and says it kept it"                     "1" "$(printf '%s\n' "$out" | grep -c 'ONU_VENDOR_ID: kept')"
fresh
id snapshot >/dev/null
printf 'odi ONU_VENDOR_ID=HWTC\n' >> "$SNAP"
t "a later key twice is still refused"      "1" "$(id restore >/dev/null 2>&1; echo $?)"
fresh
t "no snapshot: show fails"                 "1" "$(id show >/dev/null 2>&1; echo $?)"

# replace needs --yes.
fresh
id snapshot >/dev/null
fl set GPON_SN TEST00000099 >/dev/null
t "replace without --yes is refused"        "1:hs GPON_SN=TEST00000001" "$(id replace >/dev/null 2>&1; echo "$?:$(grep ' GPON_SN=' "$SNAP")")"
t "replace --yes takes the current values"  "0:hs GPON_SN=TEST00000099" "$(id replace --yes >/dev/null 2>&1; echo "$?:$(grep ' GPON_SN=' "$SNAP")")"
t "a bad verb is a usage error"             "2" "$(id nope >/dev/null 2>&1; echo $?)"

# ---- the last known good settings: candidate, good, info
line_keys() {   # line settings of a working line in the stock store
	sedi 's|</Dir>|\t<Value Name="OMCC_VER" Value="128"/>\n\t\t<Value Name="VLAN_CFG_TYPE" Value="1"/>\n\t\t<Value Name="VLAN_MANU_MODE" Value="1"/>\n\t\t<Value Name="VLAN_MANU_TAG_VID" Value="100"/>\n\t\t<Value Name="VLAN_MANU_TAG_PRI" Value="0"/>\n\t</Dir>|' "$CS"
}
fresh; line_keys
id snapshot >/dev/null
rm -f "$CAND" "$GOOD"
t "good with no note saves nothing"          "0:0" "$(id good >/dev/null 2>&1; echo "$?:$([ -e "$GOOD" ] && echo 1 || echo 0)")"
id candidate
t "candidate is mode 600"                    "-rw-------" "$(mode_of "$CAND")"
t "candidate writes no file on flash"        "0" "$([ -e "$GOOD" ] && echo 1 || echo 0)"
t "unconfirmed until the line has worked"    "confirmed=no" "$(id info | grep '^confirmed=')"
# A key edited and not applied is not what the line worked with.
fl set VLAN_MANU_TAG_VID 200 >/dev/null
out=$(id good 2>&1); rc=$?
t "good saves"                               "0:1" "$rc:$([ -e "$GOOD" ] && echo 1 || echo 0)"
t "the good file is mode 600"                "-rw-------" "$(mode_of "$GOOD")"
t "with what was applied, not what is stored" "cs VLAN_MANU_TAG_VID=100" "$(grep ' VLAN_MANU_TAG_VID=' "$GOOD")"
t "and says confirmed"                       "confirmed=yes" "$(grep '^confirmed=' "$GOOD")"
t "and the image"                            "image=odi-oss-test" "$(grep '^image=' "$GOOD")"
t "identity.orig is left as it was"          "0" "$(grep -c -e VLAN -e confirmed= "$SNAP")"
out=$(id info 2>&1)
t "info: confirmed"                          "confirmed=yes" "$(printf '%s\n' "$out" | grep '^confirmed=')"
t "info: names what differs"                 "differs=VLAN_MANU_TAG_VID" "$(printf '%s\n' "$out" | grep '^differs=')"
t "info: four lines"                         "4" "$(printf '%s\n' "$out" | wc -l | tr -d ' ')"
t "show keeps its 15 lines"                  "15" "$(id show | wc -l | tr -d ' ')"
t "show takes the time of the good file"     "taken=$(sed -n 's/^saved=//p' "$GOOD")" "$(id show | grep '^taken=')"
# One write per real change.
sedi 's/^saved=.*/saved=MARK/' "$GOOD"
id good >/dev/null 2>&1
t "the same settings are not written again"  "saved=MARK" "$(grep '^saved=' "$GOOD")"
id candidate
id good >/dev/null 2>&1
t "a changed, applied setting is"            "cs VLAN_MANU_TAG_VID=200:0" "$(grep ' VLAN_MANU_TAG_VID=' "$GOOD"):$(grep -c MARK "$GOOD")"
# A key that applies with no reload is not saved until it held for one more window.
fl set OMCI_UNI_LOCK 1 >/dev/null
id good >/dev/null 2>&1
t "a live key just changed waits"            "- OMCI_UNI_LOCK" "$(grep ' OMCI_UNI_LOCK' "$GOOD")"
id good >/dev/null 2>&1
t "and is saved the next time"               "odi OMCI_UNI_LOCK=1" "$(grep ' OMCI_UNI_LOCK' "$GOOD")"

# Boot keys keep the value of the boot.
fresh; line_keys
id snapshot >/dev/null
fl set ELAN_MAC_ADDR 02000000ffff >/dev/null
id candidate; id good >/dev/null 2>&1
t "a boot key saves the value of the boot"   "hs ELAN_MAC_ADDR=020000000001" "$(grep ' ELAN_MAC_ADDR=' "$GOOD")"

# A value that holds the text of another key is not that key.
fresh; line_keys
fl set LOID 'a ELAN_MAC_ADDR=b' >/dev/null
id snapshot >/dev/null
fl set LOID newuser >/dev/null
id candidate; id good >/dev/null 2>&1
t "a value naming a boot key is not kept from the boot" "1" "$(grep -c '^[a-z]* LOID=newuser$' "$GOOD")"

# No save on safe mode, during an identity trial, or from a broken store.
fresh; line_keys
id snapshot >/dev/null; id candidate
touch "$SAFE_FLAG"; id good >/dev/null 2>&1
t "safe mode saves nothing"                  "0" "$([ -e "$GOOD" ] && echo 1 || echo 0)"
rm -f "$SAFE_FLAG"; : > "$TRIAL"; id good >/dev/null 2>&1
t "a running trial saves nothing"            "0" "$([ -e "$GOOD" ] && echo 1 || echo 0)"
id candidate
t "and drops the note"                       "0" "$([ -e "$CAND" ] && echo 1 || echo 0)"
rm -f "$TRIAL"; id candidate; rm "$HS"; id candidate
t "a missing store drops the note"           "0" "$([ -e "$CAND" ] && echo 1 || echo 0)"

# Restore from the good file: the switch first, each value to its store.
fresh; line_keys
printf 'ODI_OWN_LINE=1\nOMCC_VER=176\nVLAN_MANU_TAG_VID=300\n' >> "$ODI_CONF"
: > "$OMCI_IDENTITY_ON"
id snapshot >/dev/null; id candidate; id good >/dev/null 2>&1
t "a line key is taken from odi.conf"        "odi VLAN_MANU_TAG_VID=300" "$(grep ' VLAN_MANU_TAG_VID=' "$GOOD")"
t "the switch file is recorded"              "sw omci-identity.on=1" "$(grep ' omci-identity.on' "$GOOD")"
cp "$CS" "$T/cs.orig"
fl set ODI_OWN_LINE 0 >/dev/null
fl set VLAN_MANU_TAG_VID 999 >/dev/null
fl set VLAN_EAPOL_UNTAGGED 1 >/dev/null
rm -f "$OMCI_IDENTITY_ON"
out=$(id restore 2>&1); rc=$?
t "restore from the good file"               "0" "$rc"
t "the own line switch is back"              "ODI_OWN_LINE=1" "$(grep '^ODI_OWN_LINE=' "$ODI_CONF")"
t "the own copy is back"                     "VLAN_MANU_TAG_VID=300" "$(get VLAN_MANU_TAG_VID)"
t "the shared store got no value of ours"    "0" "$(grep -c -e 'Value="300"' -e 'Value="176"' "$CS")"
t "a shared value read from cs goes to cs"   "1" "$(grep -c 'VLAN_MANU_TAG_VID" Value="999"' "$CS")"
t "a key that was not set is removed"        "0" "$(grep -c '^VLAN_EAPOL_UNTAGGED=' "$ODI_CONF")"
t "the identity switch is back"              "1" "$([ -e "$OMCI_IDENTITY_ON" ] && echo 1 || echo 0)"
t "restore says what to apply"               "1" "$(printf '%s\n' "$out" | grep -c 'next: apply.sh omci')"

# VLAN keys alone need no re-registration.
fresh; line_keys
id snapshot >/dev/null; id candidate; id good >/dev/null 2>&1
fl set VLAN_MANU_TAG_VID 200 >/dev/null
out=$(id restore 2>&1)
t "a VLAN key alone: the ONU stays registered" "1:1" \
	"$(get VLAN_MANU_TAG_VID | grep -c '=100$'):$(printf '%s\n' "$out" | grep -c 'stays registered')"

# A file without a setting (an earlier image) keeps the current value.
sedi '/ OMCC_VER=/d' "$GOOD"
fl set OMCC_VER 176 >/dev/null
out=$(id restore 2>&1); rc=$?
t "a setting the file does not know is kept" "0:OMCC_VER=176" "$rc:$(get OMCC_VER)"
printf 'cs OMCC_VER=128\ncs OMCC_VER=129\n' >> "$GOOD"
t "a setting twice is refused"               "1" "$(id restore >/dev/null 2>&1; echo $?)"

# A secret setting is never printed.
fresh; line_keys
printf 'OMCI_FIXED_ME=256:0:1:SECRETBYTES\n' >> "$ODI_CONF"
id snapshot >/dev/null; id candidate
out=$( { id good; fl set OMCI_FIXED_ME "" ; id info; id show; id restore; } 2>&1 )
t "no output carries it"                     "0" "$(printf '%s\n' "$out" | grep -c SECRETBYTES)"

# replace --yes: the current values, not confirmed.
fresh; line_keys
id snapshot >/dev/null; id candidate; id good >/dev/null 2>&1
fl set GPON_SN TEST00000099 >/dev/null
id replace --yes >/dev/null 2>&1
t "replace drops the confirmed file"         "0:confirmed=no" "$([ -e "$GOOD" ] && echo 1 || echo 0):$(id info | grep '^confirmed=')"

# A value with spaces and equals signs comes back whole.
fresh; line_keys
caps="queues=64 schedulers=2 gem=32 connectivity=0x7d qos=0x18"
fl set OMCI_ONU2G_CAPS "$caps" >/dev/null
id snapshot >/dev/null; id candidate; id good >/dev/null 2>&1
fl set OMCI_ONU2G_CAPS "queues=1" >/dev/null
id restore >/dev/null 2>&1
t "the capability numbers come back whole"   "OMCI_ONU2G_CAPS=$caps" "$(get OMCI_ONU2G_CAPS)"

# Every odi-only OMCI key of the flash tool belongs to the saved settings, so a
# new key cannot be forgotten here. Left out on purpose: what the OLT may ask
# of the stick (download, reboot) and the phone line report.
list_of() { sed -n "s/^$1=\"\(.*\)\"$/\1/p" "$2"; }
missing=
for k in $(list_of ODI_KEYS "$F"); do
	case $k in
	OMCI_ACCEPT_REBOOT|OMCI_VOIP_LINE_REPORT) continue ;;
	OMCI_*) ;;
	*) continue ;;
	esac
	for l in SETTINGS ODI_ONLY; do
		case " $(list_of "$l" "$I" | sed "s/\$LIVE_KEYS/$(list_of LIVE_KEYS "$I")/") " in
		*" $k "*) ;;
		*) missing="$missing $l:$k" ;;
		esac
	done
done
t "every odi-only OMCI key is saved"         "" "$missing"

echo "identity: $pass passed, $fail failed"
[ "$fail" = 0 ]

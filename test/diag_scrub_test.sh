#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# The scrub of rootfs/skeleton/etc/scripts/diag-bundle.sh and its prefilter
# (#641): only the lines that hold a rule value are run through sed, and a
# file with none is not read by sed at all.
#
# What is checked, with every device command a stub:
#   - the bundle is byte for byte the one the scrub made when every file was
#     run through sed (GREP_MODE=fail: the line search fails, so the script
#     falls back to the whole file),
#     for secrets of every kind in the rules: a long value, a short value
#     that is scrubbed as a whole token, the same in hex and spaced hex, the
#     serial and the MACs in each spelling, a value that is in one file only
#     and a decoy that holds a rule value as a piece of a longer word;
#   - the prefilter does skip: sed is not given a file with no value in it,
#     and is given only the lines that have one of a file that has some;
#   - no value is left in the bundle, and the check that says so does fail
#     when the search says "no match" for every file, so the test cannot
#     pass by accident;
#   - a file whose last line has no newline, and a file in which every line
#     holds a value, come out as the whole-file scrub makes them.
set -u
cd "$(dirname "$0")/.." || exit 1
B=$PWD/rootfs/skeleton/etc/scripts/diag-bundle.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0 fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; [ -n "${2:-}" ] && printf '%s\n' "$2" | sed 's/^/        /'; fail=$((fail + 1)); }

SN=ABCD12345678
PW=Ploam-Pw-4711
PSK=wifi-psk-only-here
SHORT=user
MAC=0a1b2c3d4eff
# Values with a backslash: a long one and a short one (a whole token).
BSL='ba\ck.slash12'
BSS='x\y'

mkdir -p "$T/bin" "$T/cfg" "$T/log" "$T/proc"
for c in i2cdump i2cget i2cset nv wget; do
	printf '#!/bin/sh\nexit 1\n' > "$T/bin/$c"
done
printf '#!/bin/sh\nexit 1\n' > "$T/bin/diag"
printf '#!/bin/sh\necho "[ 1.0] a clean kernel line"\n' > "$T/bin/dmesg"
printf '#!/bin/sh\necho "a clean syslog line"\n' > "$T/bin/logread"
printf '#!/bin/sh\necho "Tue Dec 15 12:00:00 UTC 2026"\n' > "$T/bin/date"
printf '#!/bin/sh\necho " 12:00:00 up 1 day"\n' > "$T/bin/uptime"
cat > "$T/bin/omcli" <<EOF
#!/bin/sh
case "\$1" in
state) printf 'serial     : %s\nonu state  : O5\n' "$SN" ;;
frames) printf 'frames, nothing to hide\n' > "\$3" ;;
voip) [ "\$2" = --secrets-list ] || echo voip ;;
*) echo "\$1" ;;
esac
EOF
# sed logs the file it is given with a script (-f), the scrub, and the number
# of lines it reads from it. SED_LOG is set for a run that wants the list.
real_sed=$(command -v sed)
cat > "$T/bin/sed" <<STUB
#!/bin/sh
# SED_FAIL_ON makes sed fail on a file whose path contains it.
case "\${SED_FAIL_ON:-}" in ?*) for a; do case "\$a" in *"\$SED_FAIL_ON"*) echo "sed: injected failure" >&2; exit 1 ;; esac; done ;; esac
# SED_BREAK makes the sed that escapes the token values for the search fail.
case "\$1" in *'+?'*) [ -z "\${SED_BREAK:-}" ] || exit 1 ;; esac
if [ "\$1" = -f ] && [ -n "\${SED_LOG:-}" ]; then
	printf '%s %s\n' "\$3" "\$(wc -l < "\$3" | tr -d ' ')" >> "\$SED_LOG"
fi
exec "$real_sed" "\$@"
STUB
# grep as the scrub asks for the lines with a value (grep -n -F -f LIST FILE,
# and -E for the token values) answers by GREP_MODE: fail = status 2, so the
# whole file goes through sed, the scrub as it was before the prefilter;
# none = "no match" for every file, a search that skips what it should not.
# Every other grep is the real one.
real_grep=$(command -v grep)
cat > "$T/bin/grep" <<STUB
#!/bin/sh
case "\$1 \$2 \$3" in "-n -F -f" | "-n -E -f")
	case "\${GREP_MODE:-}" in
	none) exit 1 ;;
	fail) exit 2 ;;
	short) # busybox grep on a full /tmp: the first lines written, exit 0
		"$real_grep" "\$@" | head -n 1
		exit 0 ;;
	esac ;;
esac
exec "$real_grep" "\$@"
STUB
# sort as a full /tmp leaves it: busybox sort exits 0 with an empty file when a
# small output cannot be written. SORT_EMPTY makes the sort of the rules by
# length (sort -t) do that.
real_sort=$(command -v sort)
cat > "$T/bin/sort" <<STUB
#!/bin/sh
[ "\$1" = -t ] && [ -n "\${SORT_EMPTY:-}" ] && exit 0
exec "$real_sort" "\$@"
STUB
chmod +x "$T/bin/"*

# The config store: a long secret, a short one (a whole-token scrub), a
# secret that only one log holds, the serial, the MACs, a short LOID.
# Two short values with characters that mean something in a regular
# expression, scrubbed as whole tokens: the search for them must take them
# as text.
printf 'GPON_SN=%s\nGPON_PLOAM_PASSWD=%s\nUSER_PASSWORD=%s\nWIFI_PSK=%s\nELAN_MAC_ADDR=%s\nLOID=lo-4242\nWAN_KEY=a.b\nAPI_TOKEN=x+(y\nAPI_SECRET=%s\nPIN_KEY=%s\n' \
	"$SN" "$PW" "$SHORT" "$PSK" "$MAC" "$BSL" "$BSS" > "$T/cfg/odi.conf"
hex() { printf '%s' "$1" | od -An -v -tx1 | tr -d ' \n'; }
spaced() { printf '%s' "$1" | sed 's/../& /g; s/ $//'; }
PWHEX=$(hex "$PW")
{
	i=0
	while [ "$i" -lt 1500 ]; do
		i=$((i + 1))
		echo "omcid: event=tick n=$i state=O5 rx=-22.9 class=277 userland_ok"
	done
	echo "login with $PW failed"
	echo "serial $SN and abcd12345678 and ${SN#????}"
	echo "user=user, userland_ok, a user. (user)"
} > "$T/log/messages"
# No value in it: only lookalikes that are not a rule value.
i=0
while [ "$i" -lt 800 ]; do
	i=$((i + 1))
	echo "omcid: event=tick n=$i state=O5 rx=-22.9 class=277 a1b2c3 ABCD1234 Ploam-Pw wifi-psk"
done > "$T/log/clean.log"
# The secret that is in this one file only, and nowhere else in the bundle.
printf 'a line\nwifi key %s here\nanother line\n' "$PSK" > "$T/log/only-psk.log"
# Hex and spaced hex of a secret, the serial in the spellings a log prints
# the MAC in, and a file that does not end in a newline.
{
	echo "dump $PWHEX end"
	echo "dump $(printf '%s' "$PWHEX" | tr a-f A-F) end"
	echo "dump $(spaced "$PWHEX") end"
	echo "mac 0a:1b:2c:3d:4e:ff 0A-1B-2C-3D-4E-FF 0a1b.2c3d.4eff 0A1B2C3D4EFF"
	printf 'tail without newline %s' "$SN"
} > "$T/log/hex.log"
# A decoy: the short value only inside longer words, which a whole-token
# rule leaves alone, though the file holds the value as a substring.
printf 'userland_ok\nusername users superuser\naXb xxy x+y (y) a.bc\n' > "$T/log/decoy.log"
printf 'key a.b end\ntok x+(y end\n(x+(y)\n' > "$T/log/regex.log"
printf 'a line with nothing in it\n' > "$T/log/empty-of-secrets.log"
printf 'tok %s end\npin %s end\n(%s) x%sy\n' "$BSL" "$BSS" "$BSS" "$BSS" > "$T/log/backslash.log"
: > "$T/log/zero.log"

run_bundle() { # OUT [env...]
	out=$1
	shift
	env "$@" CONFIG_DIR="$T/cfg" LOG_DIR="$T/log" GPON_PROC_DIR="$T/nogpon" PROC_DIR="$T/proc" \
		PATH="$T/bin:$PATH" METRICS_TIMEOUT_S=1 STEP_TIMEOUT_S=2 timeout 120 sh "$B" "$out" > "$T/run.out" 2>&1
}
# extract TAR DIR: the bundle unpacked, with the lines that differ between
# two runs of the same input (the clock, a PID, a temporary name) set to a
# fixed text.
extract() {
	rm -rf "$2"
	mkdir -p "$2"
	tar -xzf "$1" -C "$2" 2>/dev/null
	for f in "$2"/odi-diag/README.md "$2"/odi-diag/MANIFEST.txt "$2"/odi-diag/uptime.txt "$2"/odi-diag/ps.txt "$2"/odi-diag/df.txt; do
		[ -f "$f" ] || continue
		sed -e 's/^Image: .*//' -e 's/^created .*//' -e 's/^uptime: .*//' -e 's/^Taken: .*//' "$f" > "$f.n" && mv "$f.n" "$f"
	done
	# meminfo.txt and the uptime in SUMMARY.txt are read from the machine the
	# test runs on (a Linux runner has them, macOS does not), and change
	# between two runs: the numbers are set to a fixed text, the lines stay.
	# So is mounts.txt: a container that starts or stops there meanwhile
	# changes it. It holds no value to scrub; that it was made is kept.
	[ ! -s "$2/odi-diag/mounts.txt" ] || echo mounts > "$2/odi-diag/mounts.txt"
	if [ -f "$2/odi-diag/meminfo.txt" ]; then
		sed -e 's/:  *[0-9][0-9]*/: N/' "$2/odi-diag/meminfo.txt" > "$2/odi-diag/meminfo.n" && mv "$2/odi-diag/meminfo.n" "$2/odi-diag/meminfo.txt"
	fi
	if [ -f "$2/odi-diag/SUMMARY.txt" ]; then
		sed -e 's/^\(uptime *:\).*/\1 -/' "$2/odi-diag/SUMMARY.txt" > "$2/odi-diag/SUMMARY.n" && mv "$2/odi-diag/SUMMARY.n" "$2/odi-diag/SUMMARY.txt"
	fi
	# ps, df and the byte counts of MANIFEST.txt follow the machine, not the scrub.
	rm -f "$2"/odi-diag/ps.txt "$2"/odi-diag/df.txt "$2"/odi-diag/MANIFEST.txt "$2"/odi-diag/rss.txt
}
# leaks DIR: every spelling of a value that must not survive, found in a file.
leaks() {
	found=
	for v in "$SN" "$PW" "$PSK" "$BSL" "$PWHEX" "$(printf '%s' "$PWHEX" | tr a-f A-F)" "$(spaced "$PWHEX")" \
		0a:1b:2c:3d:4e:ff 0A-1B-2C-3D-4E-FF 0a1b.2c3d.4eff 0A1B2C3D4EFF "$MAC"; do
		"$real_grep" -r -l -F -- "$v" "$1" > "$T/leak.out" 2>/dev/null && found="$found $v($(tr '\n' ' ' < "$T/leak.out" | sed "s|$1/||g"))"
	done
	LEAKED=$found
	[ -z "$found" ]
}

# ------------------------------------------- the same bundle as before
run_bundle "$T/ref.tar.gz" GREP_MODE=fail SED_LOG="$T/sed.ref"
[ "$(tail -n 1 "$T/run.out")" = "$T/ref.tar.gz" ] && ok "reference run (every file through sed): the bundle is written" ||
	no "reference run: the bundle is written" "$(cat "$T/run.out")"
run_bundle "$T/new.tar.gz" SED_LOG="$T/sed.new"
[ "$(tail -n 1 "$T/run.out")" = "$T/new.tar.gz" ] && ok "prefilter run: the bundle is written" ||
	no "prefilter run: the bundle is written" "$(cat "$T/run.out")"
extract "$T/ref.tar.gz" "$T/ref"
extract "$T/new.tar.gz" "$T/new"
if diff -r "$T/ref" "$T/new" > "$T/diff.out" 2>&1; then
	ok "every file of the bundle is byte for byte what the scrub of every file made"
else
	no "every file of the bundle is byte for byte what the scrub of every file made" "$(head -n 20 "$T/diff.out")"
fi
[ -s "$T/new/odi-diag/log/messages" ] && [ -s "$T/new/odi-diag/log/hex.log" ] && ok "the sample has the files the test compares" ||
	no "the sample has the files the test compares"

# ------------------------------------------- the scrub did its work
if leaks "$T/new/odi-diag"; then
	ok "no secret, serial or MAC is left in any file, in any spelling"
else
	no "no secret, serial or MAC is left in any file, in any spelling" "left:$LEAKED"
fi
"$real_grep" -qx 'a line' "$T/new/odi-diag/log/only-psk.log" && ! "$real_grep" -q -F "$PSK" "$T/new/odi-diag/log/only-psk.log" &&
	"$real_grep" -q 'wifi key REDACTED here' "$T/new/odi-diag/log/only-psk.log" &&
	ok "a secret that is in one file only is redacted there" ||
	no "a secret that is in one file only is redacted there" "$(cat "$T/new/odi-diag/log/only-psk.log")"
"$real_grep" -q 'userland_ok' "$T/new/odi-diag/log/decoy.log" && "$real_grep" -q 'superuser' "$T/new/odi-diag/log/decoy.log" &&
	ok "a short value inside longer words is left alone" || no "a short value inside longer words is left alone"
"$real_grep" -q 'REDACTED=REDACTED, userland_ok, a REDACTED. (REDACTED)' "$T/new/odi-diag/log/messages" &&
	ok "a short value as a whole token is redacted" ||
	no "a short value as a whole token is redacted" "$(tail -n 2 "$T/new/odi-diag/log/messages")"
printf 'tail without newline MASKED' | cmp -s - <(tail -n 1 "$T/new/odi-diag/log/hex.log" | tr -d '\n') &&
	[ "$(tail -c 1 "$T/new/odi-diag/log/hex.log" | od -An -c | tr -d ' ')" = D ] &&
	ok "a last line without a newline is scrubbed and stays without one" ||
	no "a last line without a newline is scrubbed and stays without one" "$(tail -n 1 "$T/new/odi-diag/log/hex.log")"

# A value with a backslash is found: the sed rule quotes it, and the search
# takes it as text, whole-token or not.
"$real_grep" -qx 'tok REDACTED end' "$T/new/odi-diag/log/backslash.log" && "$real_grep" -qx 'pin REDACTED end' "$T/new/odi-diag/log/backslash.log" &&
	"$real_grep" -qx '(REDACTED) x.*y' "$T/new/odi-diag/log/backslash.log" &&
	ok "values with a backslash are redacted, long and whole-token" ||
	no "values with a backslash are redacted, long and whole-token" "$(cat "$T/new/odi-diag/log/backslash.log")"

# ------------------------------------------- what the prefilter skips
# SED_LOG lines: the file sed was given, and its line count. A whole file is
# a path in the work directory under log/ or pon/; the selected lines of a
# file are sub.in.
linesref=$(awk '{ n += $2 } END { print n + 0 }' "$T/sed.ref")
linesnew=$(awk '{ n += $2 } END { print n + 0 }' "$T/sed.new")
[ "$linesnew" -lt "$((linesref / 10))" ] && ok "sed read $linesnew lines, not $linesref" ||
	no "sed read $linesnew lines, not $linesref"
for f in clean.log empty-of-secrets.log zero.log; do
	"$real_grep" -q "/log/$f " "$T/sed.new" && no "sed is not given log/$f (no value in it)" ||
		ok "sed is not given log/$f (no value in it)"
done
for f in messages only-psk.log hex.log decoy.log regex.log; do
	"$real_grep" -q "/log/$f " "$T/sed.ref" && ok "the reference run gave sed log/$f whole" ||
		no "the reference run gave sed log/$f whole"
done
"$real_grep" -q "/sub.in " "$T/sed.new" && ok "sed is given the selected lines (sub.in)" || no "sed is given the selected lines (sub.in)"
# messages has 1500 clean lines and four with a value: sed read a handful.
subtotal=$(awk '$1 ~ /sub.in$/ { n += $2 } END { print n + 0 }' "$T/sed.new")
[ "$subtotal" -le 40 ] && ok "of $linesref lines the files hold, sed read $subtotal selected ones" ||
	no "of $linesref lines the files hold, sed read $subtotal selected ones"

# ------------------------------------------- the test sees a bad prefilter
run_bundle "$T/none.tar.gz" GREP_MODE=none SED_LOG="$T/sed.none"
extract "$T/none.tar.gz" "$T/none"
if leaks "$T/none/odi-diag"; then
	no "a prefilter that skips every file leaves values behind, and the leak check sees them"
else
	ok "a prefilter that skips every file leaves values behind, and the leak check sees them"
fi
if diff -r "$T/ref" "$T/none" > /dev/null 2>&1; then
	no "a prefilter that skips every file changes the bundle, and the comparison sees it"
else
	ok "a prefilter that skips every file changes the bundle, and the comparison sees it"
fi

# ------------------------------------------- the whole-file path
"$real_grep" -qx 'key REDACTED end' "$T/new/odi-diag/log/regex.log" && "$real_grep" -qx 'tok REDACTED end' "$T/new/odi-diag/log/regex.log" &&
	"$real_grep" -qx '(REDACTED)' "$T/new/odi-diag/log/regex.log" &&
	ok "short values with a . or a + ( in them are redacted as whole tokens" ||
	no "short values with a . or a + ( in them are redacted as whole tokens" "$(cat "$T/new/odi-diag/log/regex.log")"
"$real_grep" -qx 'aXb xxy x+y (y) a.bc' "$T/new/odi-diag/log/decoy.log" && ok "and what only looks like them is left alone" ||
	no "and what only looks like them is left alone" "$(cat "$T/new/odi-diag/log/decoy.log")"

# A search that fails sends every file through sed: that is the reference
# run itself, and the bundle is written.
[ -s "$T/sed.ref" ] && ! "$real_grep" -q '/sub.in ' "$T/sed.ref" && ok "a failed search scrubs the whole files" ||
	no "a failed search scrubs the whole files"
# A token list that cannot be built (sed fails on the expression that
# escapes the values) is noticed: every file goes through sed whole, and the
# bundle is the same.
run_bundle "$T/brk.tar.gz" SED_BREAK=1 SED_LOG="$T/sed.brk"
extract "$T/brk.tar.gz" "$T/brk"
diff -r "$T/ref" "$T/brk" > /dev/null 2>&1 && ok "a token list that fails to build: the bundle is the reference one" ||
	no "a token list that fails to build: the bundle is the reference one" "$(diff -r "$T/ref" "$T/brk" | head)"
"$real_grep" -q '/sub.in ' "$T/sed.brk" && no "and no file is cut to its selected lines" || ok "and no file is cut to its selected lines"
# A sed that fails fails the bundle, on the selected lines and on a whole file.
for how in "SED_FAIL_ON=/sub.in" "GREP_MODE=fail SED_FAIL_ON=log/messages"; do
	rm -f "$T/sf.tar.gz"
	# shellcheck disable=SC2086
	run_bundle "$T/sf.tar.gz" $how
	rc=$?
	[ "$rc" != 0 ] && [ ! -e "$T/sf.tar.gz" ] && "$real_grep" -q 'scrub failed' "$T/run.out" &&
		ok "a failed sed fails the bundle and leaves no file ($how)" ||
		no "a failed sed fails the bundle and leaves no file ($how)" "rc $rc: $(cat "$T/run.out")"
done
# A line search whose output was cut short and that exits 0 (busybox grep on a
# full /tmp) is noticed by the count: the files go through sed whole.
run_bundle "$T/short.tar.gz" GREP_MODE=short SED_LOG="$T/sed.short"
extract "$T/short.tar.gz" "$T/short"
if [ -s "$T/short.tar.gz" ] && leaks "$T/short/odi-diag"; then
	ok "a cut-short line search (exit 0) leaves no value behind"
else
	no "a cut-short line search (exit 0) leaves no value behind" "left:${LEAKED:-}"
fi
diff -r "$T/ref" "$T/short" > /dev/null 2>&1 && ok "and the bundle is the reference one" ||
	no "and the bundle is the reference one" "$(diff -r "$T/ref" "$T/short" | head)"
# A sort of the rules that exits 0 and writes nothing (a full /tmp, busybox)
# must not read as "no rules, nothing to scrub".
rm -f "$T/se.tar.gz"
run_bundle "$T/se.tar.gz" SORT_EMPTY=1
rc=$?
[ "$rc" != 0 ] && [ ! -e "$T/se.tar.gz" ] && "$real_grep" -q 'scrub failed' "$T/run.out" &&
	ok "a sort of the rules that wrote nothing fails the bundle and leaves no file" ||
	no "a sort of the rules that wrote nothing fails the bundle and leaves no file" "rc $rc: $(cat "$T/run.out")"
# Every line holds a value, so every line is selected.
printf '%s\n' "serial $SN one" "serial $SN two" "pw $PW three" > "$T/log/all.log"
run_bundle "$T/all.tar.gz" SED_LOG="$T/sed.all"
extract "$T/all.tar.gz" "$T/all"
run_bundle "$T/allref.tar.gz" GREP_MODE=fail
extract "$T/allref.tar.gz" "$T/allref"
diff -r "$T/allref" "$T/all" > /dev/null 2>&1 && ok "a file whose every line holds a value is as the whole-file scrub makes it" ||
	no "a file whose every line holds a value is as the whole-file scrub makes it" "$(diff -r "$T/allref" "$T/all" | head)"
[ "$("$real_grep" -c 'MASKED' "$T/all/odi-diag/log/all.log")" = 2 ] && ok "and it is scrubbed" || no "and it is scrubbed"
# A file whose last line has no newline goes through sed whole (hex.log, in
# the first comparison, ends so, and is the same as the reference).
"$real_grep" -q '/log/hex.log ' "$T/sed.new" && ok "a file with no newline at the end is given to sed whole" ||
	no "a file with no newline at the end is given to sed whole"

# ------------------------------------------- HW_SERIAL_NO and the module dumps (#652)
# The board serial of lastgood_hs.xml is an identity value like GPON_SN: masked
# by value in every file. The i2cdump files of module/ are the only place a
# value can cross a line, so the bytes of an identity value are blanked there,
# wherever they are, not only at A0h 68-83. The factory default of the board
# serial, zeros and one digit, is not an identity and is kept.
HWSN=XC2409060025
cat > "$T/cfg/lastgood_hs.xml" <<XML
<Config Name="ROOT">
 <Dir Name="HW_MIB_TABLE">
  <Value Name="HW_SERIAL_NO" Value="$HWSN"/>
  <Value Name="HW_HWVER" Value="3FE56389ACBA01"/>
 </Dir>
</Config>
XML
printf 'board %s at boot, hex %s\n' "$HWSN" "$(hex "$HWSN")" > "$T/log/board.log"
# dumpof HEX256: 256 bytes (512 hex digits) as busybox i2cdump prints them.
dumpof() {
	printf '%s\n' "$1" | awk '
	BEGIN { print "     0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f    0123456789abcdef" }
	{
		for (r = 0; r < 256; r += 16) {
			line = sprintf("%02x: ", r)
			asc = ""
			for (j = 0; j < 16; j++) {
				h = substr($0, 2 * (r + j) + 1, 2)
				n = index("0123456789abcdef", substr(h, 1, 1)) * 16 + index("0123456789abcdef", substr(h, 2, 1)) - 17
				line = line h " "
				asc = asc ((n == 0 || n == 255) ? "." : (n < 32 || n > 126) ? "?" : sprintf("%c", n))
			}
			print line "   " asc
		}
	}'
}
fillhex() { # COUNT HH
	i=0
	o=
	while [ "$i" -lt "$1" ]; do o=$o$2; i=$((i + 1)); done
	printf '%s' "$o"
}
MODSN='HS2409123456    '
# A0h of a board whose vendor area repeats the board serial, the MAC (six raw
# bytes) and the ONU serial (vendor id text, four raw bytes).
A0=$(fillhex 20 00)$(hex 'HSGQ            ')$(fillhex 4 00)$(hex 'HSGQ-XG2C2      ')$(fillhex 12 00)$(hex "$MODSN")$(fillhex 16 00)$(hex "$HWSN")${MAC}0000$(hex ABCD)12345678$(fillhex 128 ff)
# A2h with the board serial across the line break at 0x80.
A2=$(fillhex 126 00)$(hex "$HWSN")$(fillhex 118 00)
[ "${#A0}" = 512 ] && [ "${#A2}" = 512 ] && ok "the test dumps are 256 bytes" || no "the test dumps are 256 bytes" "${#A0} ${#A2}"
dumpof "$A0" > "$T/a0.dump"
dumpof "$A2" > "$T/a2.dump"
cat > "$T/bin/i2cdump" <<STUB
#!/bin/sh
for a; do last=\$a; done
case \$last in
0x50) cat "$T/a0.dump" ;;
0x51) case "\$*" in *-r*) exit 1 ;; esac; cat "$T/a2.dump" ;;
*) exit 1 ;;
esac
STUB
chmod +x "$T/bin/i2cdump"
run_bundle "$T/hw.tar.gz"
[ "$(tail -n 1 "$T/run.out")" = "$T/hw.tar.gz" ] && ok "HW_SERIAL_NO run: the bundle is written" ||
	no "HW_SERIAL_NO run: the bundle is written" "$(cat "$T/run.out")"
extract "$T/hw.tar.gz" "$T/hw"
H=$T/hw/odi-diag
"$real_grep" -q 'Name="HW_SERIAL_NO" Value="MASKED"' "$H/config/lastgood_hs.xml" &&
	ok "HW_SERIAL_NO is masked in lastgood_hs.xml" ||
	no "HW_SERIAL_NO is masked in lastgood_hs.xml" "$("$real_grep" HW_SERIAL "$H/config/lastgood_hs.xml")"
"$real_grep" -q 'Name="HW_HWVER" Value="3FE56389ACBA01"' "$H/config/lastgood_hs.xml" &&
	ok "the other hardware keys are left alone" || no "the other hardware keys are left alone"
if "$real_grep" -r -l -i -F -e "$HWSN" -e "$(hex "$HWSN")" "$H" > "$T/leak.out" 2>&1; then
	no "the board serial is nowhere in the bundle, as text or hex" "$(cat "$T/leak.out")"
else
	ok "the board serial is nowhere in the bundle, as text or hex"
fi
"$real_grep" -q 'board MASKED at boot, hex MASKED' "$H/log/board.log" &&
	ok "and it is masked by value in a log, text and hex" || no "and it is masked by value in a log" "$(cat "$H/log/board.log")"
a0row() { "$real_grep" "^$1: " "$H/module/a0.txt"; }
a2row() { "$real_grep" "^$1: " "$H/module/a2.txt"; }
[ "$(a0row 30)" = "$("$real_grep" '^30: ' "$T/a0.dump")" ] && ok "A0h: a row with no identity value is untouched" ||
	no "A0h: a row with no identity value is untouched" "$(a0row 30)"
"$real_grep" -q "HSGQ" "$H/module/a0.txt" && ok "A0h: the vendor name and part number stay" || no "A0h: the vendor name and part number stay"
[ "$(a0row 40 | cut -c5-51)" = "00 00 00 00 XX XX XX XX XX XX XX XX XX XX XX XX" ] &&
	[ "$(a0row 50 | cut -c5-15)" = "XX XX XX XX" ] && ! "$real_grep" -q 'HS24' "$H/module/a0.txt" &&
	ok "A0h: the module serial at bytes 68-83 is blanked in hex and ASCII" ||
	no "A0h: the module serial at bytes 68-83 is blanked in hex and ASCII" "$(a0row 40; a0row 50)"
[ "$(a0row 60 | cut -c5-51)" = "00 00 00 00 XX XX XX XX XX XX XX XX XX XX XX XX" ] &&
	[ "$(a0row 60 | cut -c56-71)" = "....XXXXXXXXXXXX" ] &&
	ok "A0h: the vendor-area copy of the board serial is XX in hex and X in ASCII" ||
	no "A0h: the vendor-area copy of the board serial is XX in hex and X in ASCII" "$(a0row 60)"
[ "$(a0row 70 | cut -c5-51)" = "XX XX XX XX XX XX 00 00 XX XX XX XX XX XX XX XX" ] &&
	ok "A0h: the raw MAC and the raw ONU serial (vendor id and four bytes) are XX" ||
	no "A0h: the raw MAC and the raw ONU serial are XX" "$(a0row 70)"
[ "$(a2row 70 | cut -c5-51)" = "00 00 00 00 00 00 00 00 00 00 00 00 00 00 XX XX" ] &&
	[ "$(a2row 80 | cut -c5-51)" = "XX XX XX XX XX XX XX XX XX XX 00 00 00 00 00 00" ] &&
	[ "$(a2row 80 | cut -c56-71)" = "XXXXXXXXXX......" ] &&
	ok "A2h: the board serial across the line break at 0x80 is blanked in both rows" ||
	no "A2h: the board serial across the line break at 0x80 is blanked in both rows" "$(a2row 70; a2row 80)"
# --full keeps all of it.
rm -f "$T/hwfull.tar.gz"
env CONFIG_DIR="$T/cfg" LOG_DIR="$T/log" GPON_PROC_DIR="$T/nogpon" PROC_DIR="$T/proc" PATH="$T/bin:$PATH" \
	METRICS_TIMEOUT_S=1 STEP_TIMEOUT_S=2 timeout 120 sh "$B" --full "$T/hwfull.tar.gz" > "$T/run.out" 2>&1
extract "$T/hwfull.tar.gz" "$T/hwfull"
F=$T/hwfull/odi-diag
"$real_grep" -q "Value=\"$HWSN\"" "$F/config/lastgood_hs.xml" && cmp -s "$F/module/a0.txt" "$T/a0.dump" && cmp -s "$F/module/a2.txt" "$T/a2.dump" &&
	ok "--full keeps the board serial and both dumps as read" ||
	no "--full keeps the board serial and both dumps as read" "$(tail -n 3 "$T/run.out")"
# The factory default is not an identity: kept, and not turned into a rule.
sed 's/Value="XC2409060025"/Value="000000000002"/' "$T/cfg/lastgood_hs.xml" > "$T/cfg/hs.n" && mv "$T/cfg/hs.n" "$T/cfg/lastgood_hs.xml"
run_bundle "$T/hwdef.tar.gz"
extract "$T/hwdef.tar.gz" "$T/hwdef"
"$real_grep" -q 'Name="HW_SERIAL_NO" Value="000000000002"' "$T/hwdef/odi-diag/config/lastgood_hs.xml" &&
	ok "the factory default board serial (000000000002) is kept" ||
	no "the factory default board serial (000000000002) is kept" "$("$real_grep" HW_SERIAL "$T/hwdef/odi-diag/config/lastgood_hs.xml")"

# An identity that is one byte repeated (a serial field never written, sixteen
# zeros in the GPON status) is no identity: as a pattern it blanked every run
# of eight zero bytes in the dumps.
mkdir -p "$T/gpon0"
printf 'state 1 (O1)\nsn 0000000000000000\n' > "$T/gpon0/status"
W="rule 00010000 80005008 mask 00000000 007fa810 action 00000000 0f240005 88240003 template 0"
printf 'row 64 ok\nrow 65 differs: expected %s, chip none\nrow 255 ok\nrows_read 256\n' "$W" > "$T/gpon0/classifier"
A0z=$(fillhex 64 00)$(hex "HSGQ            ")$(fillhex 176 00)
dumpof "$A0z" > "$T/a0.dump"
dumpof "$(fillhex 256 ff)" > "$T/a2.dump"
rm -f "$T/zero.tar.gz"
env CONFIG_DIR="$T/cfg" LOG_DIR="$T/log" GPON_PROC_DIR="$T/gpon0" PROC_DIR="$T/proc" PATH="$T/bin:$PATH" \
	METRICS_TIMEOUT_S=1 STEP_TIMEOUT_S=2 timeout 120 sh "$B" "$T/zero.tar.gz" > "$T/run.out" 2>&1
extract "$T/zero.tar.gz" "$T/zero"
Z=$T/zero/odi-diag
cmp -s "$T/gpon0/classifier" "$Z/pon/odi_gpon-classifier.txt" && ok "the classifier rows are copied as they are" ||
	no "the classifier rows are copied as they are" "$(cat "$Z/pon/odi_gpon-classifier.txt" 2>&1)"
# Bytes 68-83 of A0h are the module serial, blanked as before; the rest is as read.
"$real_grep" -v '^4[0-9a-f]: \|^5[0-9a-f]: ' "$T/a0.dump" > "$T/z.ref"
"$real_grep" -v '^4[0-9a-f]: \|^5[0-9a-f]: ' "$Z/module/a0.txt" > "$T/z.got"
cmp -s "$T/z.ref" "$T/z.got" && cmp -s "$Z/module/a2.txt" "$T/a2.dump" &&
	ok "a serial of sixteen zeros does not blank the runs of 00 and ff of a dump" ||
	no "a serial of sixteen zeros does not blank the runs of 00 and ff of a dump" "$(head -n 4 "$Z/module/a2.txt")"
# ASCII spellings of an identity in a dump: a MAC with another separator than
# the one collected, a serial with the vendor id as set and the digits in
# lowercase, as the text rules of the scrub know them.
A0s=$(fillhex 32 00)$(hex "aa-bb-cc-dd-ee-ff")$(fillhex 3 00)$(hex "aabb.ccdd.eeff")$(fillhex 2 00)$(hex "ABCDabcd1234")$(fillhex 177 00)
dumpof "$A0s" > "$T/a0.dump"
cat > "$T/cfg/lastgood.xml" <<XML
<Config Name="ROOT">
 <Value Name="GPON_SN" Value="ABCDABCD1234"/>
 <Value Name="ELAN_MAC_ADDR" Value="aabbccddeeff"/>
</Config>
XML
echo 'state 5 (O5)' > "$T/gpon0/status"
rm -f "$T/sp.tar.gz"
env CONFIG_DIR="$T/cfg" LOG_DIR="$T/log" GPON_PROC_DIR="$T/gpon0" PROC_DIR="$T/proc" PATH="$T/bin:$PATH" \
	METRICS_TIMEOUT_S=1 STEP_TIMEOUT_S=2 timeout 120 sh "$B" "$T/sp.tar.gz" > "$T/run.out" 2>&1
extract "$T/sp.tar.gz" "$T/sp"
if "$real_grep" -q 'aa-bb\|aabb\.\|ABCDabcd' "$T/sp/odi-diag/module/a0.txt"; then
	no "an ASCII MAC with another separator and a serial with mixed case are blanked in a dump" "$(sed -n 3,5p "$T/sp/odi-diag/module/a0.txt")"
else
	ok "an ASCII MAC with another separator and a serial with mixed case are blanked in a dump"
fi

# A dump blanking that wrote nothing and said 0 (busybox awk on a full
# filesystem) fails the bundle: the dump is not replaced by a cut one.
mkdir -p "$T/awkbin"
cat > "$T/awkbin/awk" <<STUB
#!/bin/sh
case \$1 in *fileno*) exit 0 ;; esac
exec "$(command -v awk)" "\$@"
STUB
chmod +x "$T/awkbin/awk"
rm -f "$T/awkfail.tar.gz"
env CONFIG_DIR="$T/cfg" LOG_DIR="$T/log" GPON_PROC_DIR="$T/gpon0" PROC_DIR="$T/proc" PATH="$T/awkbin:$T/bin:$PATH" \
	METRICS_TIMEOUT_S=1 STEP_TIMEOUT_S=2 timeout 120 sh "$B" "$T/awkfail.tar.gz" > "$T/run.out" 2>&1
if [ ! -e "$T/awkfail.tar.gz" ] && "$real_grep" -q 'cannot mask identity values' "$T/run.out"; then
	ok "a dump blanking that wrote nothing and exited 0 fails the bundle"
else
	no "a dump blanking that wrote nothing and exited 0 fails the bundle" "$(tail -n 3 "$T/run.out"; ls "$T"/awkfail* 2>&1)"
fi

# ------------------------------------------- lines cut in the middle of a value
# A log over LOG_FILE_MAX is cut at its start, the first page of the previous
# boot ramlog at its end and the second, once wrapped, at its start. The rest
# of a MAC or a password there is no value the scrub knows.
rm -rf "$T/clog"
mkdir "$T/clog"
printf 'pad pad\nlogin with %s\nhw ether 0a:1b:2c:3d:4e:ff\nlast line\n' "$PW" > "$T/clog/a.log"
printf 'whole hw ether 0a:1b:2c:3d:4e:ff\n' > "$T/clog/b.log"
# ramlog A-TAIL "X of Y" B-HEAD [A-BYTES]
ramlog() {
	printf 'this boot: boot=2 slot=0\nprevious boot: boot=1 slot=0 reason=reboot\n---- page A: first %s bytes ----\nearly line\n%s\n---- page B: last %s bytes ----\n%s\nlate line\n' "${4:-3984}" "$1" "$2" "$3" > "$T/ramlog"
}
cutrun() { # LOG_FILE_MAX
	rm -f "$T/cut.tar.gz"
	env CONFIG_DIR="$T/cfg" LOG_DIR="$T/clog" LOG_FILE_MAX="$1" RAMLOG_PREV="$T/ramlog" GPON_PROC_DIR="$T/gpon0" PROC_DIR="$T/proc" \
		PATH="$T/bin:$PATH" METRICS_TIMEOUT_S=1 STEP_TIMEOUT_S=2 timeout 120 sh "$B" "$T/cut.tar.gz" > "$T/run.out" 2>&1
	extract "$T/cut.tar.gz" "$T/cut"
	C=$T/cut/odi-diag
}
printf '<Config Name="ROOT">\n <Value Name="GPON_SN" Value="%s"/>\n <Value Name="ELAN_MAC_ADDR" Value="%s"/>\n</Config>\n' "$SN" "$MAC" > "$T/cfg/lastgood.xml"
ramlog "br0: 0a:1b:2c:3d:4" "4080 of 9000" "b:2c:3d:4e:ff pinned"
cutrun 25
[ "$(cat "$C/log/a.log")" = "last line" ] && ok "a log cut in the middle of a MAC: the piece is left out" ||
	no "a log cut in the middle of a MAC: the piece is left out" "$(cat "$C/log/a.log")"
if "$real_grep" -q '3d:4' "$C/ramlog_prev.txt"; then
	no "a wrapped ramlog: the MAC pieces at both cuts are left out" "$(cat "$C/ramlog_prev.txt")"
else
	ok "a wrapped ramlog: the MAC pieces at both cuts are left out"
fi
[ "$("$real_grep" -c 'early line\|late line\|^previous boot\|^---- page' "$C/ramlog_prev.txt")" = 5 ] &&
	ok "and its other lines stay" || no "and its other lines stay" "$(cat "$C/ramlog_prev.txt")"
cutrun 43
"$real_grep" -q '4711' "$C/log/a.log" && no "a log cut in the middle of a password: the piece is left out" "$(cat "$C/log/a.log")" ||
	ok "a log cut in the middle of a password: the piece is left out"
ramlog "br0: 0a:1b:2c:3d:4" "300 of 300" "first of page B"
cutrun 262144
"$real_grep" -q '^first of page B$' "$C/ramlog_prev.txt" && [ "$(wc -l < "$C/log/a.log" | tr -d ' ')" = 4 ] &&
	"$real_grep" -qx 'whole hw ether MASKED' "$C/log/b.log" &&
	ok "a page B that did not wrap and logs under the limit are whole" ||
	no "a page B that did not wrap and logs under the limit are whole" "$(cat "$C/ramlog_prev.txt" "$C/log/a.log" "$C/log/b.log")"
# An early crash with page B unreadable: page A is not full, and its last line
# is what the boot ended with.
ramlog "panic line" "0 of 0" none 60
sed '/^---- page B/,$d' "$T/ramlog" > "$T/ramlog.a" && mv "$T/ramlog.a" "$T/ramlog"
cutrun 262144
[ "$(tail -n 1 "$C/ramlog_prev.txt")" = "panic line" ] && ok "a page A that is not full keeps its last line" ||
	no "a page A that is not full keeps its last line" "$(cat "$C/ramlog_prev.txt")"

# ------------------------------------------- the saved crash log
# crash_log.txt is the file of crash-log.sh unpacked, masked like the rest.
printf 'previous boot: boot=1 slot=0 reason=panic\nhw ether 0a:1b:2c:3d:4e:ff sn %s pw %s\n' "$SN" "$PW" | gzip -c > "$T/cfg/crash-log.gz"
cutrun 262144
[ "$(tail -n 1 "$C/crash_log.txt" 2>/dev/null)" = "hw ether MASKED sn MASKED pw REDACTED" ] &&
	ok "the saved crash log is in the bundle, masked" ||
	no "the saved crash log is in the bundle, masked" "$(cat "$C/crash_log.txt" 2>&1)"
head -c 20 "$T/cfg/crash-log.gz" > "$T/cut.gz" && mv "$T/cut.gz" "$T/cfg/crash-log.gz"
cutrun 262144
# extract() drops MANIFEST.txt: read it from the archive.
[ ! -e "$C/crash_log.txt" ] && tar -xzf "$T/cut.tar.gz" -O odi-diag/MANIFEST.txt | "$real_grep" -q 'crash_log.txt (withheld' &&
	ok "a crash log that does not unpack is withheld" || no "a crash log that does not unpack is withheld" "$(cat "$T/run.out")"
rm -f "$T/cfg/crash-log.gz"

# ------------------------------------------- the board facts
# /proc/mtd and /proc/cpuinfo, the pin words through diag, and the names of
# the calibration files, never their contents. The diag stub echoes what it
# is asked, so the file shows the reads that were made.
printf '#!/bin/sh\ncat\n' > "$T/bin/diag"
printf 'dev:    size   erasesize  name\nmtd0: 00040000 00001000 "boot"\nboard %s\n' "$SN" > "$T/proc/mtd"
printf 'system type\t\t: a board\nserial\t\t: %s\n' "$SN" > "$T/proc/cpuinfo"
printf 'CALIB-CONTENT-1\n' > "$T/cfg/rtl-3320-backup.bin"
printf 'CALIB-CONTENT-2\n' > "$T/cfg/europa.data"
run_bundle "$T/board.tar.gz"
rm -rf "$T/board"
mkdir "$T/board"
tar -xzf "$T/board.tar.gz" -C "$T/board" 2>/dev/null
D=$T/board/odi-diag
"$real_grep" -qx 'mtd0: 00040000 00001000 "boot"' "$D/mtd.txt" 2>/dev/null && ok "mtd.txt holds /proc/mtd" ||
	no "mtd.txt holds /proc/mtd" "$(cat "$T/run.out")"
"$real_grep" -q 'a board' "$D/cpuinfo.txt" 2>/dev/null && ok "cpuinfo.txt holds /proc/cpuinfo" || no "cpuinfo.txt holds /proc/cpuinfo"
[ "$(cat "$D/board-regs.txt" 2>/dev/null)" = "$(printf 'register get 0x48 1\nregister get 0x2ac 1\nregister get 0x23018 1')" ] &&
	ok "board-regs.txt: the three pin words are asked for, and only those" ||
	no "board-regs.txt: the three pin words are asked for, and only those" "$(cat "$D/board-regs.txt" 2>&1)"
[ "$(cat "$D/board-files.txt" 2>/dev/null)" = "$(printf '%s\n' 'rtl-3320-backup.bin present' 'bosa_calibrate.bin absent' 'europa.data present' 'rtl8290b.data absent')" ] &&
	ok "board-files.txt says which calibration files are there" ||
	no "board-files.txt says which calibration files are there" "$(cat "$D/board-files.txt" 2>&1)"
"$real_grep" -r -q 'CALIB-CONTENT' "$D" && no "no calibration file content is in the bundle" ||
	ok "no calibration file content is in the bundle"
"$real_grep" -q 'board MASKED' "$D/mtd.txt" 2>/dev/null && "$real_grep" -q 'MASKED' "$D/cpuinfo.txt" 2>/dev/null &&
	ok "the board facts go through the scrub" || no "the board facts go through the scrub"
listed=0
for f in mtd cpuinfo board-regs board-files; do
	"$real_grep" -q "^0 .* $f\.txt\$" "$D/MANIFEST.txt" 2>/dev/null && listed=$((listed + 1))
done
[ "$listed" = 4 ] && ok "MANIFEST.txt lists the four board files with status 0" ||
	no "MANIFEST.txt lists the four board files with status 0" "$(cat "$D/MANIFEST.txt" 2>&1)"

# ------------------------------------------- nothing of a value is left
# The mask is the word MASKED alone: the last four characters of a serial, a
# MAC, a LOID, the board serial or the module serial are nowhere in the
# bundle. The OUI keys read MASKED in the config copies, and their value is
# not on the scrub list: a counter equal to a byte of it stays.
I=$T/id
mkdir -p "$I/cfg" "$I/log"
ISN=ZZQQ7a9bc3d1
IMAC=02c0ffee7b9d
ILOID=loid-Wq7Zk9
IHWSN=brd-Jj8Vv3Xx
IMODSN='MOD-Pq5Rs7Tu    '
printf 'GPON_SN=%s\nELAN_MAC_ADDR=%s\nLOID=%s\nOUI=a1,b2,c3\n' "$ISN" "$IMAC" "$ILOID" > "$I/cfg/odi.conf"
printf '<Value Name="HW_SERIAL_NO" Value="%s"/>\n<Value Name="OUI" Value="a1,b2,c3"/>\n<Value Name="PORT_REMAPPING" Value="00,01,00,00"/>\n' \
	"$IHWSN" > "$I/cfg/lastgood_hs.xml"
printf '<Value Name="RTK_DEVID_OUI" Value="A1B2C3"/>\n<Value Name="EMPTY" Value=""/>\n' > "$I/cfg/lastgood.xml"
printf 'sn %s mac %s 02:C0:FF:EE:7B:9D loid %s board %s module %s\ncounter a1=161 b2 c3 178\n' \
	"$ISN" "$IMAC" "$ILOID" "$IHWSN" "${IMODSN%    }" > "$I/log/id.log"
dumpof "$(fillhex 68 00)$(hex "$IMODSN")$(fillhex 172 00)" > "$I/a0.dump"
cat > "$T/bin/i2cdump" <<STUB
#!/bin/sh
for a; do last=\$a; done
[ "\$last" = 0x50 ] && exec cat "$I/a0.dump"
exit 1
STUB
chmod +x "$T/bin/i2cdump"
idrun() { # NAME [--full]
	name=$1
	shift
	env CONFIG_DIR="$I/cfg" LOG_DIR="$I/log" GPON_PROC_DIR="$T/nogpon" PROC_DIR="$T/proc" RAMLOG_PREV="$I/noramlog" \
		PATH="$T/bin:$PATH" METRICS_TIMEOUT_S=1 STEP_TIMEOUT_S=2 timeout 120 sh "$B" "$@" "$I/$name.tar.gz" > "$T/run.out" 2>&1
	rm -rf "${I:?}/$name"
	mkdir "$I/$name"
	tar -xzf "$I/$name.tar.gz" -C "$I/$name" 2>/dev/null
}
idrun m
M=$I/m/odi-diag
"$real_grep" -q '^sn MASKED mac MASKED MASKED loid MASKED board MASKED module MASKED$' "$M/log/id.log" &&
	ok "each identity value reads MASKED and nothing else" ||
	no "each identity value reads MASKED and nothing else" "$(cat "$M/log/id.log" "$T/run.out")"
left=
for v in c3d1 7b9d 7b:9d 7Zk9 v3Xx s7Tu; do
	"$real_grep" -r -q -i -F -e "$v" "$M" && left="$left $v"
done
[ -z "$left" ] && ok "no last four characters of any identity value are in the bundle" ||
	no "no last four characters of any identity value are in the bundle" "left:$left"
"$real_grep" -qx '<Value Name="OUI" Value="MASKED"/>' "$M/config/lastgood_hs.xml" &&
	"$real_grep" -qx 'OUI=MASKED' "$M/config/odi.conf" &&
	"$real_grep" -qx '<Value Name="RTK_DEVID_OUI" Value="MASKED"/>' "$M/config/lastgood.xml" &&
	ok "the OUI keys read MASKED in the config copies" ||
	no "the OUI keys read MASKED in the config copies" "$(cat "$M"/config/*)"
"$real_grep" -qx 'counter a1=161 b2 c3 178' "$M/log/id.log" &&
	"$real_grep" -qx '<Value Name="PORT_REMAPPING" Value="00,01,00,00"/>' "$M/config/lastgood_hs.xml" &&
	"$real_grep" -qx '<Value Name="EMPTY" Value=""/>' "$M/config/lastgood.xml" &&
	ok "a byte of the OUI elsewhere, and the other keys, are untouched" ||
	no "a byte of the OUI elsewhere, and the other keys, are untouched" "$(cat "$M/log/id.log" "$M"/config/*)"
idrun f --full
F=$I/f/odi-diag
"$real_grep" -qx '<Value Name="OUI" Value="a1,b2,c3"/>' "$F/config/lastgood_hs.xml" &&
	"$real_grep" -qx 'OUI=a1,b2,c3' "$F/config/odi.conf" &&
	"$real_grep" -qx '<Value Name="RTK_DEVID_OUI" Value="A1B2C3"/>' "$F/config/lastgood.xml" &&
	"$real_grep" -q "board $IHWSN module" "$F/log/id.log" &&
	ok "--full keeps the OUI keys and the identity" || no "--full keeps the OUI keys and the identity" "$(cat "$F"/config/* "$F/log/id.log")"

echo
echo "diag_scrub_test: $pass passed, $fail failed"
[ "$fail" = 0 ]

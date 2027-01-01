#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# rootfs/skeleton/etc/scripts/crash-log.sh, and how safe-mode.sh calls it,
# over simulated boots: a temporary config partition, a file for
# /proc/odi_ramlog_prev, df a stub, setsid a stub that runs the crash save at
# once and drops the other spawns.
#
# What is checked: a wdt_*, panic or oops boot saves one gzipped file, a
# normal boot writes nothing; one write for a series of crashes, through the
# safe mode too; the series ends on a clean reason and at 600 s of uptime,
# not on a power cycle; the free space floor; the size cap keeps the newest
# text and the boot lines; the cut lines of the ramlog pages are left out; a
# write that fails leaves no temporary file and the old log; exit 0.
set -u
cd "$(dirname "$0")/.." || exit 1
# shellcheck source=test/host-flock.sh
. test/host-flock.sh
S=$PWD/rootfs/skeleton/etc/scripts/safe-mode.sh
C=$PWD/rootfs/skeleton/etc/scripts/crash-log.sh
F=$PWD/rootfs/skeleton/etc/scripts/flash
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0 fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; [ -n "${2:-}" ] && printf '%s\n' "$2" | sed 's/^/        /'; fail=$((fail + 1)); }
t() { if [[ $3 =~ $2 ]]; then ok "$1"; else no "$1" "wanted /$2/, got: $3"; fi; }

mkdir -p "$T/bin" "$T/config" "$T/run"
printf '#!/bin/sh\nshift\nexec "$@"\n' > "$T/bin/timeout"
cat > "$T/bin/setsid" <<'STUB'
#!/bin/sh
case "$2:$3" in *crash-log.sh:save) sh "$2" save; : > "$DONE" ;; esac
STUB
cat > "$T/bin/sleep" <<STUB
#!/bin/sh
up=\$(cut -d. -f1 "$T/uptime")
echo "\$((up + \$1)).00 1.00" > "$T/uptime"
STUB
cat > "$T/bin/df" <<STUB
#!/bin/sh
echo "Filesystem 1024-blocks Used Available Capacity Mounted on"
echo "mtd:config 240 40 \$(cat "$T/free") 17% /var/config"
STUB
printf '#!/bin/sh\nexit 0\n' > "$T/bin/mount"
chmod +x "$T/bin/"*
export PATH="$T/bin:$PATH"
export FLASH=$F SELF=$S CRASH_LOG=$C CONFIG_DIR=$T/config COUNTER=$T/config/boot-count WDTFILE=$T/config/boot-wdt
export CRASH_MARK=$T/config/crash-log.saved RECORD=$T/config/safe-mode FLAG=$T/run/safe-mode PASSWD=$T/passwd PASSWD_RUN=$T/run/passwd
export DONE=$T/done PREV=$T/prev UPTIME=$T/uptime KMSG=$T/kmsg BUILD=$T/odi-build LOG=$T/log
export SLEEP=$T/bin/sleep TIMEOUT=$T/bin/timeout MOUNT=$T/bin/mount DF=$T/bin/df
export ODI_CONF=$T/config/odi.conf CS=$T/config/lastgood.xml HS=$T/config/lastgood_hs.xml
echo 'root:!:0:0:root:/root:/bin/sh' > "$PASSWD"
echo 200 > "$T/free"
FILE=$T/config/crash-log.gz
MARK=$T/config/crash-log.saved

# ramlog REASON [TEXT]: the previous boot as the kernel renders it.
ramlog() {
	printf 'this boot: boot=9 slot=0\nprevious boot: boot=8 slot=0 build=x crumb=y reason=%s\n---- page A: first 40 bytes ----\n%s\n' \
		"$1" "${2:-the line of boot $1}" > "$PREV"
}
# boot REASON [TEXT]: one boot, its count and whatever the count spawns.
boot() {
	rm -rf "$T/run"; mkdir "$T/run"
	echo "12.00 1.00" > "$T/uptime"
	ramlog "$@"
	rm -f "$DONE"
	sh "$S" count > "$T/out" 2>&1
	# The save is a background job of the count: wait for it, bounded.
	case $1 in
	wdt_*|panic|oops)
		i=0
		while [ ! -e "$DONE" ] && [ "$i" -lt 200 ]; do /bin/sleep 0.05; i=$((i + 1)); done
		cat "$T/log" >> "$T/out" 2>/dev/null
		rm -f "$T/log"
		;;
	esac
}
clean() { rm -f "$T/config"/*; }
text() { gzip -dc "$FILE" 2>/dev/null; }
listing() { (cd "$T/config" && ls -A | sort | tr '\n' ' '); }

for r in reboot halt poweroff power unknown wdt_client:trial; do
	clean; boot "$r"
	[ ! -e "$FILE" ] && [ ! -e "$MARK" ] && ok "reason=$r: nothing saved" || no "reason=$r: nothing saved" "$(listing)"
done
for r in wdt_userland wdt_mem wdt_cpu_rx wdt_client:omcid panic oops; do
	clean; boot "$r"
	t "reason=$r: the log is saved" "reason=$r.*the line of boot $r" "$(text | tr '\n' ' ')"
done
t "  one file and the marker, no temporary file" "^boot-count boot-wdt crash-log.gz crash-log.saved $" "$(listing)"
[ -n "$(find "$FILE" -perm 600)" ] && ok "  the file is 0600" || no "  the file is 0600" "$(ls -l "$FILE")"

# ---- one write for a series, through the safe mode
clean
boot wdt_userland first-of-the-series
for i in 2 3 4 5 6 7 8; do boot wdt_userland "crash-$i"; done
t "eight crashes in a row: the file is the one of the first" "first-of-the-series" "$(text)"
[ -f "$RECORD" ] && ok "  (a safe mode was entered on the way)" || no "  (a safe mode was entered on the way)"
boot oops later-crash
t "  and it is not overwritten after it" "first-of-the-series" "$(text)"
boot reboot
[ ! -e "$MARK" ] && [ -f "$FILE" ] && ok "a reboot ends the series, the log stays" || no "a reboot ends the series, the log stays" "$(listing)"
boot panic next-series
t "  the next crash is saved" "next-series" "$(text)"
boot power
boot panic after-power
t "a power cycle does not end the series" "next-series" "$(text)"
echo "60.00 1.00" > "$T/uptime"
rm -f "$WDTFILE"	# as after a safe mode entry
sh "$S" boot-ok > /dev/null
[ ! -e "$MARK" ] && [ -f "$FILE" ] && ok "600 s of uptime ends the series" || no "600 s of uptime ends the series" "$(listing)"
t "  after waiting for them" "^600" "$(cat "$T/uptime")"

# ---- the free space floor
clean
echo 63 > "$T/free"; boot panic
[ ! -e "$FILE" ] && [ ! -e "$MARK" ] && ok "63 KiB free: nothing saved" || no "63 KiB free: nothing saved" "$(listing)"
t "  and it says why" "63 KiB free" "$(cat "$T/out")"
echo 64 > "$T/free"; boot panic
[ -f "$FILE" ] && ok "64 KiB free: saved" || no "64 KiB free: saved"
clean; echo "?" > "$T/free"; boot panic
[ ! -e "$FILE" ] && ok "free space not known: nothing saved" || no "free space not known: nothing saved"
echo 200 > "$T/free"

# ---- the size cap
clean
big=$(head -c 24000 /dev/urandom | base64 | tr -d '\n' | fold -w 60; echo; echo the-newest-line)
boot panic "$big"
sz=$(wc -c < "$FILE" | tr -d ' ')
[ "$sz" -le 4096 ] && [ "$sz" -gt 2000 ] && ok "a log that does not compress: at most 4096 bytes ($sz)" || no "a log that does not compress: at most 4096 bytes" "$sz"
t "  the boot lines stay" "previous boot: boot=8.*reason=panic.*older text left out" "$(text | head -n 3 | tr '\n' ' ')"
t "  and the newest text" "the-newest-line$" "$(text | tail -n 1)"

# ---- the cut lines of the pages
clean
printf 'previous boot: boot=8 slot=0 reason=panic\n---- page A: first 3984 bytes ----\nwhole A\ncut at the end of A SECR\n---- page B: last 4080 of 9000 bytes ----\nET cut at the start of B\nwhole B\n' > "$PREV"
sh "$C" save > /dev/null 2>&1
t "cut lines left out" "^previous boot.* ---- page A.* whole A ---- page B.* whole B $" "$(text | tr '\n' ' ')"

# ---- MAC addresses are masked in the file: it can outlive the identity
clean
boot panic 'odi_switch: 0a:1b:2c:3d:4e:FF pinned to the CPU port (static row 3)'
t "a MAC address is masked in the saved file" "odi_switch: MASKED pinned to the CPU port \(static row 3\)" "$(text)"

# ---- failures
clean
boot panic old-log
rm -f "$MARK"; mkdir "$T/ro"; printf '#!/bin/sh\nexit 1\n' > "$T/ro/cp"; chmod +x "$T/ro/cp"
ramlog panic new-log
PATH=$T/ro:$PATH sh "$C" save > "$T/out" 2>&1; rc=$?
t "a write that fails: exit 0, the old log stays" "^0 .*old-log" "$rc $(text | tr '\n' ' ')"
[ ! -e "$MARK" ] && ok "  no marker, so the next crash tries again" || no "  no marker, so the next crash tries again"
t "  no temporary file" "^boot-count boot-wdt crash-log.gz $" "$(listing)"
: > "$T/config/crash-log.gz.new.999"
ramlog panic new-log; sh "$C" save > /dev/null 2>&1
[ ! -e "$T/config/crash-log.gz.new.999" ] && ok "a leftover of a cut write is removed" || no "a leftover of a cut write is removed"
clean; rm -f "$PREV"; sh "$C" save > /dev/null 2>&1; rc=$?
[ "$rc" = 0 ] && [ ! -e "$FILE" ] && ok "no ramlog: exit 0, nothing saved" || no "no ramlog: exit 0, nothing saved"

echo "crash_log_test: $pass passed, $fail failed"
[ "$fail" = 0 ]

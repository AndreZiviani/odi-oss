#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# diag-bundle.sh [--full] [OUT] -- collect what a bug report about this
# stick needs into one tar.gz, with every secret redacted and the identity
# of the stick masked. The web UI serves it as GET /api/diag (odi-ui confd
# runs this and streams OUT); it is as usable from a shell:
#
#     /etc/scripts/diag-bundle.sh /tmp/odi-diag.tar.gz
#
# OUT defaults to /tmp/odi-diag.tar.gz. On success the last line on stdout
# is OUT and the exit status is 0; on failure OUT is removed and the status
# is 1. Busybox only.
#
# What goes in, under odi-diag/ in the archive: the previous boot ramlog
# (/proc/odi_ramlog_prev), the log of the last crash saved on the config
# partition (crash_log.txt, crash-log.sh), /var/log/*, dmesg, the syslog ring (logread:
# the event= lines omcid sends only to syslog), /etc/odi-build, /etc/version,
# the readable /proc/odi_wdt files, the host-link state (host-link.txt),
# uptime, /proc/meminfo, /proc/mounts, /proc/cmdline, the board facts
# (/proc/mtd, /proc/cpuinfo, the pin words in board-regs.txt and, in
# board-files.txt, which stock calibration files the config store has, by name
# only), ps, each process's resident
# memory (rss.txt), df, the U-Boot slot variables from both environment copies
# (nv getenv and nv fallback), a scrape of the exporter, the config store
# (lastgood.xml, lastgood_hs.xml, odi.conf) with every secret value
# replaced by REDACTED, and under pon/ the GPON and OMCI state: diag (ONU
# state, alarms, GEM flows, port counters, the PON queue registers that
# cmd 23 and 25 write with the buffer peak and the rate limits behind them,
# DSF_LOS_SETUP, the COUNTER_REGS), /proc/odi_gpon/ (status, counters, flows, ploam,
# cam, ponq, classifier), /proc/odi_omci, and omcli (state, provision, flows, tcont,
# check (the MIB against the chip), conn, vlan (the VLAN handling and any
# FwdOp override; numbers only), services (the installed VLAN rules and the
# count of refused VLAN tables), voip (masked), and the MIB
# classes in OMCI_CLASSES), and the last OMCI frames as pon/omci.pcap
# (omcli frames, masked), and under module/ the optics module on /dev/i2c-0: A0h whole (a0.txt), A2h
# with the page select as found (a2.txt), and in chip.txt the page select,
# the laser driver identity (A2h page 2 byte 0xa0, 0x6a for a GN25L95;
# bytes 0x80 and 0xdc, the UX3320 variant markers) and the UX3320
# INIT_STATE (page 3 byte 0xf0), with the upper half of every page in
# I2C_PAGES that could be selected (a2-p<N>.txt). Selecting a page and
# asking for the FUSE_WORDS are the only writes the bundle makes; the page
# found is put back and read back, and chip.txt records both. MANIFEST.txt lists each step, its exit
# status and its size. README.md, at the top, says what the bundle is, what
# was hidden and which file answers which question; SUMMARY.txt is one
# screen of facts that diag-summary.sh takes from the files above.
#
# What is redacted, in the config copies: the keys in SECRET_KEYS below,
# and any key whose name contains one of the words in SECRET_WORDS. An empty
# value stays empty, so "not set" is still visible. Then every non-empty
# secret value found -- those keys, plus the web UI password from
# /etc/config/confd.auth -- is scrubbed from EVERY file in the bundle, as
# text, as hex and as space-separated hex, in case a log quoted one. A value
# shorter than SHORT_LEN is scrubbed only where it stands as a whole token,
# so a USER_PASSWORD of "user" does not turn userland_ok into REDACTEDland_ok.
# confd.auth, the dropbear keys and /etc/passwd are never collected at all.
# SSH key fingerprints, which dropbear logs at every key login and which
# name a key its owner may use elsewhere, read SHA256:MASKED (md5 MASKED and
# sha1!! MASKED for the forms of older releases), in every file, unless
# --full.
#
# What is masked: the serial number, the board serial, the MACs, the LOID and
# the module serial (IDENT_KEYS, the serial in /proc/odi_gpon/status, the
# interface MACs, A0h bytes 68-83, which are also blanked in module/a0.txt,
# with the module date code, bytes 84-91, and byte 95, the check byte over
# bytes 64-94, which would give away part of what was blanked;
# any of these values found elsewhere in a module dump is blanked there too).
# Many OLTs authenticate by
# serial number alone, so a bundle posted in a public issue would otherwise
# hand out what it takes to clone the line. Each is replaced, in every file
# and in every spelling (text, hex, MAC with and without separators), by
# MASKED, with no part of the value kept: four characters of a serial are half
# of what tells one unit from another. The OUI keys (OUI_KEYS), a MAC vendor
# prefix, read MASKED in the config copies only: at three bytes the value is
# too short to scrub from the other files without cutting into counters.
# --full keeps them, for a bundle shared privately; the web UI never passes
# it. The PLOAM ring in /proc/odi_gpon/ploam prints message bodies, so the bodies
# that carry the password or a key fragment are always withheld, and those
# that carry the serial number unless --full: what is left of a value cut
# by the ten-byte window would escape the scrub.
#
# The phone lines come in as pon/omcli_voip.txt, from omcli voip, which masks
# the number, the display name and the login and never prints a password;
# omcli voip --secrets-list feeds every one of those strings, and the login
# of a server URL, to the scrub above, as it does the config store secrets.
# When that list cannot be had (omcid does not answer omcli state, or the
# list times out) and OMCI_POTS_PORTS allows phone lines, the free-text
# logs (log/, syslog.txt, dmesg.txt, ramlog_prev.txt, crash_log.txt) and the
# pcap are
# withheld rather than shipped without it, and MANIFEST.txt and README.md
# say so; the rest of the bundle is written. With phone lines off there
# are no SIP credentials to scrub, and the bundle is whole.
#
# The MIB classes are a list on purpose, not the whole MIB: an OLT can push
# credentials through OMCI (SIP user data, authentication methods, large
# strings, the TR-069 server), and none of that is in the classes below.
# omcli mib masks those classes by default (only --secrets prints them) and
# the bundle never passes it, so a class added here by mistake still would
# not leak; src/omci/writes-test.sh pins both halves.
#
# pon/omci.pcap is the masked export of omcli frames, with or without --full
# here: omcid overwrites the values of the classes above, the serial number
# and the MACs itself (src/omci/respond/frames.c). A pcap is binary and the
# scrub below would shift its records, so it is not scrubbed; instead, a
# pcap in which any secret, or any identity value unless --full, shows as
# text is withheld, and MANIFEST.txt says so.
#
# Every step is bounded: a command through busybox timeout (STEP_TIMEOUT_S
# each, METRICS_TIMEOUT_S for the exporter scrape, which runs diag and
# omcicli behind it with bounds of their own of 3 s and 2 s), a log file by
# LOG_FILE_MAX bytes and all of /var/log together by LOG_TOTAL_MAX, and the
# archive by BUNDLE_MAX, past which it is refused rather than served. When
# omcid does not answer omcli state, the other omcli steps are skipped, so a
# hung omcid costs one timeout rather than one per step. Each i2c command
# has its own STEP_TIMEOUT_S, and the first failure among the page selects
# ends them and goes to the restore.

# confd starts its children with no environment at all, and busybox timeout
# then looks only in /bin and /usr/bin: logread (/sbin) was "not found" in a
# bundle taken from the web UI. Appended, so a PATH the caller set wins.
PATH=${PATH:+$PATH:}/sbin:/usr/sbin:/bin:/usr/bin
export PATH
# Bytes, not characters: a secret or a log line need not be valid in the
# caller locale, and awk, sort and sed in a UTF-8 locale can fail on one
# (a BSD awk with "multibyte conversion failure", sort with "Illegal byte
# sequence"), which would drop that secret from the scrub.
LC_ALL=C
export LC_ALL

STEP_TIMEOUT_S=${STEP_TIMEOUT_S:-5}
HOST_AUTONEG_SH=${HOST_AUTONEG_SH:-/etc/scripts/host-autoneg.sh}
SAFE_MODE_SH=${SAFE_MODE_SH:-/etc/scripts/safe-mode.sh}
HOST_SERDES_SH=${HOST_SERDES_SH:-/etc/scripts/host-serdes.sh}
# crash-log.sh, next to this script too.
case $0 in
*/*) CRASH_LOG_SH=${CRASH_LOG_SH:-${0%/*}/crash-log.sh} ;;
*) CRASH_LOG_SH=${CRASH_LOG_SH:-/etc/scripts/crash-log.sh} ;;
esac
METRICS_TIMEOUT_S=${METRICS_TIMEOUT_S:-10}
LOG_FILE_MAX=${LOG_FILE_MAX:-262144}
LOG_TOTAL_MAX=${LOG_TOTAL_MAX:-1048576}
BUNDLE_MAX=${BUNDLE_MAX:-2097152}
CONFIG_DIR=${CONFIG_DIR:-/var/config}
LOG_DIR=${LOG_DIR:-/var/log}
METRICS_URL=${METRICS_URL:-http://127.0.0.1:9100/metrics}
# diag-summary.sh, next to this script.
case $0 in
*/*) DIAG_SUMMARY_SH=${DIAG_SUMMARY_SH:-${0%/*}/diag-summary.sh} ;;
*) DIAG_SUMMARY_SH=${DIAG_SUMMARY_SH:-/etc/scripts/diag-summary.sh} ;;
esac

SECRET_KEYS="GPON_PLOAM_PASSWD LOID_PASSWD LOID_PASSWD_OLD USER_PASSWORD
SUSER_PASSWORD E8BDUSER_PASSWORD SUPER_PASSWORD MAC_KEY HW_FON_KEYWORD
OMCI_FIXED_ME"
SECRET_WORDS="PASS PWD PSK SECRET TOKEN KEY COMMUNITY CRED"
# HW_SERIAL_NO is the board serial of the stock hardware store (default
# 000000000002, "serialNumber" of the hardware settings): on a stick that
# keeps the factory value it is a serial of its own, made of the first bytes
# of the ELAN MAC or a date and a counter, so it names the unit as the MAC
# does. A value that is only zeros and at most one other digit, the factory
# default, is not an identity and is left as it is.
IDENT_KEYS="GPON_SN ELAN_MAC_ADDR LOID LOID_OLD HW_SERIAL_NO"
# More keys that hold a MAC of the stick, which the config store writes
# without a fixed spelling: MacAddr (the WAN entry, the base MAC plus one,
# twelve hex digits run together), macAddr (each EPON_LLID_TBL entry, the
# base MAC and the next ones, in groups of four digits) and the WLAN MAC.
# A value in one of them is masked when it is MAC-shaped (twelve hex digits
# with or without : - . separators) and is neither all zeros nor all ones;
# any other value is left alone. MAC_DERIVED MACs after the ELAN one are
# masked too: the stock store derives the LLID and WAN MACs from it by
# counting up, and writes eight LLID entries.
# A value in one of those keys, or in ELAN_MAC_ADDR, can also be longer than
# one MAC (#530: the stock store writes 16 bytes for an LLID macAddr, two
# MACs and the start of a third). Twelve hex digits followed by more, with
# any separators, is masked whole, and every whole MAC inside it is masked
# wherever else it appears.
MAC_KEYS="WLAN_MAC_ADDR MacAddr macAddr"
MAC_DERIVED=7
# Keys that hold a MAC vendor prefix (the OUI, three comma separated bytes in
# the stock store). Their value is masked in the config copies and is not on
# the scrub list: it is short and is also just three small numbers.
OUI_KEYS="OUI RTK_DEVID_OUI"
# Below SHORT_LEN characters a value is scrubbed as a whole token only: as
# text, where no letter or digit touches it on either side, and as hex,
# where no hex digit does. A short value is often a word or a piece of one
# (the factory USER_PASSWORD is "user", inside "userland"), and its hex
# spelling, 14 digits at most, can sit inside the hex of a register dump;
# a substring scrub there mangles the file and, by the hole it leaves,
# tells the reader the value. From eight characters on, an accidental
# match is unlikely: few words in logs, paths and names are that long, and
# the hex spelling (16 digits) is wider than any register word printed.
SHORT_LEN=8
# ONU-G, ONU2-G, PPTP Ethernet UNI, MAC bridge service profile and port,
# VLAN tagging filter, 802.1p mapper, T-CONT, ANI-G, GEM interworking TP,
# GEM port network CTP, priority queue, traffic scheduler, traffic
# descriptor, multicast GEM interworking TP, multicast operations profile
# and subscriber config, VEIP, extended VLAN tagging operation, the
# (non-extended) VLAN tagging operation configuration data (78), and the
# private classes some vendor firmware acts on and omcid only stores: 245
# (default mode), 248 and 249 (WAN connections, with their VLANs; the
# credentials and addresses of 249 are masked in a dump) and 65282
# (multicast tag strip).
OMCI_CLASSES="256 257 11 45 47 78 84 130 262 263 266 268 277 278 280 281 309 310 329 171 245 248 249 65282"
GPON_PROC_DIR=${GPON_PROC_DIR:-/proc/odi_gpon}
RAMLOG_PREV=${RAMLOG_PREV:-/proc/odi_ramlog_prev}
# Where rss.txt reads /proc/PID/status from, and mtd.txt and cpuinfo.txt their
# files; the test points it at a fixture.
PROC_DIR=${PROC_DIR:-/proc}
PONQ_BASE=0xf020a8	# PONQ_COUNT_MASK +0, through +328 (docs/SWITCH.md)
PONQ_WORDS=329
# DSF_LOS_SETUP: which loss-of-signal sources count, their polarity, and the live
# state (bit 8 the optics LOS, bit 10 the clock LOS), read in the same diag run.
DSF_LOS_SETUP=0x701040
# Counters and peaks no driver collects, address and words, read last in the
# diag run of pon/diag.txt (docs/SWITCH.md, "Counters read by the bundle").
# diag-summary.sh takes its omci frames, downstream and upstream lines from
# them. The OMCI words stay last: /proc/odi_omci is read right after.
COUNTER_REGS="0xf0a060 2
0xf0a100 1
0x23100 1
0x2d028 4
0x1c098 2
0x706000 1
0x703000 1
0x329b8 6"
# The one-time-programmed words that say whether this chip wants corrections
# at boot (docs/SWITCH.md, "Chip corrections"). Each is asked for by a write
# of its number with bit 16 (read) to FUSE_READ_CMD 0x1c, never bit 17 (write),
# and answered in 0x20. Only the boot steps write 0x1c besides this.
FUSE_WORDS="0 1 2"
# The idle bytes in the grants of T-CONT 0 to 16, two words each, low first.
# A read clears them and nothing else does, not even a boot: the first read
# can be garbage, so it is dropped, and only the second goes into the bundle.
IDLE_REGS="0x706c00 34"
# The words that say how the pins are set up, for a board that is not the
# reference one: PIN_GPIO_SELECT, the SFP slave control and IO_MODE_ENABLE.
# The host-side SFP EEPROM, while it is on (the default), reads all three every
# second (odi_sfp_mirror.c), so reading them changes nothing.
BOARD_REGS="0x48 0x2ac 0x23018"
# The files in the config store where the stock firmware keeps a laser
# calibration. Only whether each is there is recorded, never what is in it.
CALIB_FILES="rtl-3320-backup.bin bosa_calibrate.bin europa.data rtl8290b.data"
# The A2h pages whose upper half module/ dumps, in this order: 2 and 3 first,
# they carry the laser driver identity and state.
I2C_PAGES="2 3 0 4 5 6"

full=0
if [ "$1" = --full ]; then
	full=1
	shift
fi
out=${1:-/tmp/odi-diag.tar.gz}
# A bundle killed with SIGKILL runs no trap and leaves its work directory in
# RAM, with nothing redacted in it yet. A bundle holds a lock on its own
# directory (fd 8, which its commands inherit) until it and they are gone, so
# one that can be locked here has no owner and is removed. The pattern is what
# mktemp makes below: it does not match odi-diag.tar.gz. An empty one is left,
# it may be of a bundle that has not taken its lock yet.
c='[A-Za-z0-9]'
for d in /tmp/odi-diag.$c$c$c$c$c$c; do
	[ ! -L "$d" ] && [ -d "$d/odi-diag" ] && flock -n "$d" rm -rf "$d"
done
work=$(mktemp -d /tmp/odi-diag.XXXXXX) || { echo "diag-bundle: cannot create a work directory in /tmp" >&2; exit 1; }
b=$work/odi-diag
exec 8< "$work"
flock -n 8
mkdir "$b"
# restore_page is set while the module section has a page selected that
# is not the one it found (below): an exit then puts that page back.
restore_page=
# The archive while tar writes it: a bundle stopped then leaves no part of it.
part=
cleanup() {
	[ -n "$restore_page" ] && timeout "$STEP_TIMEOUT_S" i2cset -y 0 0x51 0x7f "$restore_page" 2>/dev/null
	rm -rf "$work" ${part:+"$part"}
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM

fail() { echo "diag-bundle: $*" >&2; rm -f "$out"; exit 1; }

manifest() { printf '%-4s %8s  %s\n' "$1" "$2" "$3" >> "$b/MANIFEST.txt"; }
# withhold NAME WHY: NAME leaves the bundle, and its MANIFEST line says why
# instead of what was collected.
withhold() {
	rm -f "$b/$1"
	awk -v n="$1" '$3 != n' "$b/MANIFEST.txt" > "$work/manifest.tmp" &&
		cat "$work/manifest.tmp" > "$b/MANIFEST.txt" ||
		fail "cannot update MANIFEST.txt"
	rm -f "$work/manifest.tmp"
	manifest - - "$1 (withheld: $2)"
}
size_of() { wc -c < "$1" 2>/dev/null | tr -d ' '; }

# step NAME CMD ARGS...: run CMD under timeout into odi-diag/NAME, and
# return its status.
# fd 9 is closed for the command: it is the page lock of module_pages, and the
# busybox timeout watcher would keep it held for up to a second after the
# command exits, so a bundle started right after would find the lock taken.
step() {
	name=$1
	shift
	timeout "$STEP_TIMEOUT_S" "$@" > "$b/$name" 2>&1 9>&-
	rc=$?
	manifest "$rc" "$(size_of "$b/$name")" "$name"
	return "$rc"
}

# grab NAME FILE [CMD ARGS...]: copy one file, or /proc entry, through CMD
# (cat), bounded like a command.
grab() {
	gn=$1 gf=$2
	shift 2
	[ $# -gt 0 ] || set -- cat
	if [ -e "$gf" ]; then
		step "$gn" "$@" "$gf"
	else
		manifest - - "$gn (absent: $gf)"
	fi
}

{
	echo "odi-oss diagnostics bundle"
	echo "created (stick clock, UTC): $(date -u '+%Y-%m-%d %H:%M:%S')"
	echo "uptime: $(cut -d' ' -f1 /proc/uptime 2>/dev/null) s"
	echo "redacted keys: $(echo "$SECRET_KEYS" | tr '\n' ' ')and any key containing: $SECRET_WORDS"
	if [ "$full" = 1 ]; then
		echo "identity: kept (--full): $IDENT_KEYS, the serial, the MACs, the module serial and date code, the SSH key fingerprints"
	else
		echo "identity: masked: $IDENT_KEYS, the serial, the MACs, the module serial and date code, the SSH key fingerprints; in the config copies, $OUI_KEYS"
	fi
	echo
	echo "rc      bytes  file"
} > "$b/MANIFEST.txt"

# The scrub finds whole values, so a line cut in the middle of one would go out
# with the rest of it. The previous boot ramlog has two such places, one per
# page: crash-log.sh lines leaves both lines out.
grab ramlog_prev.txt "$RAMLOG_PREV" sh "$CRASH_LOG_SH" lines
# The log of the last series of crashes, from the config partition, cut lines
# already left out. A file that does not unpack whole is withheld: a line cut
# there could hold half a value.
if [ -f "$CONFIG_DIR/crash-log.gz" ]; then
	step crash_log.txt gzip -dc "$CONFIG_DIR/crash-log.gz" ||
		withhold crash_log.txt "crash-log.gz did not unpack"
else
	manifest - - "crash_log.txt (absent)"
fi
step dmesg.txt dmesg
step syslog.txt logread
grab odi-build.txt /etc/odi-build
grab version.txt /etc/version
for f in watchdog_flag userland_ok clients; do
	grab "odi_wdt_$f.txt" "/proc/odi_wdt/$f"
done
step uptime.txt uptime
grab meminfo.txt /proc/meminfo
grab mounts.txt /proc/mounts
grab cmdline.txt /proc/cmdline
grab mtd.txt "$PROC_DIR/mtd"
grab cpuinfo.txt "$PROC_DIR/cpuinfo"
for a in $BOARD_REGS; do
	echo "register get $a 1"
done | timeout "$STEP_TIMEOUT_S" diag > "$b/board-regs.txt" 2>&1
manifest "$?" "$(size_of "$b/board-regs.txt")" board-regs.txt
step board-files.txt sh -c 'd=$1; shift
for f; do
	if [ -e "$d/$f" ]; then echo "$f present"; else echo "$f absent"; fi
done' sh "$CONFIG_DIR" $CALIB_FILES
step ps.txt ps
step df.txt df

# rss.txt: the resident memory of each process, largest first, from
# /proc/PID/status (busybox ps shows only VSZ). One RSS that grows between
# two bundles is what /proc/meminfo alone cannot point at (#465). Kernel
# threads have no VmRSS and are left out. The name is the rest of the Name:
# line, so a name with a blank in it stays whole. The loop is one step, so
# STEP_TIMEOUT_S bounds it and MANIFEST.txt has the status of the sort.
RSS_AWK='$1 == "Name:" { sub(/^Name:[ \t]*/, ""); n = $0 } $1 == "VmRSS:" { r = $2 }
	END { if (r != "") printf "%8s kB  %6s  %s\n", r, pid, n }'
step rss.txt sh -c 'for d in "$1"/[0-9]*; do
	[ -r "$d/status" ] || continue
	awk -v pid="${d##*/}" "$2" "$d/status" 2>/dev/null
done | sort -rn' sh "$PROC_DIR" "$RSS_AWK"

: > "$b/nv.txt"
for v in sw_active sw_commit sw_tryactive sw_version0 sw_version1; do
	for verb in getenv fallback; do
		printf '%s %s: ' "$verb" "$v" >> "$b/nv.txt"
		timeout "$STEP_TIMEOUT_S" nv "$verb" "$v" >> "$b/nv.txt" 2>&1 || echo "(rc $?)" >> "$b/nv.txt"
	done
done
manifest - "$(size_of "$b/nv.txt")" nv.txt

timeout "$METRICS_TIMEOUT_S" wget -q -O - "$METRICS_URL" > "$b/metrics.txt" 2>&1
manifest "$?" "$(size_of "$b/metrics.txt")" metrics.txt

# host-link.txt: the host SerDes mode (HOST_SERDES) and the host-port
# auto-negotiation (HOST_AUTONEG): the state host-serdes.sh and
# host-autoneg.sh keep (a trial, the boot fallback), the safe mode (this
# boot, the record, the boot count), then the words that decide the host link: the PCS
# control word (HOST_FIBER_CTRL), the port ability the link runs with, the
# forced-ability pair of port 0, the host SerDes lane's control and
# in-band negotiation words, the words the SerDes modes differ in, and in
# Fiber 1G the two configuration words of the auto-negotiation and the lane
# state. All read before on a running stick.
{
	echo "# host-serdes.sh status"
	timeout "$STEP_TIMEOUT_S" sh "$HOST_SERDES_SH" status 2>&1
	echo "# host-autoneg.sh status"
	timeout "$STEP_TIMEOUT_S" sh "$HOST_AUTONEG_SH" status 2>&1
	echo "# safe-mode.sh status"
	timeout "$STEP_TIMEOUT_S" sh "$SAFE_MODE_SH" status 2>&1
	echo "# HOST_FIBER_CTRL 0x21c00, PORT_ABILITY(0) 0x198, PORT_FORCE_SELECT(0) 0x1b4, PORT_FORCE_ABILITY(0) 0x180,"
	echo "# HOST_SERDES_MODE 0x214 (bit 17: the host lane receiver is in sync; bits 4:0 the lane mode, 4 = 1000BASE-X),"
	echo "# HOST_LANE_AN_CTRL 0x21808 (bit 8 forces in-band negotiation of the host lane, bit 9 the forced value, 0 = off)"
	echo "# SerDes pages, one word each, read-only: 0x214 host SerDes mode (bit 17 = in sync), 0x110 host port,"
	echo "# 0x21500 RX enable, 0x2160x 0x2161x 0x2166x 0x2168x 0x2169x 1.25G page, 0x2170x 0x2171x 0x2176x 3.125G page,"
	echo "# 0x215bx 0x215e4 analog, 0x21c04 fiber word 2, 0x22e4c"
	echo "# Fiber 1G: 0x21c10 our config word, 0x21c14 the one received from the router, 0x21a74 lane state"
	echo "# (0x111 = signal, link and sync; 0x100 = signal only), 0x21a00 symbol errors (low 16 bits)"
	for a in 0x21c00 0x198 0x1b4 0x180 0x214 0x21808 0x110 0x21500 0x21600 0x2160c 0x21618 0x2166c \
		0x21680 0x2168c 0x21698 0x21700 0x2170c 0x21718 0x2176c 0x215b4 0x215b8 0x215bc 0x215e4 \
		0x21c04 0x22e4c 0x21c10 0x21c14 0x21a74 0x21a00; do
		echo "register get $a 1"
	done | timeout "$STEP_TIMEOUT_S" diag 2>&1
} > "$b/host-link.txt"
manifest - "$(size_of "$b/host-link.txt")" host-link.txt

# pon/: the GPON and OMCI state. One diag run reads it all, batched on
# stdin; omcli asks omcid one question per run.
mkdir "$b/pon"
# The transceiver reads are the ones the exporter makes on every scrape;
# SUMMARY.txt takes the optics from them.
# 0x16000 and 0x16004 describe the last packet the classifier saw, so they
# are sampled a few times, spread between the other reads.
last_cf="register get 0x16000 2"
idle_read() { echo "register get $IDLE_REGS" | timeout "$STEP_TIMEOUT_S" diag 2>&1; }
uptime_s() { cut -d' ' -f1 /proc/uptime 2>/dev/null; }
idle_read > /dev/null
idle_rc=$?
idle_from=$(uptime_s)
printf '%s\n' "gpon get onu-state" "gpon get alarm-status" "gpon get flows" "$last_cf" \
	"mib dump counter port all" "$last_cf" "register get $PONQ_BASE $PONQ_WORDS" "register get $DSF_LOS_SETUP 1" \
	"pon get transceiver rx-power" "$last_cf" "pon get transceiver tx-power" \
	"pon get transceiver temperature" "$last_cf" "pon get transceiver bias-current" \
	"pon get transceiver voltage" "$(for i in $FUSE_WORDS; do
		echo "register set 0x1c 0x1000$i"
		echo "register get 0x20 1"
	done)" "$(echo "$COUNTER_REGS" | sed 's/^/register get /')" |
	timeout "$STEP_TIMEOUT_S" diag > "$b/pon/diag.txt" 2>&1
diag_rc=$?
grab pon/odi_omci.txt /proc/odi_omci

# The PLOAM ring prints ten bytes of each message body. Withheld always:
# Password (us 0x02) and Encryption_Key (us 0x05). Withheld unless --full,
# for the serial number in them: Serial_Number_ONU (us 0x01), Acknowledge
# (us 0x09, it echoes a downstream message), Serial_Number_Mask (ds 0x02),
# Assign_ONU-ID (ds 0x03) and Disable_Serial_Number (ds 0x06, 0x81). The
# PON identifier of a PON-ID (ds 0x15, content bytes 2 to 8) names the OLT
# port, so unless --full it is xx there and MASKED on the pon_id line of
# status; the class and TOL stay.
# drops (the records around each drop out of O5) has PLOAM types and
# ONU-IDs only, never a body, so it is copied as it is.
for f in status counters flows ploam drops cam ponq classifier; do
	if [ -e "$GPON_PROC_DIR/$f" ]; then
		timeout "$STEP_TIMEOUT_S" cat "$GPON_PROC_DIR/$f" > "$work/gpon-$f.raw" 2>&1
		rc=$?
		if [ "$f" = ploam ]; then
			awk -v full="$full" '
			$2 ~ /^(us|ds)$/ && $3 == "onu_id" && $5 == "type" && $7 == "content" {
				t = $2 " " $6
				if (t == "us 0x02" || t == "us 0x05" ||
				    (!full && (t == "us 0x01" || t == "us 0x09" || t == "ds 0x02" ||
					       t == "ds 0x03" || t == "ds 0x06" || t == "ds 0x81"))) {
					sub(/content .*/, "content (withheld)")
				} else if (!full && t == "ds 0x15" && NF >= 17) {
					for (i = 9; i <= 15; i++)
						$i = "xx"
				}
			}
			{ print }' "$work/gpon-$f.raw" > "$b/pon/odi_gpon-$f.txt"
		elif [ "$f" = status ] && [ "$full" = 0 ]; then
			sed 's/^\(pon_id .* id \)[0-9a-f]*/\1MASKED/' "$work/gpon-$f.raw" > "$b/pon/odi_gpon-$f.txt"
		else
			cp "$work/gpon-$f.raw" "$b/pon/odi_gpon-$f.txt"
		fi
		manifest "$rc" "$(size_of "$b/pon/odi_gpon-$f.txt")" "pon/odi_gpon-$f.txt"
	else
		manifest - - "pon/odi_gpon-$f.txt (absent: $GPON_PROC_DIR/$f)"
	fi
done

# ok once omcid gave the SIP secret list (empty or not).
sip_list=missing
if step pon/omcli_state.txt omcli state; then
	for c in provision flows tcont check conn vlan services; do
		step "pon/omcli_$c.txt" omcli "$c"
	done
	# The phone lines an OLT provisioned, in the view that masks the number,
	# the display name and the login like the serial and never prints a
	# password. The secrets themselves go to the scrub list, below, so a
	# careless log line cannot give them away either.
	step pon/omcli_voip.txt omcli voip
	# omcli answers 0 with nothing to list when no voice is provisioned;
	# anything else, a part of a list included, is no list.
	if timeout "$STEP_TIMEOUT_S" omcli voip --secrets-list > "$work/voip.secrets" 2>/dev/null; then
		sip_list=ok
	else
		rm -f "$work/voip.secrets"
	fi
	for c in $OMCI_CLASSES; do
		step "pon/omcli_mib_$c.txt" omcli mib "$c"
	done
	# Outside the bundle until its check below has passed: whatever fails
	# on the way leaves it out.
	timeout "$STEP_TIMEOUT_S" omcli frames --pcap "$work/omci.pcap" > "$work/frames.out" 2>&1
	frames_rc=$?
else
	manifest - - "pon/omcli_* (skipped: omcid did not answer omcli state)"
fi

# module/: the optics module on /dev/i2c-0 (docs/TOOLS.md), to tell which
# laser driver the stick has and what state its calibration is in. A0h
# whole and A2h as found come first, with no write at all.
mkdir "$b/module"
step module/a0.txt i2cdump -y 0 0x50
step module/a2.txt i2cdump -y 0 0x51

# The module serial, A0h bytes 68-83, as text: blank, NUL and 0xff are
# padding, anything else unprintable is dropped. It joins the identity
# below, and unless --full its 16 bytes are blanked in a0.txt, hex and
# ASCII, as XX and X (how i2cdump shows a byte it could not read): the
# dump splits it over two lines, where no scrub rule would find it. So are
# the date code, bytes 84-91, and the check byte at 95 (SFF-8472: a sum over
# bytes 64-94, so it would tell something of the blanked ones).
awk '
function h(c) { return index("0123456789abcdef", c) - 1 }
$1 == "40:" { for (i = 6; i <= 17; i++) s = s " " $i }
$1 == "50:" { for (i = 2; i <= 5; i++) s = s " " $i }
END {
	n = split(s, x, " ")
	for (i = 1; i <= n; i++) {
		if (x[i] !~ /^[0-9a-f][0-9a-f]$/)
			continue
		c = h(substr(x[i], 1, 1)) * 16 + h(substr(x[i], 2, 1))
		if (c > 32 && c < 127)
			v = v sprintf("%c", c)
		else if (c == 32 || c == 0 || c == 255)
			v = v " "
	}
	gsub(/^ +| +$/, "", v)
	if (v != "")
		print v
}' "$b/module/a0.txt" > "$work/module.serial"
if [ "$full" = 0 ]; then
	awk '
	# i2cdump: "40: " and 16 "hh ", three spaces, 16 ASCII characters.
	function blank(line, from, to,   j) {
		for (j = from; j <= to; j++) {
			line = substr(line, 1, 4 + 3 * j) "XX" substr(line, 7 + 3 * j)
			line = substr(line, 1, 55 + j) "X" substr(line, 57 + j)
		}
		return line
	}
	$1 == "40:" { $0 = blank($0, 4, 15) }
	$1 == "50:" { $0 = blank(blank($0, 0, 11), 15, 15) }
	{ print }' "$b/module/a0.txt" > "$work/a0.blank" && mv "$work/a0.blank" "$b/module/a0.txt" ||
		fail "scrub failed: cannot mask the module serial in module/a0.txt"
fi

# DUMP_BLANK_AWK IDENTS DUMP: DUMP is i2cdump output (a header, then
# "40: " and sixteen "hh " bytes, three spaces, sixteen ASCII characters), and
# IDENTS holds the identity values, one a line. Every byte of the dump that is
# part of a value of eight characters or more is blanked, as XX and X (how
# i2cdump shows a byte it could not read). A value is looked for as the bytes
# of its text in both cases, and, when it is a MAC (twelve hex digits, with or
# without separators), a serial of sixteen hex digits or four letters or
# digits and eight hex digits (the serial of /proc/odi_gpon/status and of
# the config), as the raw bytes a module stores them in. The dump is read as
# one run of bytes, so a value that crosses a line is found; a gap in the row
# labels ends the run, and an unread byte matches nothing. IDENTS is never
# empty here (an empty first file would be taken for the dump).
DUMP_BLANK_AWK='
function ishex(t) { return t != "" && t !~ /[^0-9a-fA-F]/ }
function texthex(t,   i, c, out) {
	out = ""
	for (i = 1; i <= length(t); i++) {
		c = substr(t, i, 1)
		if (!(c in ord))
			return ""
		out = out ord[c]
	}
	return out
}
# A pattern is a run of at least six bytes that is not one byte repeated: a
# serial of sixteen zeros (or ff) as a pattern would blank every long run of
# 00 or ff of a real dump, which is data, not an identity.
function add(p,   n, i, q, f) {
	if (length(p) < 12)
		return
	n = length(p) / 2
	f = substr(p, 1, 2)
	q = ""
	for (i = 0; i < n; i++)
		q = q f
	if (q != p)
		pat[++np] = p
}
function groups(b, n, sep,   i, o) {
	o = ""
	for (i = 1; i <= length(b); i += n)
		o = o (i > 1 ? sep : "") substr(b, i, n)
	return o
}
function h(c) { return index("0123456789abcdef", c) - 1 }
BEGIN { for (i = 32; i < 127; i++) ord[sprintf("%c", i)] = sprintf("%02x", i) }
FNR == 1 { fileno++ }
fileno == 1 {
	v = $0
	if (length(v) < 8)
		next
	add(texthex(v)); add(texthex(toupper(v))); add(texthex(tolower(v)))
	b = tolower(v)
	gsub(/[:.-]/, "", b)
	if (length(b) == 12 && ishex(b)) {
		add(b)
		# The text spellings of a MAC that the scrub knows: either separator
		# in groups of two, any of the three in groups of four, both cases.
		for (sp = 1; sp <= 3; sp++) {
			sep = substr(":-.", sp, 1)
			if (sep != ".") {
				add(texthex(groups(b, 2, sep))); add(texthex(toupper(groups(b, 2, sep))))
			}
			add(texthex(groups(b, 4, sep))); add(texthex(toupper(groups(b, 4, sep))))
		}
		add(texthex(toupper(b)))
	}
	if (length(v) == 16 && ishex(v))
		add(tolower(v))
	if (length(v) == 12 && ishex(substr(v, 5)) && texthex(substr(v, 1, 4)) != "") {
		add(texthex(substr(v, 1, 4)) tolower(substr(v, 5)))
		add(texthex(toupper(substr(v, 1, 4))) tolower(substr(v, 5)))
		add(texthex(tolower(substr(v, 1, 4))) tolower(substr(v, 5)))
		# The text spelling: vendor id as set or in one case, digits in either case.
		add(texthex(substr(v, 1, 4) tolower(substr(v, 5))))
		add(texthex(substr(v, 1, 4) toupper(substr(v, 5))))
		add(texthex(toupper(substr(v, 1, 4)) tolower(substr(v, 5))))
		add(texthex(tolower(substr(v, 1, 4)) toupper(substr(v, 5))))
	}
	next
}
/^[0-9a-f][0-9a-f]: / {
	row = h(substr($0, 1, 1)) * 16 + h(substr($0, 2, 1))
	if (nrows > 0 && row != lastrow + 16) {
		s = s "gg"
		npos++
	}
	lastrow = row
	nrows++
	rpos[NR] = npos
	for (j = 0; j < 16; j++) {
		t = substr($0, 5 + 3 * j, 2)
		s = s (ishex(t) ? tolower(t) : "zz")
	}
	npos += 16
	kind[NR] = 1
}
{ line[NR] = $0 }
END {
	for (k = 1; k <= np; k++) {
		start = 1
		while ((i = index(substr(s, start), pat[k])) > 0) {
			at = start + i - 1
			if (at % 2 == 1)
				for (q = (at - 1) / 2; q < (at - 1) / 2 + length(pat[k]) / 2; q++)
					mark[q] = 1
			start = at + 1
		}
	}
	for (n = 1; n <= NR; n++) {
		if (!(n in line))
			continue
		l = line[n]
		if (n in kind)
			for (j = 0; j < 16; j++)
				if ((rpos[n] + j) in mark) {
					l = substr(l, 1, 4 + 3 * j) "XX" substr(l, 7 + 3 * j)
					l = substr(l, 1, 55 + j) "X" substr(l, 57 + j)
				}
		print l
	}
}'

# The paged tables, in one short block: note A2h byte 127 (the page
# select), select each page in I2C_PAGES and read 127 back, since a chip
# can refuse a page and keep the one it had (a GN25L95 refuses 3), read
# the discriminators and dump the upper half of each page that took, then
# select the page as found again and read it back. The first failure ends
# the selects and goes straight to that restore; so does a signal, through
# the EXIT trap, which writes restore_page while it is set. The page
# select is the only write the kernel accepts on this bus (docs/TOOLS.md),
# and a flock keeps two bundles from interleaving their selects.
i2c() { timeout "$STEP_TIMEOUT_S" "$@" 2>&1 9>&-; }
# gn25l95_table2: with page 2 selected on a GN25L95, the words of its
# configuration table that set the modulation, decoded: ER_CTRL (0xa5; bit 0
# is the automatic extinction-ratio loop, which lowers the modulation while
# the power-control loop raises the bias to compensate), MOD_DAC (0xab-0xac,
# most significant byte first), MOD_LIMIT (0xaf, 0xff = none) and PERSIST
# (0xc7; 0x03 keeps register changes out of the module EEPROM). Meanings from
# another open implementation's measurements on this module. Reads only.
gn25l95_table2() {
	er=$(i2c i2cget -y 0 0x51 0xa5) || er=
	hi=$(i2c i2cget -y 0 0x51 0xab) || hi=
	lo=$(i2c i2cget -y 0 0x51 0xac) || lo=
	lim=$(i2c i2cget -y 0 0x51 0xaf) || lim=
	per=$(i2c i2cget -y 0 0x51 0xc7) || per=
	case $er in
	0x??) [ $((er & 1)) = 1 ] && loop=on || loop=off
		echo "  ER_CTRL (0xa5): $er, automatic extinction-ratio loop $loop" ;;
	*) echo "  ER_CTRL (0xa5): unread" ;;
	esac
	case $hi$lo in
	0x??0x??) printf '  MOD_DAC (0xab-0xac): 0x%02x%02x\n' "$hi" "$lo" ;;
	*) echo "  MOD_DAC (0xab-0xac): unread" ;;
	esac
	case $lim in
	0xff) echo "  MOD_LIMIT (0xaf): 0xff, no limit" ;;
	0x??) echo "  MOD_LIMIT (0xaf): $lim" ;;
	*) echo "  MOD_LIMIT (0xaf): unread" ;;
	esac
	case $per in
	0x03) echo "  PERSIST (0xc7): 0x03, register changes stay out of the EEPROM" ;;
	0x??) echo "  PERSIST (0xc7): $per, register changes are copied to the EEPROM" ;;
	*) echo "  PERSIST (0xc7): unread" ;;
	esac
}

module_pages() {
	flock -n 9 || { echo "page work skipped: no page lock (another bundle is selecting pages, or flock failed)"; return 1; }
	p0=$(i2c i2cget -y 0 0x51 0x7f) || { echo "page select (A2h byte 127): unreadable: $p0"; return 1; }
	case $p0 in
	0x[0-9a-f][0-9a-f]) ;;
	*) echo "page select (A2h byte 127): unexpected: $p0"; return 1 ;;
	esac
	echo "page select (A2h byte 127) as found: $p0"
	restore_page=$p0
	for p in $I2C_PAGES; do
		i2c i2cset -y 0 0x51 0x7f "$p" > "$work/i2c.out" || { echo "select $p: failed: $(cat "$work/i2c.out")"; break; }
		got=$(i2c i2cget -y 0 0x51 0x7f) || { echo "select $p: read back failed: $got"; break; }
		if [ "$got" != "$(printf '0x%02x' "$p")" ]; then
			echo "select $p: reads back $got, did not take: page $p not shown"
			continue
		fi
		echo "select $p: reads back $got, page $p shown"
		case $p in
		2)
			for r in 0xa0 0x80 0xdc; do
				v=$(i2c i2cget -y 0 0x51 "$r") || v="failed: $v"
				echo "  page 2 byte $r: $v"
				[ "$r" = 0xa0 ] && id=$v
			done
			case $id in
			0x6a)
				echo "  laser driver: Semtech GN25L95 (page 2 byte 0xa0 = 0x6a)"
				gn25l95_table2
				;;
			0x??) echo "  laser driver: not a GN25L95 (page 2 byte 0xa0 is not 0x6a)" ;;
			*) echo "  laser driver: unknown (page 2 byte 0xa0 unread)" ;;
			esac
			;;
		3)
			v=$(i2c i2cget -y 0 0x51 0xf0) || v="failed: $v"
			echo "  page 3 byte 0xf0 (UX3320 INIT_STATE): $v"
			;;
		esac
		step "module/a2-p$p.txt" i2cdump -y -r 0x80-0xff 0 0x51 || break
	done
	i2c i2cset -y 0 0x51 0x7f "$restore_page" > "$work/i2c.out" || { echo "restore $restore_page: failed: $(cat "$work/i2c.out")"; return 1; }
	got=$(i2c i2cget -y 0 0x51 0x7f) || { echo "restore $restore_page: read back failed: $got"; return 1; }
	echo "page select restored: wrote $restore_page, reads back $got"
	[ "$got" = "$restore_page" ] || return 1
	restore_page=
}
module_pages > "$b/module/chip.txt" 2>&1 9> /tmp/odi-diag-i2c.lock
manifest "$?" "$(size_of "$b/module/chip.txt")" module/chip.txt

# The second read of the idle bytes, now that the omcli and module steps have
# taken some seconds. pon/diag.txt is listed here, whole.
if [ "$idle_rc" = 0 ]; then
	echo "# 0x706c00: idle bytes in the grants from uptime $idle_from s to $(uptime_s) s"
	idle_read
else
	echo "# 0x706c00: not read, the read that clears it failed"
	(exit "$idle_rc")
fi >> "$b/pon/diag.txt" || diag_rc=$?
manifest "$diag_rc" "$(size_of "$b/pon/diag.txt")" pon/diag.txt

# /var/log: the tail of each file, newest lines being the ones that matter,
# within a total budget.
mkdir "$b/log"
left=$LOG_TOTAL_MAX
for f in "$LOG_DIR"/*; do
	[ -f "$f" ] || continue
	name=log/${f##*/}
	if [ "$left" -le 0 ]; then
		manifest - - "$name (skipped: LOG_TOTAL_MAX reached)"
		continue
	fi
	n=$LOG_FILE_MAX
	[ "$n" -gt "$left" ] && n=$left
	if [ "$(size_of "$f")" -gt "$n" ]; then
		# Without the first line, which the cut left in pieces.
		step "$name" sh -c 'tail -c "$1" "$2" | sed 1d' sh "$n" "$f"
	else
		step "$name" cat "$f"
	fi
	left=$((left - $(size_of "$b/$name")))
done

# The config store, redacted by key. Each secret value found is also kept
# (outside the bundle) for the scrub below.
secrets=$work/secrets
: > "$secrets"
redact() {  # redact SRC DST
	# The key list on one line: a BSD awk refuses a -v value with a
	# newline in it, and the copy would then not be written at all.
	awk -v keys="$(printf '%s' "$SECRET_KEYS" | tr '\n' ' ')" -v words="$SECRET_WORDS" -v secrets="$secrets" \
		-v ouikeys="$([ "$full" = 1 ] || echo "$OUI_KEYS")" '
	function secret(name,   i, n, w) {
		if (index(" " keys " ", " " name " "))
			return 1
		n = split(words, w, " ")
		for (i = 1; i <= n; i++)
			if (index(toupper(name), w[i]))
				return 1
		return 0
	}
	function oui(name) { return index(" " ouikeys " ", " " name " ") }
	# The five entities xmlconfig writes, &amp; last (cs_value, rcs-lib.sh).
	function dec(v) {
		gsub(/&quot;/, "\"", v); gsub(/&apos;/, "\047", v)
		gsub(/&lt;/, "<", v); gsub(/&gt;/, ">", v); gsub(/&amp;/, "\\&", v)
		return v
	}
	BEGIN { gsub(/[ \t\n]+/, " ", keys) }
	# <Value Name="KEY" Value="value"/>, the xmlconfig line.
	match($0, /Name="[^"]*"/) {
		name = substr($0, RSTART + 6, RLENGTH - 7)
		if (secret(name) && match($0, /Value="[^"]*"/)) {
			val = substr($0, RSTART + 7, RLENGTH - 8)
			if (val != "") {
				print val >> secrets
				# As omcid and the logs see it, too (cfgstore.c).
				if (dec(val) != val)
					print dec(val) >> secrets
				$0 = substr($0, 1, RSTART - 1) "Value=\"REDACTED\"" substr($0, RSTART + RLENGTH)
			}
		} else if (oui(name) && match($0, /Value="[^"]+"/)) {
			$0 = substr($0, 1, RSTART - 1) "Value=\"MASKED\"" substr($0, RSTART + RLENGTH)
		}
		print
		next
	}
	# KEY=value, the odi.conf line.
	/^[A-Za-z_][A-Za-z0-9_]*=/ {
		eq = index($0, "=")
		name = substr($0, 1, eq - 1)
		val = substr($0, eq + 1)
		if (secret(name) && val != "") {
			print val >> secrets
			$0 = name "=REDACTED"
		} else if (oui(name) && val != "") {
			$0 = name "=MASKED"
		}
	}
	{ print }' "$1" > "$2"
}
mkdir "$b/config"
for f in lastgood.xml lastgood_hs.xml odi.conf config-reseeded; do
	if [ -f "$CONFIG_DIR/$f" ]; then
		# A copy that fails can leave its secrets off the scrub list.
		redact "$CONFIG_DIR/$f" "$b/config/$f" || fail "scrub failed: cannot redact config/$f"
		manifest 0 "$(size_of "$b/config/$f")" "config/$f (redacted)"
	else
		manifest - - "config/$f (absent)"
	fi
done
# The web UI password: never collected, but scrubbed if a log quoted it.
if [ -f /etc/config/confd.auth ]; then
	cut -d: -f2- /etc/config/confd.auth > "$work/auth.pw" || fail "scrub failed: cannot read confd.auth"
	head -n 1 "$work/auth.pw" >> "$secrets" || fail "scrub failed: cannot list the web UI password"
	rm -f "$work/auth.pw"
fi

# The SIP credentials an OLT provisioned over OMCI (password, login, number,
# display name; and any login inside a server URL): one per line from omcli,
# scrubbed from every file like a secret of the config store. Only what
# omcli printed in full, a line at a time, is taken.
if [ -s "$work/voip.secrets" ]; then
	cat "$work/voip.secrets" >> "$secrets" || fail "scrub failed: cannot list the SIP secrets"
fi
# No list: phone lines off (OMCI_POTS_PORTS absent or 0, as omcid reads
# it: the first line for the key wins, as in flash and cfgstore.c) means
# no SIP credentials exist to scrub. Otherwise the files a
# careless log line could carry one into are withheld, not shipped.
sip_why=
if [ "$sip_list" = missing ]; then
	pots=$(sed -n 's/^OMCI_POTS_PORTS=//p' "$CONFIG_DIR/odi.conf" 2>/dev/null | head -n 1)
	case $pots in
	'' | 0) manifest - - "SIP secrets: no list from omcid; OMCI_POTS_PORTS is off, none to scrub" ;;
	*)
		sip_why="omcid gave no SIP secret list, so they could not be scrubbed"
		echo "diag-bundle: $sip_why; the logs and the pcap are left out" >&2
		for x in "$b"/log/*; do
			[ -f "$x" ] && withhold "log/${x##*/}" "$sip_why"
		done
		for x in syslog.txt dmesg.txt ramlog_prev.txt crash_log.txt; do
			[ -f "$b/$x" ] && withhold "$x" "$sip_why"
		done
		;;
	esac
fi

# The identity: the IDENT_KEYS values from the config store, the serial in
# /proc/odi_gpon/status (16 hex digits; its first four bytes are the vendor
# id, so it is also turned into the text spelling the config uses), the MAC of
# every interface, and the module serial from A0h. Collected even with
# --full, which only skips the rules.
idents=$work/idents
: > "$idents"
# The values longer than one MAC, one spelling a line.
longmacs=$work/longmacs
: > "$longmacs"
for f in lastgood.xml lastgood_hs.xml odi.conf; do
	[ -f "$CONFIG_DIR/$f" ] || continue
	awk -v keys="$IDENT_KEYS" -v mkeys="$MAC_KEYS" -v nder="$MAC_DERIVED" -v longf="$longmacs" '
	# V as one run of lowercase hex when it is MAC-shaped and neither all
	# zeros nor all ones, else "".
	function macbits(v,   b) {
		b = tolower(v)
		gsub(/[:.-]/, "", b)
		if (length(b) != 12 || b ~ /[^0-9a-f]/ || b ~ /^0+$/ || b ~ /^f+$/)
			return ""
		return b
	}
	# B plus K, twelve hex digits, wrapping at 2^48.
	function plus(b, k,   i, d, out, c) {
		c = k
		out = ""
		for (i = 12; i >= 1; i--) {
			d = index("0123456789abcdef", substr(b, i, 1)) - 1 + c
			c = int(d / 16)
			out = substr("0123456789abcdef", d % 16 + 1, 1) out
		}
		return out
	}
	function mackey(name) {
		return index(" " mkeys " ", " " name " ") || name == "ELAN_MAC_ADDR"
	}
	# V as one run of lowercase hex when it holds more than one MAC and is
	# not all zeros or all ones, else "". Anything but a letter or a digit
	# is a separator.
	function longbits(v,   b) {
		b = tolower(v)
		gsub(/[^0-9a-z]/, "", b)
		if (length(b) <= 12 || b ~ /[^0-9a-f]/ || b ~ /^0+$/ || b ~ /^f+$/)
			return ""
		return b
	}
	function groups(b, n, sep,   i, o) {
		o = ""
		for (i = 1; i <= length(b); i += n)
			o = o (i > 1 ? sep : "") substr(b, i, n)
		return o
	}
	# The whole value goes to the long list in its spellings; each whole MAC
	# in it goes to the identity list, which gives it all of its own.
	function longmac(name, v, b,   i, s, sep, c, k) {
		print v >> longf
		print b >> longf
		for (s = 1; s <= 4; s++) {
			sep = substr(":-. ", s, 1)
			print groups(b, 2, sep) >> longf
			print groups(b, 4, sep) >> longf
		}
		for (i = 1; i + 11 <= length(b); i += 12) {
			c = substr(b, i, 12)
			if (c !~ /^0+$/ && c !~ /^f+$/) {
				print c
				if (i == 1 && name == "ELAN_MAC_ADDR")
					for (k = 1; k <= nder; k++)
						print plus(c, k)
			}
		}
	}
	function macs(name, v,   b, k) {
		if (!mackey(name))
			return
		b = longbits(v)
		if (b != "") {
			longmac(name, v, b)
			return
		}
		b = macbits(v)
		if (b == "")
			return
		print b
		if (name == "ELAN_MAC_ADDR")
			for (k = 1; k <= nder; k++)
				print plus(b, k)
	}
	function dec(v) {
		gsub(/&quot;/, "\"", v); gsub(/&apos;/, "\047", v)
		gsub(/&lt;/, "<", v); gsub(/&gt;/, ">", v); gsub(/&amp;/, "\\&", v)
		return v
	}
	BEGIN { gsub(/[ \t\n]+/, " ", keys); gsub(/[ \t\n]+/, " ", mkeys) }
	match($0, /Name="[^"]*"/) {
		name = substr($0, RSTART + 6, RLENGTH - 7)
		if (match($0, /Value="[^"]*"/)) {
			v = substr($0, RSTART + 7, RLENGTH - 8)
			if (index(" " keys " ", " " name " ") && v !~ /^0+[0-9]?$/ &&
			    !(mackey(name) && longbits(v) != "")) {
				print v
				if (dec(v) != v)
					print dec(v)
			}
			macs(name, v)
		}
		next
	}
	/^[A-Za-z_][A-Za-z0-9_]*=/ {
		eq = index($0, "=")
		name = substr($0, 1, eq - 1)
		if (index(" " keys " ", " " name " ") && substr($0, eq + 1) !~ /^0+[0-9]?$/ &&
		    !(mackey(name) && longbits(substr($0, eq + 1)) != ""))
			print substr($0, eq + 1)
		macs(name, substr($0, eq + 1))
	}' "$CONFIG_DIR/$f" >> "$idents" || fail "scrub failed: cannot list the identity in $f"
done
if [ -f "$work/gpon-status.raw" ]; then
	# A serial of one repeated digit (never written) is no identity, and as a rule
	# it would turn every run of that digit in the other files into MASKED.
	sed -n -e '/^sn 0\{16\}$/d' -e '/^sn f\{16\}$/d' -e 's/^sn \([0-9a-f]\{16\}\)$/\1/p' "$work/gpon-status.raw" > "$work/gpon.sn" ||
		fail "scrub failed: cannot read the serial in the GPON status"
	awk '
	function h(c) { return index("0123456789abcdef", c) - 1 }
	{
		print
		v = ""
		for (i = 1; i < 8; i += 2)
			v = v sprintf("%c", h(substr($0, i, 1)) * 16 + h(substr($0, i + 1, 1)))
		if (v ~ /^[A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9]$/)
			print v toupper(substr($0, 9))
	}' "$work/gpon.sn" >> "$idents" || fail "scrub failed: cannot list the serial in the GPON status"
fi
# A MAC that cannot be read is not collected either; grep says 1 when the
# file is empty.
cat /sys/class/net/*/address > "$work/macs" 2>/dev/null
grep -v -x -i -e '00:00:00:00:00:00' -e 'ff:ff:ff:ff:ff:ff' "$work/macs" >> "$idents"
[ "$?" -le 1 ] || fail "scrub failed: cannot list the MACs"
if [ -f "$work/module.serial" ]; then
	cat "$work/module.serial" >> "$idents" || fail "scrub failed: cannot list the module serial"
fi

# The pcap, before the lists go: withheld when a value it should not carry
# is in it as text (see the header). Same lower bound as the scrub.
pcap=$work/omci.pcap
pcap_ok=0
if [ -f "$pcap" ]; then
	manifest "$frames_rc" "$(size_of "$pcap")" pon/omci.pcap
	# Withheld too when the values cannot be listed or a check cannot run:
	# a value nobody looked for is not shown to be absent.
	why=$sip_why
	if [ -n "$why" ]; then
		:
	elif ! { cat "$secrets" && { [ "$full" = 1 ] || cat "$idents" "$longmacs"; }; } > "$work/pcap.list" ||
	   ! sort -u "$work/pcap.list" > "$work/pcap.values" ||
	   ! cat "$pcap" > /dev/null; then
		why="the check could not run"
	else
		# The loop ends 0 when every value was looked for, nonzero
		# when its list could not be opened.
		while IFS= read -r v; do
			[ "${#v}" -ge 3 ] || continue
			grep -q -F -e "$v" "$pcap"
			case $? in
			1) ;;
			0) why="a secret or identity value showed in it"; break ;;
			*) why="the check could not run"; break ;;
			esac
		done < "$work/pcap.values" || why="the check could not run"
	fi
	if [ -n "$why" ]; then
		withhold pon/omci.pcap "$why"
		rm -f "$pcap"
	else
		pcap_ok=1
	fi
	rm -f "$work/pcap.list" "$work/pcap.values"
elif [ -n "${frames_rc:-}" ]; then
	manifest "$frames_rc" - pon/omci.pcap
fi

# The scrub rules, as LENGTH TAB KIND TAB PATTERN TAB REPLACEMENT. They run
# longest first, so a value never loses a piece to a shorter one inside it.
# KIND is any (every occurrence), word (a whole token of text) or hex (a
# whole token of hex digits); see SHORT_LEN.
rules=$work/rules
: > "$rules"
# Every step from here to the scrub fails the bundle when it fails: a rule
# that was not written is a value that goes out as collected.
# An empty pattern is a helper (upper, lower, spaced) that failed. A tab
# would split the rule into the wrong columns and leave part of the value.
tab=$(printf '\t')
rule() {
	[ -n "$1" ] || fail "scrub failed: an empty rule"
	case $1 in *"$tab"*) fail "scrub failed: a value holds a tab" ;; esac
	printf '%d\t%s\t%s\t%s\n' "${#1}" "${3:-any}" "$1" "$2" >> "$rules" || fail "scrub failed: cannot write a rule"
}
# hexof VALUE: hx is VALUE in hex, two digits a byte. Checked, as tr hides
# an od that failed: a value would go without its hex rules.
hexof() {
	hx=$(printf '%s' "$1" | od -An -v -tx1 | tr -d ' \n')
	nb=$(printf '%s' "$1" | wc -c) || fail "scrub failed: cannot count a value"
	[ "${#hx}" -eq $((2 * nb)) ] || fail "scrub failed: cannot turn a value into hex"
	case $hx in *[!0-9a-f]*) fail "scrub failed: cannot turn a value into hex" ;; esac
}
# read_all LIST N: the loop over LIST read all its lines. A redirection
# that failed does not stop the shell, it skips the loop.
read_all() {
	lines=$(wc -l < "$1") || fail "scrub failed: cannot count ${1#"$work"/}"
	[ "$((lines))" = "$2" ] || fail "scrub failed: read $2 of $((lines)) lines of ${1#"$work"/}"
}
upper() { printf '%s' "$1" | tr 'a-z' 'A-Z'; }
lower() { printf '%s' "$1" | tr 'A-Z' 'a-z'; }
spaced() { printf '%s' "$1" | sed 's/../& /g; s/ $//'; }
# hexforms VALUE REPLACEMENT [KIND]: VALUE as hex, both cases, run together
# and space-separated (the kernel %ph spelling).
hexforms() {
	for x in "$1" "$(upper "$1")"; do
		rule "$x" "$2" "$3"
		[ "${#x}" -gt 2 ] && rule "$(spaced "$x")" "$2" "$3"
	done
}
# kinds VALUE: set tk and hk, the KIND of the text and of the hex rules.
kinds() {
	if [ "${#1}" -ge "$SHORT_LEN" ]; then
		tk=any hk=any
	else
		tk=word hk=hex
	fi
}

# Secrets: every value found, as text and as the hex of its bytes. Values
# shorter than three characters are redacted in the config copies above
# but not scrubbed from the rest: a two-character match would shred the
# logs and hide nothing worth hiding. Nor is a value made of one repeated
# character: the factory PLOAM password is twenty zeros, and scrubbing it
# replaced every run of zeros in the MIB dumps with REDACTED (seen in a
# reporter's bundle), while a password of all zeros is no secret to keep.
sort -u "$secrets" > "$work/secrets.sorted" || fail "scrub failed: cannot sort the secrets"
n=0
while IFS= read -r v; do
	n=$((n + 1))
	[ "${#v}" -ge 3 ] || continue
	first=${v%"${v#?}"}
	case "$v" in *[!"$first"]*) ;; *) continue ;; esac
	kinds "$v"
	rule "$v" REDACTED "$tk"
	hexof "$v"
	hexforms "$hx" REDACTED "$hk"
done < "$work/secrets.sorted"
read_all "$work/secrets.sorted" "$n"

# Identity, unless --full: MASKED. The serial and the MACs are never short,
# but the LOID is free text from the ISP and can be:
# a LOID of 1234 scrubbed as a substring would cut digits out of every
# counter, so it gets the whole-token rule of a short secret.
if [ "$full" = 0 ]; then
	sort -u "$idents" > "$work/idents.sorted" || fail "scrub failed: cannot sort the identity values"
	# The i2cdump files under module/: an identity value that sits in a dump
	# in any bytes, not only the serial at A0h 68-83 (a vendor area that
	# repeats the board serial or the MAC, a user area of A2h), is blanked
	# as XX and X like the module serial. A dump prints sixteen bytes a
	# line, so no rule of the scrub would find a value that crosses a line.
	for mf in "$b"/module/*.txt; do
		[ -f "$mf" ] && [ -s "$work/idents.sorted" ] || continue
		grep -q '^[0-9a-f][0-9a-f]: ' "$mf" || continue
		# busybox awk exits 0 when its output cannot be written (a full /tmp),
		# and the dump would be replaced by a cut one: the lines are counted
		# on both sides, the count made into a pipe, which cannot fill.
		awk "$DUMP_BLANK_AWK" "$work/idents.sorted" "$mf" > "$work/dump.blank" &&
			[ "$(wc -l < "$work/dump.blank")" = "$(wc -l < "$mf")" ] &&
			mv "$work/dump.blank" "$mf" ||
			fail "scrub failed: cannot mask identity values in module/${mf##*/}"
	done
	n=0
	while IFS= read -r v; do
		n=$((n + 1))
		[ "${#v}" -ge 3 ] || continue
		bare=$(printf '%s' "$v" | tr -cd 'A-Za-z0-9')
		kinds "$v"
		for x in "$v" "$(upper "$v")" "$(lower "$v")"; do
			rule "$x" MASKED "$tk"
		done
		hexof "$v"
		hexforms "$hx" MASKED "$hk"
		# A MAC: every separator, both cases.
		if printf '%s' "$bare" | grep -q -x '[0-9A-Fa-f]\{12\}'; then
			lo=$(lower "$bare")
			for sep in : -; do
				x=$(printf '%s' "$lo" | sed "s/../&$sep/g; s/$sep\$//")
				rule "$x" MASKED
				rule "$(upper "$x")" MASKED
			done
			rule "$lo" MASKED
			rule "$(upper "$lo")" MASKED
			# Groups of four digits (the EPON LLID table), with the
			# separators of the two-digit form and the dotted one.
			for sep in : - .; do
				x=$(printf '%s' "$lo" | sed "s/..../&$sep/g")
				x=${x%"$sep"}
				rule "$x" MASKED
				rule "$(upper "$x")" MASKED
			done
		fi
		# A serial in its text spelling, vendor id and eight hex digits,
		# which tools print with the two halves in different cases (omcli
		# state: vendor id as set, digits lowercase); and the hex spelling
		# of the PLOAM messages and /proc/odi_gpon/status.
		if printf '%s' "$v" | grep -q -x '[A-Za-z0-9]\{4\}[0-9A-Fa-f]\{8\}'; then
			vid=$(printf '%s' "$v" | cut -c1-4)
			for x in "$vid" "$(upper "$vid")" "$(lower "$vid")"; do
				rule "$x$(lower "${v#????}")" MASKED
				rule "$x$(upper "${v#????}")" MASKED
			done
			hexof "$vid"
			hexforms "$hx$(lower "${v#????}")" MASKED
		fi
	done < "$work/idents.sorted"
	read_all "$work/idents.sorted" "$n"
	# The values longer than one MAC. Longer than every MAC inside them, so
	# these rules run first and the value goes out as one mask. Their rules
	# are made by one awk rather than by rule and hexforms, which fork
	# several times a spelling: the eight LLID entries of a stock store, ten
	# spellings each, would add too much to the time of the bundle. Seven
	# rules a line: the value as written, upper and lower case, and its hex,
	# run together and spaced, in both cases.
	sort -u "$longmacs" > "$work/longmacs.sorted" || fail "scrub failed: cannot sort the long MAC values"
	n=$(sort -u "$longmacs" | wc -l) || fail "scrub failed: cannot count the long MAC values"
	awk '
	function rule(p) { printf "%d\tany\t%s\tMASKED\n", length(p), p }
	function hexrules(x,   i, o) {
		rule(x)
		o = substr(x, 1, 2)
		for (i = 3; i <= length(x); i += 2)
			o = o " " substr(x, i, 2)
		rule(o)
	}
	BEGIN { for (i = 1; i < 256; i++) ord[sprintf("%c", i)] = sprintf("%02x", i) }
	{
		if (index($0, "\t"))
			exit 1
		v = $0
		rule(v)
		rule(toupper(v))
		rule(tolower(v))
		h = ""
		for (i = 1; i <= length(v); i++) {
			c = substr(v, i, 1)
			if (!(c in ord))
				exit 1
			h = h ord[c]
		}
		hexrules(h)
		hexrules(toupper(h))
	}' "$work/longmacs.sorted" > "$work/longmacs.rules" || fail "scrub failed: cannot make the long MAC rules (a value holds a tab?)"
	# Counted into a pipe, as below: busybox sort and awk exit 0 on a full /tmp.
	[ "$(wc -l < "$work/longmacs.rules")" -eq $((7 * n)) ] || fail "scrub failed: the long MAC rules are not whole"
	cat "$work/longmacs.rules" >> "$rules" || fail "scrub failed: cannot write a rule"
fi

# README.md and SUMMARY.txt: the way into the bundle for someone who did
# not write it. Both are written here, before the scrub, so the scrub
# covers them like any other file. The summary reads only the files above.
readme() {
	img=$(sed -n 's/^image=//p' "$b/odi-build.txt" 2>/dev/null | head -n 1)
	if [ "$full" = 1 ]; then
		idline="NOT masked: this bundle was taken with --full and holds the serial number, the board serial, the MACs, the LOID, the module serial and date code and the SSH key fingerprints. Share it privately only."
	else
		idline="masked: the serial number, the board serial, the MACs, the LOID and the module serial read MASKED, as does the OUI setting in the config copies; in module/ the bytes of those values, and of the module date code and check byte, are XX; SSH key fingerprints read MASKED."
	fi
	sipline=
	[ -n "$sip_why" ] && sipline="- Left out: the logs and the pcap, because $sip_why. Fetch /var/log/omcid.log by hand if it is needed, and send it privately, never to a public issue."
	cat <<-EOF
	# odi-oss diagnostics bundle

	Image: ${img:-unknown}. Taken: $(date -u '+%Y-%m-%d %H:%M:%S') UTC by the stick clock.

	Start with SUMMARY.txt: one screen of facts taken from the files below.
	MANIFEST.txt lists every step, its exit status and its size; a step
	with a non-zero status did not get its data.

	## What is hidden

	- Secrets: every password and key in the config store reads REDACTED,
	  and the same values are scrubbed from the other files, as text and hex.
	- Identity: $idline
	- Not hidden: the ONU-ID, the Alloc-IDs, the ranging delay (eqd) and the
	  traffic counters, which can point to one line at the ISP.
	$sipline

	## Where to look

	| question | file |
	|---|---|
	| ONU state, alarms, GEM flows, port counters | pon/diag.txt, pon/odi_gpon-status.txt |
	| why the ONU left O5, LOS and LOF | dmesg.txt and syslog.txt, the event=onu_state, event=los and event=lof lines |
	| PLOAM messages and counts | pon/odi_gpon-ploam.txt |
	| OMCI: what the OLT provisioned, MIB resets | pon/omcli_*.txt, syslog.txt (event=mib_reset, event=unknown_me) |
	| optics: power, temperature, laser driver | pon/diag.txt (transceiver lines), module/ |
	| the previous boot, a watchdog reset | ramlog_prev.txt, odi_wdt_*.txt, nv.txt |
	| a crash from more than one boot ago | crash_log.txt |
	| the host link to the router, and when it dropped | host-link.txt; dmesg.txt and syslog.txt, the host port link lines |
	| the board: flash layout, CPU, pin setup, stock calibration files | mtd.txt, cpuinfo.txt, board-regs.txt, board-files.txt, cmdline.txt, module/ |
	| the classifier row the last packet hit | pon/diag.txt, the 0x00016000 lines, one sample each, two words. Measured on one line: a rule in row 128 showed as 0x180 in the first word (bits 7:0 the row), a rule in row 65 as 0x1ff with 0x41 (65) in the low byte of the second. 0x1ff alone does not mean that no rule matched: only 0x1ff with a second word of 0 went with a dropped frame |
	| fibre up but no service: does the OLT talk to the stick | SUMMARY.txt, omci frames; pon/diag.txt, the 0x000329b8 lines: OMCI frames dropped, sent, received, bytes sent, bytes received, CRC errors |
	| packets lost downstream | SUMMARY.txt, downstream; pon/diag.txt, the 0x00f0a060 line: dropped, errors |
	| upload slower than the plan | SUMMARY.txt, upstream; pon/diag.txt, the 0x00706c00 lines: the bytes granted by the OLT and not used, T-CONT 0 to 16, two words each, low word first, counted between the two uptimes on the line above them |
	| settings | config/ (redacted) |
	| services and their logs | log/, ps.txt |
	| memory: which process grew, a full /var | meminfo.txt, rss.txt, df.txt |

	The event lines are documented in docs/TOOLS.md of odi-oss, in the
	section "Link and provisioning events".

	## What the bundle cannot tell

	A report needs these from the person who took it:

	- the ISP, and the line type (GPON, the OLT vendor if known)
	- the router behind the stick, and how it connects (VLAN, PPPoE or DHCP)
	- what was changed, and when, and what was seen (no sync, drops, slow)
	- whether the stock firmware works on the same line
	EOF
}
readme > "$b/README.md"
manifest - "$(size_of "$b/README.md")" README.md
timeout "$STEP_TIMEOUT_S" sh "$DIAG_SUMMARY_SH" "$b" > "$b/SUMMARY.txt" 2>&1
manifest "$?" "$(size_of "$b/SUMMARY.txt")" SUMMARY.txt

# SSH key fingerprints, unless --full: dropbear logs the fingerprint of the
# key at each key login ("... with ssh-ed25519 key SHA256:<base64> from
# ..."), and of a host key it generates. They are no value this script can
# list, so they are masked by shape, before the value rules: a MAC rule that
# matched two bytes of an md5 form would otherwise break the shape. The md5
# and sha1!! forms are those of older dropbear releases, as in a stock log.
if [ "$full" = 0 ]; then
	find "$b" -type f > "$work/fp.files" || fail "scrub failed: cannot list the bundle"
	n=0
	while IFS= read -r f; do
		n=$((n + 1))
		grep -q -e 'SHA256:[A-Za-z0-9+/]' -e 'md5 [0-9a-fA-F][0-9a-fA-F]:' -e 'sha1!! [0-9a-fA-F][0-9a-fA-F]:' "$f" 2>/dev/null
		[ "$?" = 1 ] && continue
		sed -e 's|SHA256:[A-Za-z0-9+/][A-Za-z0-9+/=]*|SHA256:MASKED|g' \
			-e 's/md5 \([0-9a-fA-F][0-9a-fA-F]:\)\{1,\}[0-9a-fA-F]*/md5 MASKED/g' \
			-e 's/sha1!! \([0-9a-fA-F][0-9a-fA-F]:\)\{1,\}[0-9a-fA-F]*/sha1!! MASKED/g' \
			"$f" > "$work/fp.out" || fail "scrub failed: cannot mask the key fingerprints in ${f#"$work"/}"
		# A full /tmp can cut the output; the lines are counted on both sides.
		[ "$(awk 'END { print NR }' "$work/fp.out")" = "$(awk 'END { print NR }' "$f")" ] &&
			cat "$work/fp.out" > "$f" || fail "scrub failed: cannot mask the key fingerprints in ${f#"$work"/}"
	done < "$work/fp.files"
	read_all "$work/fp.files" "$n"
	rm -f "$work/fp.files" "$work/fp.out"
fi

# A token rule is plain POSIX BRE, no \b, \< or alternation: a bound is a
# character outside the class, kept by \1 and \2, or the start or end of
# the line, each its own command. A match takes its bounds with it, so of
# two tokens one character apart the first pass replaces only one and the
# second pass the other.
script=$work/scrub.sed
sort -u "$rules" > "$work/rules.u" || fail "scrub failed: cannot sort the rules"
sort -t "$tab" -k1,1nr "$work/rules.u" > "$work/rules.s" || fail "scrub failed: cannot sort the rules"
# busybox sort exits 0 with an empty file when a small output cannot be
# written (a full /tmp): no rules would then mean no scrub, and the bundle
# would go out as collected. The count is made into a pipe, which cannot fill.
nrules=$(sort -u "$rules" | wc -l) || fail "scrub failed: cannot count the rules"
[ "$((nrules))" = "$(($(wc -l < "$work/rules.u")))" ] && [ "$((nrules))" = "$(($(wc -l < "$work/rules.s")))" ] ||
	fail "scrub failed: the sorted rules are not the $((nrules)) rules written"
while IFS="$tab" read -r _ kind pat rep; do
	# Three commands, the backslash first. A bracket holding both a backslash
	# and a slash is read differently by busybox and GNU sed (the backslash
	# before the slash is the delimiter quote, so the backslash is not in it)
	# and BSD sed, and a value with a backslash (a password can) was never
	# matched, or made the pattern invalid and failed the bundle.
	# Most values need no quoting, and the fork is skipped for them: a
	# stock store gives several hundred rules.
	case $pat in
	*[!A-Za-z0-9:\ -]*)
		p=$(printf '%s' "$pat" | sed -e 's/\\/\\\\/g' -e 's/[]$*.^[]/\\&/g' -e 's|/|\\/|g') ;;
	*) p=$pat ;;
	esac
	[ -n "$p" ] || fail "scrub failed: cannot quote a rule"
	case $kind in
	word) c=A-Za-z0-9 ;;
	hex) c=0-9A-Fa-f ;;
	*) printf 's/%s/%s/g\n' "$p" "$rep"; continue ;;
	esac
	for _ in 1 2; do
		printf 's/\\([^%s]\\)%s\\([^%s]\\)/\\1%s\\2/g\n' "$c" "$p" "$c" "$rep"
	done
	printf 's/^%s\\([^%s]\\)/%s\\1/\n' "$p" "$c" "$rep"
	printf 's/\\([^%s]\\)%s$/\\1%s/\n' "$c" "$p" "$rep"
	printf 's/^%s$/%s/\n' "$p" "$rep"
done < "$work/rules.s" > "$script" || fail "scrub failed: cannot write the sed script"
# Exactly the commands the rules make (one for any, five for word and hex),
# or some were lost on the way (a full /tmp).
want=$(awk -F "$tab" '{ n += ($2 == "word" || $2 == "hex") ? 5 : 1 } END { print n + 0 }' "$work/rules.s") ||
	fail "scrub failed: cannot count the rules"
have=$(wc -l < "$script") || fail "scrub failed: cannot count the sed script"
[ "$((have))" = "$((want))" ] || fail "scrub failed: the sed script has $((have)) commands, the rules make $((want))"
if [ -s "$script" ]; then
	# Through a temporary file outside the bundle rather than sed -i, whose
	# argument differs between implementations (a BSD sed takes the -f
	# there as a backup suffix), so the scrub runs the same off the
	# device. The list is taken first, so the walk never meets a file the
	# loop writes. Any failure fails the bundle: a file the scrub could not
	# rewrite would otherwise go out as collected.
	find "$b" -type f > "$work/files" || fail "scrub failed: cannot list the bundle"
	# Every rule is a fixed string (a value, never a pattern: the bounds of
	# a token rule are in the command, not in the value) and a sed command
	# runs on one line at a time, so a line holding none of the values is
	# left unchanged by the whole script, and so is a file made of such
	# lines. Which lines is asked of grep, one pass over the file for all
	# the values (-F) where the script makes one pass per rule: on the
	# stick sed took 12 s for a 160 KB log (#641). A value that is
	# scrubbed as a whole token is looked for as one (an ERE with the same
	# bounds as the sed commands), not as a substring: the factory
	# USER_PASSWORD is "user", which is in every "userland" line. Only the
	# lines that hold a value go through sed, and are put back in their
	# place. The question is asked of the file as collected: no rule can
	# match after another has replaced something if none matched to begin
	# with. Whatever is not as expected (a grep that fails, a line number
	# that is not one, counts that differ, a last line with no newline) is
	# not trusted: the whole file goes through sed, as it always did.
	cut -f2,3 "$work/rules.s" | awk -F "$tab" '$1 == "any" { print $2 }' | sort -u > "$work/rules.any" ||
		fail "scrub failed: cannot list the rule values"
	cut -f2,3 "$work/rules.s" | awk -F "$tab" '$1 != "any"' | sed 's/[]\\.[*^$+?(){}|]/\\&/g' |
		awk -F "$tab" '{ c = ($1 == "word") ? "A-Za-z0-9" : "0-9A-Fa-f"
			printf "(^|[^%s])%s([^%s]|$)\n", c, $2, c }' | sort -u > "$work/rules.ere" ||
		fail "scrub failed: cannot list the token rule values"
	# One line per distinct token value, or the lines cannot be trusted to
	# find them all (a sed that failed in the pipe above leaves a short
	# list, and the status of a pipe is its last command): then every file
	# goes through sed whole.
	want=$(cut -f2,3 "$work/rules.s" | awk -F "$tab" '$1 != "any"' | sort -u | wc -l) || want=x
	have=$(wc -l < "$work/rules.ere") || have=y
	wantany=$(cut -f2,3 "$work/rules.s" | awk -F "$tab" '$1 == "any"' | sort -u | wc -l) || wantany=x
	haveany=$(wc -l < "$work/rules.any") || haveany=y
	# A count that is not a number is not a count (x and y would both read
	# as 0 in the arithmetic, and agree).
	whole=0
	case "$want$have$wantany$haveany" in
	*[!0-9\ ]*) whole=1 ;;
	*) [ "$((want))" = "$((have))" ] && [ "$((wantany))" = "$((haveany))" ] || whole=1 ;;
	esac
	# scrub_whole FILE: every line through sed.
	scrub_whole() {
		sed -f "$script" "$1" > "$work/scrub.out" || fail "scrub failed on ${1#"$work"/}"
		cat "$work/scrub.out" > "$1" || fail "scrub failed writing ${1#"$work"/}"
	}
	# scrub_file FILE
	scrub_file() {
		[ "$whole" = 0 ] || { scrub_whole "$1"; return; }
		: > "$work/hit.a"
		: > "$work/hit.b"
		ra=1 rb=1
		if [ -s "$work/rules.any" ]; then
			grep -n -F -f "$work/rules.any" "$1" > "$work/hit.a" 2>/dev/null
			ra=$?
		fi
		if [ -s "$work/rules.ere" ]; then
			grep -n -E -f "$work/rules.ere" "$1" > "$work/hit.b" 2>/dev/null
			rb=$?
		fi
		[ "$ra" -le 1 ] && [ "$rb" -le 1 ] || { scrub_whole "$1"; return; }
		# busybox grep exits 0 when its output cannot be written (a full
		# /tmp), and the list is then short: a line that holds a value would
		# not be looked at. Each list has as many lines as grep -c counts,
		# the count going to a variable, not a file.
		if [ "$ra" = 0 ]; then
			ca=$(grep -c -F -f "$work/rules.any" "$1" 2>/dev/null) || { scrub_whole "$1"; return; }
			[ "$((ca))" = "$(($(wc -l < "$work/hit.a")))" ] || { scrub_whole "$1"; return; }
		fi
		if [ "$rb" = 0 ]; then
			cb=$(grep -c -E -f "$work/rules.ere" "$1" 2>/dev/null) || { scrub_whole "$1"; return; }
			[ "$((cb))" = "$(($(wc -l < "$work/hit.b")))" ] || { scrub_whole "$1"; return; }
		fi
		[ "$ra$rb" = 11 ] && return
		cut -d: -f1 "$work/hit.a" "$work/hit.b" | sort -un > "$work/hit.n" || { scrub_whole "$1"; return; }
		if [ ! -s "$work/hit.n" ] || grep -q -v '^[0-9][0-9]*$' "$work/hit.n" ||
			[ "$(tail -c 1 "$1" | od -An -tx1 | tr -d ' \n')" != 0a ]; then
			scrub_whole "$1"
			return
		fi
		nl=$(wc -l < "$1") || { scrub_whole "$1"; return; }
		nh=$(wc -l < "$work/hit.n") || { scrub_whole "$1"; return; }
		# hit.n is the sort of the two lists, made again into a pipe.
		[ "$((nh))" = "$(($(cut -d: -f1 "$work/hit.a" "$work/hit.b" | sort -un | wc -l)))" ] || { scrub_whole "$1"; return; }
		awk 'NR == FNR { h[$1] = 1; next } FNR in h' "$work/hit.n" "$1" > "$work/sub.in" || { scrub_whole "$1"; return; }
		[ "$(wc -l < "$work/sub.in")" = "$nh" ] || { scrub_whole "$1"; return; }
		sed -f "$script" "$work/sub.in" > "$work/sub.out" || fail "scrub failed on ${1#"$work"/}"
		[ "$(wc -l < "$work/sub.out")" = "$nh" ] || { scrub_whole "$1"; return; }
		awk 'FILENAME == ARGV[1] { o[++n] = $0; next } FILENAME == ARGV[2] { h[$1] = 1; next }
			{ if (FNR in h) print o[++k]; else print } END { if (k != n) exit 3 }' \
			"$work/sub.out" "$work/hit.n" "$1" > "$work/scrub.out" || { scrub_whole "$1"; return; }
		[ "$(wc -l < "$work/scrub.out")" = "$nl" ] || { scrub_whole "$1"; return; }
		cat "$work/scrub.out" > "$1" || fail "scrub failed writing ${1#"$work"/}"
	}
	n=0
	while IFS= read -r f; do
		n=$((n + 1))
		scrub_file "$f"
	done < "$work/files"
	read_all "$work/files" "$n"
	rm -f "$work/files" "$work/scrub.out" "$work"/rules.any "$work"/rules.ere "$work"/hit.? "$work"/sub.in "$work"/sub.out
fi
rm -f "$secrets" "$work/voip.secrets" "$work/frames.out" "$idents" "$longmacs" "$work/longmacs.sorted" "$work/longmacs.rules" "$rules" "$script" \
	"$work/secrets.sorted" "$work/idents.sorted" "$work/rules.u" "$work/rules.s" "$work"/gpon-*.raw "$work/module.serial" "$work/i2c.out"

# The pcap joins after the scrub, which would shift its records; only once
# its own check has passed (above).
if [ "$pcap_ok" = 1 ]; then
	mv "$pcap" "$b/pon/omci.pcap" || fail "cannot add pon/omci.pcap"
fi
part=$out.part
tar -czf "$part" -C "$work" odi-diag || fail "tar failed"
n=$(size_of "$part")
if [ "${n:-0}" -gt "$BUNDLE_MAX" ]; then
	fail "the bundle came to $n bytes, over BUNDLE_MAX ($BUNDLE_MAX)"
fi
mv "$part" "$out" || fail "cannot write $out"
echo "$out"

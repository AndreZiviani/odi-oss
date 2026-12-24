#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# diag-summary.sh DIR -- one screen of facts from a diagnostics bundle,
# printed to stdout. DIR is the odi-diag/ directory of a bundle:
# diag-bundle.sh runs this on its own work directory and writes the output
# to SUMMARY.txt before the scrub, so the summary is scrubbed like every
# other file. It reads only the files already in DIR, never the device,
# so it runs as well on a PC against an unpacked bundle, also one taken
# before the bundle had a summary:
#
#     tar -xzf odi-diag.tar.gz && sh diag-summary.sh odi-diag
#
# Each line is a fact and the file it came from. A fact whose file is
# missing or does not have it says "not in bundle", never a guess. The
# counts from dmesg are those of the kernel ring as collected: the ring
# can have lost early lines, and odi_gpon rate-limits its event lines.
# Busybox only.

d=${1:-}
[ -n "$d" ] && [ -d "$d" ] || { echo "usage: diag-summary.sh DIR (the odi-diag/ directory of a bundle)" >&2; exit 1; }

na="not in bundle"

# readok FILE: FILE is in the bundle and its step did not fail. The step
# writes the file even when the command fails (an error text, or nothing),
# and only MANIFEST.txt has the status; a file the manifest does not list
# with a number other than 0 counts as read.
readok() {
	[ -f "$d/$1" ] || return 1
	[ -f "$d/MANIFEST.txt" ] || return 0
	awk -v f="$1" '$3 == f && $1 ~ /^[0-9]+$/ && $1 != 0 { bad = 1 } END { exit bad }' "$d/MANIFEST.txt"
}

# val FILE: the file, or nothing if it is absent.
val() { [ -f "$d/$1" ] && cat "$d/$1"; }

# hms SECONDS: 3d 04h 12m, from the whole seconds.
hms() {
	awk -v s="$1" 'BEGIN {
		s = int(s)
		if (s >= 86400)
			printf "%dd %02dh %02dm\n", s / 86400, (s % 86400) / 3600, (s % 3600) / 60
		else if (s >= 3600)
			printf "%dh %02dm\n", s / 3600, (s % 3600) / 60
		else
			printf "%dm %02ds\n", s / 60, s % 60
	}'
}

image=$(val odi-build.txt | sed -n 's/^image=//p' | head -n 1)
up=$(val MANIFEST.txt | sed -n 's/^uptime: \([0-9][0-9.]*\) s$/\1/p' | head -n 1)
created=$(val MANIFEST.txt | sed -n 's/^created (stick clock, UTC): //p' | head -n 1)
ident=$(val MANIFEST.txt | sed -n 's/^identity: \([a-z]*\).*/\1/p' | head -n 1)

# nv.txt: "getenv sw_active: sw_active=1", or "(rc N)" after the colon.
nvval() {
	val nv.txt | sed -n "s/^getenv $1: $1=//p" | head -n 1
}
active=$(nvval sw_active)
commit=$(nvval sw_commit)
try=$(nvval sw_tryactive)

# /proc/odi_gpon/status: "state 5 (O5)".
state=$(val pon/odi_gpon-status.txt | sed -n 's/^state [0-9]* (\(O[1-7]\))$/\1/p' | head -n 1)

echo "odi-oss diagnostics summary (diag-summary.sh, from the files of this bundle)"
echo
echo "image          : ${image:-$na}${image:+  (odi-build.txt)}"
echo "taken          : ${created:-$na} stick clock  (MANIFEST.txt)"
if [ -n "$up" ]; then
	echo "uptime         : $(hms "$up")  (MANIFEST.txt)"
else
	echo "uptime         : $na"
fi
# sw_tryactive 2 is the committed state, no trial pending (src/nv/commit.c);
# 0 or 1 is the slot the next boot tries once.
case $try in
2) trial=none ;;
0 | 1) trial="slot $try pending" ;;
*) trial=unknown ;;
esac
echo "slot           : active ${active:-?}, committed ${commit:-?}, trial $trial  (nv.txt)"
case $ident in
masked) echo "identity       : masked, serial, board serial, MACs, LOID and module serial cut to their last four  (MANIFEST.txt)" ;;
kept) echo "identity       : KEPT, taken with --full: share this bundle privately only  (MANIFEST.txt)" ;;
*) echo "identity       : $na" ;;
esac
echo

# The ONU state, and the changes still present in the collected dmesg:
# "[  123.456] odi_gpon: event=onu_state from=O5 to=O2 ... cause=X side=Y".
echo "onu state      : ${state:-$na}${state:+  (pon/odi_gpon-status.txt)}"
if readok dmesg.txt; then
	awk -v up="$up" '
	function field(k,   i) {
		for (i = 1; i <= NF; i++)
			if (index($i, k "=") == 1)
				return substr($i, length(k) + 2)
		return ""
	}
	/event=onu_state / {
		n++
		# The time since boot, when the kernel prints one ("[  123.456] ");
		# a kernel without printk times prints the line bare.
		last_t = ""
		if (match($0, /^\[ *[0-9]+\.[0-9]+\]/)) {
			last_t = substr($0, 2, RLENGTH - 2)
			sub(/^ +/, "", last_t)
		}
		last = "from=" field("from") " to=" field("to") " cause=" field("cause") " side=" field("side")
		if (field("from") == "O5") {
			drops++
			c = field("cause")
			if (!(c in cause))
				order[++nc] = c
			cause[c]++
		}
	}
	/event=los state=on/ { los++ }
	/event=lof state=on/ { lof++ }
	END {
		if (n == 0) {
			print "last change    : none in dmesg (in this state since boot, or the ring lost it)"
		} else {
			if (last_t == "") {
				printf "last change    : %s  (dmesg.txt, no time: the kernel prints no timestamps)\n", last
			} else {
				since = ""
				if (up != "")
					since = sprintf(", %d s ago", up - last_t)
				printf "last change    : at %s s%s: %s  (dmesg.txt)\n", last_t, since, last
			}
		}
		s = ""
		for (i = 1; i <= nc; i++)
			s = s (i > 1 ? ", " : "") order[i] " " cause[order[i]]
		if (drops)
			printf "left O5        : %d in retained log: %s  (dmesg.txt)\n", drops, s
		else
			print "left O5        : 0 in retained log  (dmesg.txt)"
		printf "LOS / LOF      : %d / %d in retained log  (dmesg.txt)\n", los, lof
	}' "$d/dmesg.txt"
else
	why="no dmesg.txt"
	[ -f "$d/dmesg.txt" ] && why="the dmesg step failed"
	echo "last change    : unread ($why)"
	echo "left O5        : unread"
	echo "LOS / LOF      : unread"
fi

# The GPON alarms set now, from gpon get alarm-status in pon/diag.txt:
# "Alarm LOF, status: occur", one line per alarm odi_gpon tracks (LOS, LOF,
# LOM, SF, SD; src/diag/src/commands.c). "none" only when the read gave at
# least one such line and none occurs: a failed read prints
# "% alarm status read failed" and no line, and that is no all-clear.
gal='^Alarm (LOS|LOF|LOM|SF|SD), status: (clear|occur)$'
if [ -f "$d/pon/diag.txt" ] && grep -q -E "$gal" "$d/pon/diag.txt" &&
	! grep -q '^% alarm status read failed' "$d/pon/diag.txt"; then
	al=$(grep -E "$gal" "$d/pon/diag.txt" | sed -n 's/^Alarm \([^,]*\), status: occur$/\1/p' | sort -u | tr '\n' ' ' | sed 's/ $//')
	echo "alarms now     : ${al:-none}  (pon/diag.txt)"
else
	echo "alarms now     : unread (no alarm-status lines in pon/diag.txt)"
fi

# omcli state: "mib resets : olt 3  local 0  ..." and "rx dropped : ...".
st=$d/pon/omcli_state.txt
for k in "mib resets" "rx dropped" "mib sync"; do
	v=$( [ -f "$st" ] && sed -n "s/^$k *: *//p" "$st" | head -n 1)
	printf '%-15s: %s\n' "$k" "${v:-$na}${v:+  (pon/omcli_state.txt)}"
done
if readok syslog.txt; then
	n=$(grep -c 'event=unknown_me ' "$d/syslog.txt")
	echo "unknown MEs    : $n first requests logged  (syslog.txt; log/omcid-unknown.txt has the list)"
elif [ -f "$d/syslog.txt" ]; then
	echo "unknown MEs    : unread (the logread step failed)"
else
	echo "unknown MEs    : $na"
fi
echo

# Optics, from the transceiver lines of pon/diag.txt: "Rx Power: -22.92  dBm".
if [ -f "$d/pon/diag.txt" ]; then
	awk '
	function num(s) { sub(/^[^:]*: */, "", s); sub(/ +[A-Za-z]+$/, "", s); return s + 0 }
	/^Rx Power: / { rx = sprintf("%.2f dBm", num($0)) }
	/^Tx Power: / { tx = sprintf("%.2f dBm", num($0)) }
	/^Temperature: / { te = sprintf("%.1f C", num($0)) }
	/^Bias Current: / { bi = sprintf("%.2f mA", num($0)) }
	/^Voltage: / { vo = sprintf("%.2f V", num($0)) }
	END {
		if (rx == "" && tx == "" && te == "")
			print "optics         : not in bundle (no transceiver lines in pon/diag.txt)"
		else
			printf "optics         : rx %s, tx %s, %s, bias %s, %s  (pon/diag.txt)\n",
				rx ? rx : "?", tx ? tx : "?", te ? te : "?", bi ? bi : "?", vo ? vo : "?"
	}' "$d/pon/diag.txt"
else
	echo "optics         : $na"
fi

# What the router says on the host link, from host-link.txt. The words are
# only known in Fiber 1G, so any other mode is said, not decoded. reg ADDR:
# the word diag printed for ADDR, nothing when the read failed.
reg() { sed -n "s/^$(printf '0x%08x' "$1") \(0x[0-9a-f]\{8\}\).*/\1/p" "$d/host-link.txt" | head -n 1; }
host_link() {
	[ -f "$d/host-link.txt" ] || { echo "$na"; return; }
	sds=$(sed -n '/^# host-serdes.sh status/,/^# host-autoneg.sh status/p' "$d/host-link.txt")
	run=$(echo "$sds" | sed -n 's/^running=//p' | head -n 1)
	case $run in
	fiber1g) ;;
	'' | unknown | unmanaged) echo "host SerDes mode not known, router words not read  (host-link.txt)"; return ;;
	*) echo "router words not decoded: the port runs $run, they are only known for fiber1g  (host-link.txt)"; return ;;
	esac
	mode=$(reg 0x214)
	lane=$(reg 0x21a74)
	word=$(reg 0x21c14)
	an=$(reg 0x21c04)
	[ -n "$mode" ] && [ -n "$lane" ] || { echo "unread (no 0x214 or 0x21a74 word in host-link.txt)"; return; }
	if [ $((mode & 0x1f)) != 4 ]; then
		echo "the lane is not in Fiber 1G mode (0x214 = $mode), router words not decoded  (host-link.txt)"
	elif [ $((lane & 0x100)) = 0 ]; then
		echo "no signal from the router (0x21a74 = $lane)  (host-link.txt)"
	elif [ $((lane & 0x11)) != 17 ]; then
		echo "signal from the router, but no link and sync (0x21a74 = $lane)  (host-link.txt)"
	elif echo "$sds" | grep -qx 'autoneg=off'; then
		echo "lane in sync, auto-negotiation is off on the stick, router word not read  (host-link.txt)"
	elif [ -z "$word" ]; then
		echo "unread (no 0x21c14 word in host-link.txt)"
	elif [ $((word & 0xffff)) = 0 ]; then
		echo "lane in sync, nothing received from the router (its auto-negotiation is probably off)  (host-link.txt)"
	else
		# The base page of IEEE 802.3 clause 37.
		case $((word >> 5 & 3)) in
		1 | 3) t="1G full duplex" ;;
		2) t="1G half duplex only" ;;
		*) t="no duplex mode" ;;
		esac
		case $((word >> 7 & 3)) in
		0) t="$t, no pause" ;;
		1) t="$t, pause" ;;
		2) t="$t, asymmetric pause" ;;
		3) t="$t, pause and asymmetric pause" ;;
		esac
		[ $((word & 0x3000)) = 0 ] || t="$t, REMOTE FAULT $((word >> 12 & 3))"
		[ $((word & 0x4000)) != 0 ] || t="$t, no acknowledge"
		# Clause 22 status bit 5: without it the word may be an old one.
		if [ -z "$an" ]; then
			t="$t (negotiation state unread)"
		elif [ $((an & 0x20)) = 0 ]; then
			t="$t (negotiation not complete, the word may be old)"
		fi
		echo "router advertises $t  (host-link.txt, 0x21c14 = $word)"
	fi
}
echo "host link      : $(host_link)"

# The previous boot, from the ramlog: "previous boot: ... reason=wdt_userland".
pb=$(val ramlog_prev.txt | sed -n 's/^previous boot: .*reason=\([^ ]*\).*/\1/p' | head -n 1)
if [ -n "$pb" ]; then
	echo "previous boot  : ended by $pb  (ramlog_prev.txt)"
else
	echo "previous boot  : $na"
fi
sm=$(readok dmesg.txt && sed -n 's/.*safe-mode: event=boot_count \(.*\)/\1/p' "$d/dmesg.txt" | tail -n 1)
echo "boot count     : ${sm:-$na}${sm:+  (dmesg.txt)}"
sf=$(readok dmesg.txt && grep -c 'safe-mode: event=safe_mode ' "$d/dmesg.txt")
[ "${sf:-0}" -gt 0 ] && echo "SAFE MODE      : this boot is a safe-mode boot  (dmesg.txt)"
# config-reseed.sh recreated a missing store, and nobody acknowledged it yet.
rs=$(val config/config-reseeded | sed -n 's/^files=//p' | head -n 1)
[ -n "$rs" ] && echo "CONFIG STORE   : recreated from the image defaults ($rs), the line identity empty  (config/config-reseeded)"
echo

# The steps that failed, from the manifest: "rc bytes file", rc a number.
if [ -f "$d/MANIFEST.txt" ]; then
	failed=$(awk '$1 ~ /^[0-9]+$/ && $1 != 0 && $2 ~ /^[0-9]+$/ { printf "%s%s (rc %s)", sep, $3, $1; sep = ", " }' "$d/MANIFEST.txt")
	echo "failed steps   : ${failed:-none}  (MANIFEST.txt)"
fi
exit 0

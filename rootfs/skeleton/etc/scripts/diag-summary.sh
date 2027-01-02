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
masked) echo "identity       : masked, serial, board serial, MACs, LOID and module serial hidden  (MANIFEST.txt)" ;;
kept) echo "identity       : KEPT, taken with --full: share this bundle privately only  (MANIFEST.txt)" ;;
*) echo "identity       : $na" ;;
esac
echo

# Light but no frame sync: LOF set while LOS is clear. alarm_ms adds up how
# long each was set since boot, and a dark fibre sets both, so LOF minus LOS
# is the time with light and no sync, all episodes together. It is about
# right, not exact: the driver reads the alarms every 100 ms. Under 10 s is
# not said: the short LOF of a boot or of the light coming back is normal.
nosync=
if readok pon/odi_gpon-status.txt; then
	nosync=$(awk '
	$1 == "alarm_now" { now[$2] = $3 }
	$1 == "alarm_ms" { ms[$2] = $3 }
	END {
		if (!("los" in ms) || !("lof" in ms) || ms["lof"] - ms["los"] < 10000)
			exit
		printf "; LIGHT BUT NO FRAME SYNC for about %d s in all since boot, ", (ms["lof"] - ms["los"]) / 1000
		print (now["lof"] == 1 && now["los"] == 0 ? "and now" : "not now") "  (pon/odi_gpon-status.txt)"
	}' "$d/pon/odi_gpon-status.txt")
fi
# The ONU state, and the changes still present in the collected dmesg:
# "[  123.456] odi_gpon: event=onu_state from=O5 to=O2 ... cause=X side=Y".
echo "onu state      : ${state:-$na}${state:+  (pon/odi_gpon-status.txt)}"
if readok dmesg.txt; then
	awk -v up="$up" -v nosync="$nosync" '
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
		printf "LOS / LOF      : %d / %d in retained log  (dmesg.txt)%s\n", los, lof, nosync
	}' "$d/dmesg.txt"
else
	why="no dmesg.txt"
	[ -f "$d/dmesg.txt" ] && why="the dmesg step failed"
	echo "last change    : unread ($why)"
	echo "left O5        : unread"
	echo "LOS / LOF      : unread$nosync"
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
# omcli services: "summary ... refused=N", the VLAN tables of the OLT that
# omcid could not apply. Said only when there are any.
sv=$d/pon/omcli_services.txt
n=$( [ -f "$sv" ] && sed -n 's/^summary .* refused=\([1-9][0-9]*\).*/\1/p' "$sv" | head -n 1)
[ -z "$n" ] || echo "vlan tables    : $n from the OLT not applied, log/omcid.log says why  (pon/omcli_services.txt)"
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
# With the optical alarms omcid sent the OLT, when the log has any:
# "event=alarm class=263 inst=32769 alarm=high_tx_power state=raised".
sent=
if readok syslog.txt; then
	sent=$(sed -n 's/.*event=alarm .* alarm=\([a-z_]*\) state=raised.*/\1/p' "$d/syslog.txt" | sort | uniq -c |
		awk '{ s = s (NR > 1 ? ", " : "") $2 " " $1 } END { if (NR) print "; alarms sent to the OLT: " s "  (syslog.txt)" }')
fi
if [ -f "$d/pon/diag.txt" ]; then
	awk -v sent="$sent" '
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
			printf "optics         : rx %s, tx %s, %s, bias %s, %s  (pon/diag.txt)%s\n",
				rx ? rx : "?", tx ? tx : "?", te ? te : "?", bi ? bi : "?", vo ? vo : "?", sent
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
	'' | unknown | unmanaged) echo "host SerDes mode not known, router words not decoded  (host-link.txt)"; return ;;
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
		echo "lane in sync, auto-negotiation is off on the stick, router word not decoded  (host-link.txt)"
	elif [ -z "$word" ] || [ -z "$an" ]; then
		echo "unread (no 0x21c04 or 0x21c14 word in host-link.txt)"
	elif [ $((an & 0x20)) = 0 ]; then
		# Clause 22 status bit 5 clear: 0x21c14 may hold an old word.
		echo "lane in sync, auto-negotiation with the router not complete (0x21c04 = $an), router word not decoded  (host-link.txt)"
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
		echo "router advertises $t  (host-link.txt, 0x21c14 = $word)"
	fi
}
echo "host link      : $(host_link)"

# The counters and peaks of pon/diag.txt (COUNTER_REGS and the PON queue
# window of diag-bundle.sh). diag prints four words a line after the address
# of the first; a word that is not there was not read, never 0.
[ -f "$d/pon/odi_omci.txt" ] && omci=$d/pon/odi_omci.txt || omci=/dev/null
[ -f "$d/pon/diag.txt" ] && regs=$d/pon/diag.txt || regs=/dev/null
o5_s=$(val pon/odi_gpon-status.txt | sed -n 's/^in_state_s \([0-9]*\)$/\1/p' | head -n 1)
awk -v state="$state" -v in_state="$o5_s" '
function hex(s,   i, v) {
	v = 0
	for (i = 3; i <= length(s); i++)
		v = v * 16 + index("0123456789abcdef", substr(s, i, 1)) - 1
	return v
}
# bits(WORD, HIGH, LOW)
function bits(v, h, l) { return int(v / 2 ^ l) % 2 ^ (h - l + 1) }
# has(ADDR, N): the N words from ADDR on were all read.
function has(a, n,   i) {
	for (i = 0; i < n; i++)
		if (!((a + 4 * i) in w))
			return 0
	return 1
}
function reg(a) { return hex(w[a]) }
# limits(ADDR, N, NAME): the rate words that are not 0x3ffff, no limit.
function limits(a, n, name,   i, s) {
	for (i = 0; i < n; i++)
		if (bits(reg(a + 4 * i), 17, 0) != 262143)
			s = s ", " name (n > 1 ? " " i : "") " " w[a + 4 * i]
	return s
}
function line(k, t) { printf "%-15s: %s  (pon/diag.txt)\n", k, t }
# The answer in 0x20 belongs to the word the last write to 0x1c asked for,
# when that write did not fail.
/register set 0x1c 0x1000[0-2]$/ { ask = substr($NF, 7); next }
/^% register write failed/ { ask = "" }
$1 == "0x00000020" && ask != "" { fuse[ask] = $2; ask = "" }
/^0x[0-9a-f]+ / {
	a = hex($1)
	for (i = 2; i <= NF && $i ~ /^0x[0-9a-f]+$/; i++)
		w[a + 4 * (i - 2)] = $i
}
$1 == "frames_delivered" { got = $2 }
$1 == "dropped_unregistered" || $1 == "unicast_fail" { refused += $2 }
END {
	# The chip count and frames_delivered both start at 0 at boot, before
	# the ONU is activated. Neither an omcid respawn nor a re-activation
	# writes either. The chip is read first, so frames in between (a MIB
	# upload) only make frames_delivered the larger one. Frames the kernel
	# had but omcid did not take (a respawn) are named, and are no loss
	# before the kernel; nor is a frame with a CRC error.
	margin = 5
	a = hex("0x329b8")
	if (!has(a, 6)) {
		line("omci frames", "not read")
	} else {
		rx = reg(a + 8)
		s = sprintf("sent %.0f, dropped %.0f, CRC errors %.0f", reg(a + 4), reg(a), reg(a + 20))
		took = sprintf("omcid got %.0f", got) (refused ? sprintf(" and missed %.0f (stopped or busy)", refused) : "")
		if (got == "")
			s = sprintf("received %.0f, /proc/odi_omci not in bundle, %s", rx, s)
		else if (rx + got + refused + reg(a) + reg(a + 20) == 0)
			s = (state != "O5" ? "none received since boot (ONU state " (state == "" ? "unknown" : state) ", the OLT talks in O5)" : \
				in_state != "" && in_state < 60 ? "none received yet, only " in_state " s in O5" : \
				"NONE RECEIVED since boot: the OLT sends none, or they do not reach the stick") ", " s
		else if (rx > got + refused + reg(a + 20) + margin)
			s = sprintf("LOST IN THE STICK: received %.0f, %s, %s", rx, took, s)
		else if (rx + margin < got)
			s = sprintf("received %.0f, %s: not compared (more came between the two reads, or the chip count was cleared), %s", rx, took, s)
		else
			s = sprintf("received %.0f, %s, %s", rx, took, s)
		line("omci frames", s)
	}

	a = hex("0xf0a060")
	if (!has(a, 2)) {
		line("downstream", "not read")
	} else {
		s = "no drops or errors in the buffer"
		if (reg(a) + reg(a + 4) > 0)
			s = sprintf("%s in the buffer: %.0f dropped, %.0f errors", reg(a) ? "PACKETS LOST" : "PACKET ERRORS", reg(a), reg(a + 4))
		if (has(p = hex("0xf0a100"), 1))
			s = s ", peak " bits(reg(p), 25, 13) " pages"
		if (has(p = hex("0x23100"), 1))
			s = s ", switch buffer peak " bits(reg(p), 25, 16)
		if (has(p = hex("0x2d028"), 4)) {
			s = s ", by output port"
			for (i = 0; i < 4; i++)
				s = s " " bits(reg(p + 4 * i), 25, 16)
		}
		line("downstream", s)
	}

	# Queue rates (0xf0229c, 65), T-CONT rates and the rate of the PON port.
	if (!has(hex("0xf0229c"), 65) || !has(hex("0xf02560"), 27)) {
		line("upstream", "not read")
	} else {
		s = limits(hex("0xf0229c"), 65, "queue") limits(hex("0xf02584"), 17, "T-CONT") limits(hex("0xf025c8"), 1, "port")
		s = (s == "" ? "no rate limit set" : "RATE LIMIT SET:" substr(s, 2)) ", buffer peak " bits(reg(hex("0xf02560")), 28, 16) " pages"
		# One bit a flow, 65 of them, latched.
		f = ""
		for (i = 0; i < 65; i++)
			if (bits(reg(hex("0xf02578") + 4 * int(i / 32)), i % 32, i % 32))
				f = f " " i
		line("upstream", s (f == "" ? ", no flow went over its threshold" : ", went over the threshold: flow" f))
	}

	# Corrections are wanted when bit 0 of the three words XORs to 1; a word
	# with bit 16 set was still being read.
	n = odd = 0
	for (i = 0; i < 3; i++)
		if (i in fuse && fuse[i] ~ /^0x[0-9a-f]+$/ && !bits(hex(fuse[i]), 16, 16)) {
			n++
			odd += bits(hex(fuse[i]), 0, 0)
		}
	line("chip fixes", n < 3 ? "not read" : odd % 2 ? \
		"WANTED: this chip asks for corrections this image does not apply" : "none asked for")
}' "$omci" "$regs"

# The previous boot, from the ramlog: "previous boot: ... reason=wdt_userland".
pb=$(val ramlog_prev.txt | sed -n 's/^previous boot: .*reason=\([^ ]*\).*/\1/p' | head -n 1)
if [ -n "$pb" ]; then
	echo "previous boot  : ended by $pb  (ramlog_prev.txt)"
else
	echo "previous boot  : $na"
fi
cl=$(val crash_log.txt | sed -n 's/^previous boot: .*reason=\([^ ]*\).*/\1/p' | head -n 1)
[ -n "$cl" ] && echo "saved crash    : a boot that ended by $cl, kept across reboots  (crash_log.txt)"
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

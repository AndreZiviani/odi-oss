#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# host-serdes.sh -- the SerDes mode of the host port (the SFP edge, switch
# port 0, the only way into the stick), from the odi-only key HOST_SERDES:
#
#     fiber1g, empty or absent  1000BASE-X ("Fiber 1G"), the default and
#                               the mode the stock DFP-34X-2C2 image runs;
#                               its auto-negotiation is HOST_AUTONEG
#     2500basex                 2500BASE-X, for a 2.5G host port; the PCS
#                               auto-negotiation off, the port forced
#     hisgmii                   HiSGMII (3.125 Gbaud), the MAC forced to
#                               1000 Mbit/s; the 1000BASE-X PCS powered
#                               down, the port forced
#     sgmii                     SGMII at 1 Gbit/s with no negotiation, for a
#                               1G host port with auto-negotiation off; the
#                               port side as in hisgmii
#     auto                      search 2500basex, Fiber 1G and Fiber 1G with
#                               no negotiation, keep the first that works
#                               (below)
#
# Any other value runs fiber1g, and says so. There is no board signal that
# tells one stick from another (the stock firmware of the HSGQ XPON stick
# runs 2500basex or hisgmii), so the key is the only input: the stock
# LAN_SDS_MODE is not read, since a stick that runs Fiber 1G can hold any
# value there. Fiber 1G is the fallback everywhere below: it is the most
# compatible host mode.
#
# The mode is a register sequence, run through diag in the order below: the
# mode parked, the analog block, the mode selected (docs/SWITCH.md, "Host
# port SerDes mode"). None of it survives a reset, so every boot applies it
# from scratch, and a wrong mode costs the host link until the next boot.
# The kernel does the port side (odi_switch.host_forced) and the PCS
# auto-negotiation bit (odi_switch.host_autoneg); this script decides what
# to write and when, and keeps the stick reachable when the choice is
# wrong. Nothing here persists a mode that has not been seen to work:
#
#     host-serdes.sh boot          network.sh, once, before the MAC and the
#                                  bridge: the mode of HOST_SERDES, and the
#                                  boot watch for the other modes (below)
#     host-serdes.sh try MODE [SECONDS]
#                                  a trial: one second later the mode is
#                                  applied (so this answer leaves first), in
#                                  RAM only, and it reverts by itself after
#                                  SECONDS (default 120) unless confirmed
#     host-serdes.sh confirm       keep the trial mode: stores HOST_SERDES.
#                                  Only reaches the stick if the link works
#                                  in that mode, which is the point
#     host-serdes.sh revert        end the trial now, back to the mode before
#     host-serdes.sh reapply       run the sequence of the running mode
#                                  again, one second later; no trial, nothing
#                                  stored
#     host-serdes.sh keep          the keeper of a 2500basex, hisgmii or
#                                  sgmii link (below);
#                                  spawned by the boot watch and by a
#                                  confirm, not run by hand
#     host-serdes.sh status        the state as key=value lines
#
# The link each mode can see. host_link (odi_switch) is the port link, and
# a forced port reads it as up whatever the host does, so it means something
# in fiber1g only. In the other three bit 17 of HOST_SERDES_MODE
# (0x214) is set while the SerDes is in sync with the host and clear
# without it (in HiSGMII with 0x21808 bit 8 set, as the sequence below
# does; docs/SWITCH.md). So, for those three, the SerDes modes below:
#     trial revert     every mode: the confirm has to arrive over the link
#     boot watch       a SerDes mode only. A boot in it watches the sync
#                      for WATCH_S seconds; none: Fiber 1G for WATCH_S,
#                      watching host_link (the fallback, logged and shown
#                      in the web UI), then the mode of the key again, and
#                      so on until one links, for at most WATCH_MAX_S; past
#                      that it stays on Fiber 1G. The watch never changes
#                      the key.
#     keeper           a SerDes mode only, once the boot watch linked or a
#                      trial of it was confirmed: a lane that
#                      loses the sync later (the host port set to 1G and
#                      back, or disabled and enabled) is re-latched every
#                      RESYNC_S seconds until it syncs again. It never
#                      changes the mode: a host port left at 1G is for a
#                      trial or the next boot. After a fallback that
#                      linked in Fiber 1G it watches that link instead,
#                      and once it stays down starts the boot watch again.
#     auto             no boot watch: the keeper (keep, below) searches the
#                      three candidates for ever, keeps the first with a
#                      link and frames from the host, and searches again when
#                      the link stays lost. hisgmii and sgmii are not
#                      searched: they are set by hand.
#     safe mode        safe-mode.sh: three short boots in a row with a mode
#                      other than fiber1g make the next boot a recovery
#                      boot, which runs fiber1g and removes the key (not
#                      for sgmii, whose host may have no Fiber 1G link), as
#                      it removes HOST_AUTONEG=off; there this script refuses a
#                      trial.
#
# The PCS auto-negotiation. In 2500basex it is off (the only state seen to
# link to the 2.5G router port it was measured on), in hisgmii and sgmii on (the stock value; the PCS is
# powered down in hisgmii, not in sgmii), whatever HOST_AUTONEG says: host-autoneg.sh applies nothing
# and refuses a trial while the port runs one of them, or while a trial or
# the boot watch here runs. Back in fiber1g the bit goes back to what
# host-autoneg.sh last ran (its state file; on when it has none).
#
# Every wait is bounded (diag, sysfs, flash, the lock; only the detached
# trial run waits for the lock until it has it) and every state change is one
# rename of the state file, under the host-port lock it shares with
# host-autoneg.sh, so the two never change the port at once.
set -u

# confd starts its children with no environment; export a PATH so that
# commands started through busybox timeout find /sbin and /usr/sbin too.
PATH=${PATH:+$PATH:}/sbin:/usr/sbin:/bin:/usr/bin
export PATH

FLASH=${FLASH:-/etc/scripts/flash}
SELF=${SELF:-/etc/scripts/host-serdes.sh}
DIAG=${DIAG:-/bin/diag}
PARAM_DIR=${PARAM_DIR:-/sys/module/odi_switch/parameters}
STATE=${STATE:-/var/run/host-serdes}
AN_STATE=${AN_STATE:-/var/run/host-autoneg}
LOCKFILE=${LOCKFILE:-/var/run/host-autoneg.lock}
SAFE_FLAG=${SAFE_FLAG:-/var/run/safe-mode}
SDS_OFF=${SDS_OFF:-/etc/config/sds.off}
UPTIME=${UPTIME:-/proc/uptime}
KMSG=${KMSG:-/dev/kmsg}
LOG=${LOG:-/var/log/services.log}
SLEEP=${SLEEP:-sleep}
TIMEOUT=${TIMEOUT:-timeout}

TRIAL_S=${TRIAL_S:-120}         # a trial reverts after this long unconfirmed
TRIAL_MAX_S=${TRIAL_MAX_S:-600} # the longest trial a caller may ask for
WATCH_S=${WATCH_S:-30}          # each phase of the boot watch
WATCH_MAX_S=${WATCH_MAX_S:-600} # the whole boot watch
RESYNC_S=${RESYNC_S:-5}         # re-latch a lane out of sync this often (the SerDes modes)
KEEP_PID=${KEEP_PID:-/var/run/host-serdes.keep}
KEEP_TICKS=${KEEP_TICKS:-0}     # keep: RESYNC_S ticks before it ends (0: no bound)
KEEP_EV_MAX=${KEEP_EV_MAX:-6}   # keep: lost and back lines logged in one window
KEEP_EV_S=${KEEP_EV_S:-600}     # keep: that window
FB_DOWN_TICKS=${FB_DOWN_TICKS:-3} # keep: ticks in a row the Fiber 1G link of a fallback reads down before the watch again
AUTO_DWELL_S=${AUTO_DWELL_S:-4}       # auto: 2500basex and Fiber 1G, one try
AUTO_FORCED_S=${AUTO_FORCED_S:-12}    # auto: Fiber 1G with no negotiation, one try
AUTO_SLOW_S=${AUTO_SLOW_S:-600}       # auto: searched this long, each try takes three times as long
AUTO_LOST_TICKS=${AUTO_LOST_TICKS:-3} # auto: ticks in a row without the link before the search again
AUTO_QUIET_S=${AUTO_QUIET_S:-60}      # auto: a link that never brought a frame is searched again after this,
AUTO_QUIET_MAX_S=${AUTO_QUIET_MAX_S:-600} # doubling each time up to this
MIB=${MIB:-/proc/odi_sw_mib}          # the counters of the host port
DIAG_S=${DIAG_S:-10}            # one diag call
IO_S=${IO_S:-5}                 # one sysfs or flash call
LOCK_S=${LOCK_S:-10}            # waiting for the lock

say() { echo "host-serdes: $*"; }
die() { echo "host-serdes: $*" >&2; exit 1; }

# The lock, the state file, the event line and the trial run
# (trial-lib.sh). The lock is the host-port lock, shared with
# host-autoneg.sh (the file keeps the name it had before this script).
TAG=host-serdes
LOCK_OWNER="host-port change"
STATE_KEYS="setting running phase fallback fb_linked trial_mode trial_prev trial_id
	trial_deadline watch_until seek cand event:ev event_uptime:ev_up message:ev_msg"
# Next to this script; ${0%/*} rather than dirname, which would be one more
# process on the boot path (and in the rcS trace goldens).
case $0 in */*) TRIAL_LIB=${TRIAL_LIB:-${0%/*}/trial-lib.sh} ;; *) TRIAL_LIB=${TRIAL_LIB:-./trial-lib.sh} ;; esac
# shellcheck source=rootfs/skeleton/etc/scripts/trial-lib.sh
. "$TRIAL_LIB"

event_fields() { echo "setting=$setting running=$running"; }

# ---- the key, the modes

# parse VALUE: the mode HOST_SERDES means; anything unknown is fiber1g.
parse() {
	case $1 in
	2500basex) echo 2500basex ;;
	hisgmii)   echo hisgmii ;;
	sgmii)     echo sgmii ;;
	auto)      echo auto ;;
	*)         echo fiber1g ;;
	esac
}

valid() {
	case $1 in
	''|fiber1g|2500basex|hisgmii|sgmii|auto) return 0 ;;
	esac
	return 1
}

label() {
	case $1 in
	fiber1g)   echo "Fiber 1G" ;;
	2500basex) echo "2500BASE-X" ;;
	hisgmii)   echo "HiSGMII (3.125 Gbaud)" ;;
	sgmii)     echo "SGMII (1G, no negotiation)" ;;
	auto)      echo "Automatic" ;;
	*)         echo "$1" ;;
	esac
}

key_raw() {
	"$TIMEOUT" "$IO_S" "$FLASH" get HOST_SERDES 2>/dev/null | sed -n 's/^HOST_SERDES=//p' | head -n 1
}

# ---- the registers, through diag
#
# diag is INTERACTIVE and is fed on stdin, never as bare argv. Ours exits on
# EOF; the timeout is belt and braces against a hang that would stall the
# boot. Register and field names are ours (src/diag/tools/regnames.txt);
# the analog words are not in the register table, so they go by address.
sds_read() {
	printf "register get %s 1\n" "$1" | "$TIMEOUT" "$DIAG_S" "$DIAG" 2>/dev/null |
		sed -n "s/^0x[0-9a-fA-F]* *0x\([0-9a-fA-F]*\).*/\1/p" | head -n 1
}
# sds_put ADDR VALUE: one write; a failed one is logged and returns 1.
sds_put() {
	printf "register set %s %s\n" "$1" "$2" | "$TIMEOUT" "$DIAG_S" "$DIAG" >/dev/null 2>&1 && return 0
	echo "host-serdes: SerDes write $1 failed" >&2
	return 1
}
# sds_write ADDR VALUE: the same, for the sequences, which go on past a
# failed write and are judged by what reads back (sds_check).
sds_write() { sds_put "$1" "$2" || :; }
# read-modify-write: clear the bits in $2, set the bits in $3
sds_rmw() {
	cur=$(sds_read "$1")
	[ -n "$cur" ] || { echo "host-serdes: SerDes read $1 failed mid-sequence" >&2; return 1; }
	sds_write "$1" "$(( (0x$cur & ~$2) | $3 ))"
}

# mode_vars MODE: the words that differ between the modes. Every other
# word of the sequence is the same in all four.
#
#   SDS_MODE  HOST_SERDES_MODE 0x214, under 0xa11f: PCIE_SELECT bit15,
#             HOLD_CLK_GLITCH bit13, PHY_SIDE_SEL bit8, LINK_MODE [4:0].
#             Fiber 1G 0x4; 2500BASE-X 0x16; HiSGMII 0x12 with
#             PHY_SIDE_SEL, 0x112; SGMII 0x2
#   SDS_FIB   HOST_FIBER_CTRL 0x21c00 POWER_DOWN bit11: 1 in HiSGMII, 0
#             else (AUTONEG, bit12, is set after the sequence, below)
#   SDS_TX    PON_FIBER_EXT_TX 0x22e4c TX_MODE [15:14]: 1 in 2500BASE-X
#             and HiSGMII, 0 at 1G
#   SDS_ANA   0x215b4, the TX amplitude word: 0x1264 (Fiber 1G and SGMII),
#             0x1764, 0x1564
#   SDS_ANF   HOST_LANE_AN_CTRL 0x21808 bit 8, in-band negotiation forced off on
#             the host lane: 0x100 in HiSGMII and SGMII, 0 else (sds_anf,
#             below)
#   SDS_SHP   0x02d8b8 bit 19, the 2.5G override of the second egress
#             shaper register of the host port: 0x80000 in 2500basex and
#             hisgmii, 0 at 1G (sds_shp, below)
#
# SGMII is LAN SerDes mode 7 of the stock firmware of a DFP-34X-2C3. That
# mode leaves 0x21c00 and 0x22e4c alone, as mode 4 does; the words here are
# the Fiber 1G ones, so every change of mode ends the same. Frames passed
# with them and with the HiSGMII ones (docs/SWITCH.md, "SGMII").
mode_vars() {
	case $1 in
	2500basex) SDS_MODE=0x16  SDS_FIB=0x0   SDS_TX=0x4000 SDS_ANA=0x1764 SDS_ANF=0x0   SDS_SHP=0x80000 ;;
	hisgmii)   SDS_MODE=0x112 SDS_FIB=0x800 SDS_TX=0x4000 SDS_ANA=0x1564 SDS_ANF=0x100 SDS_SHP=0x80000 ;;
	sgmii)     SDS_MODE=0x2   SDS_FIB=0x0   SDS_TX=0x0    SDS_ANA=0x1264 SDS_ANF=0x100 SDS_SHP=0x0 ;;
	*)         SDS_MODE=0x4   SDS_FIB=0x0   SDS_TX=0x0    SDS_ANA=0x1264 SDS_ANF=0x0   SDS_SHP=0x0 ;;
	esac
}

# sds_target MODE: addr mask want, one per line: the registers hold want
# under mask once the mode is set. Every target was read back from a stick
# running that mode, but for the analog words of SGMII, which are the ones
# the stock firmware writes. The two 3.125 Gbaud modes, 2500BASE-X and
# HiSGMII, also program the 3.125G analog page (0x21700, 0x2170c, 0x21718) before
# the mode is selected, and end with a receive pulse (0x21500 0x10, 0x30,
# 0). The pulse is a sequence, not a state: the word reads 0 after it, and
# is not compared.
#
# HOST_LANE_AN_CTRL 0x21808 bit 8, in-band negotiation forced off on the host
# lane (0x70e0 out of reset, bit 8 clear): set in HiSGMII, as the stock
# HSGQ kernel does in its LAN SerDes mode 4 (0x70e0 -> 0x71e0). Newer hosts
# passed frames only with it, the 3.125G page and the receive pulse
# together; which of the three they need is not isolated
# (docs/QUALIFICATION.md). Set in SGMII too, as the stock firmware does in
# its mode 7. Clear in Fiber 1G and 2500BASE-X, so a change out of HiSGMII
# or SGMII (a trial, its revert, the boot watch, reapply) does not leave it
# set. Compared under 0x100 in all four modes.
#
# 0x02d8b8 bit 19, the 2.5G override of the host port shaper (docs/SWITCH.md,
# "UNI limits"): set in 2500BASE-X and HiSGMII, clear at 1G, compared
# under 0x80000 alone. Bits 18..0 are the OMCI rate of the host port
# (odi_sw_uni_shape_set), which is why the mask leaves them out: a rate the
# OLT set is not drift. It is in the table so that status and the boot check
# see a mode whose bit is wrong and run the sequence, and every change of mode
# (trial, revert, boot watch, keeper, reapply) writes it through sds_seq.
sds_target() {
	mode_vars "$1"
	cat <<EOF
0x214   0xa11f      $SDS_MODE
0x110   0x1         0x1
0x21c00 0x800       $SDS_FIB
0x22e4c 0xc000      $SDS_TX
0x21680 0xffffffff  0x0
0x2168c 0xffffffff  0x3001
0x21698 0xffffffff  0x68
0x215b8 0xffffffff  0x98c5
0x215b4 0xffffffff  $SDS_ANA
0x215bc 0xffffffff  0x400f
0x215e4 0xffffffff  0xfc00
0x21808 0x100       $SDS_ANF
0x2d8b8 0x80000     $SDS_SHP
EOF
	case $1 in 2500basex|hisgmii)
		cat <<EOF
0x21700 0xffffffff  0x1800
0x2170c 0xffffffff  0x7b01
0x21718 0xffffffff  0x168
EOF
	esac
}

# sds_check MODE: prints "ok", "differs: <list>" or "unreadable"
sds_check() {
	diff=""
	for line in $(sds_target "$1" | tr -s ' ' ',' | grep .); do
		a=${line%%,*}; rest=${line#*,}; m=${rest%%,*}; w=${rest#*,}
		cur=$(sds_read "$a")
		[ -n "$cur" ] || { echo unreadable; return; }
		[ $(( 0x$cur & m )) -eq $(( w )) ] || diff="$diff $a=0x$cur"
	done
	if [ -z "$diff" ]; then echo ok; else echo "differs:$diff"; fi
}

# sds_seq MODE: the sequence, whole and IN ORDER: the order is the mode-set
# procedure (park the mode at 0x1f, program the analog block, then select
# the mode), not a list of independent fixes. For Fiber 1G it is the
# thirteen writes of the stock mode set, value for value.
sds_seq() {
	mode_vars "$1"
	sds_rmw 0x214 0x0 0x2000 &&
	sds_rmw 0x214 0x801f 0x1f &&
	sds_rmw 0x21c00 0x800 "$SDS_FIB" &&
	sds_rmw 0x22e4c 0xc000 "$SDS_TX" &&
	sds_write 0x21680 0x0 &&
	sds_write 0x2168c 0x3001 &&
	sds_write 0x21698 0x68 &&
	sds_write 0x215b8 0x98c5 &&
	sds_write 0x215b4 "$SDS_ANA" &&
	sds_write 0x215bc 0x400f &&
	sds_write 0x215e4 0xfc00 &&
	case $1 in 2500basex|hisgmii)
		sds_write 0x21700 0x1800 && sds_write 0x2170c 0x7b01 && sds_write 0x21718 0x168
	esac &&
	sds_rmw 0x214 0xa11f "$SDS_MODE" &&
	sds_rmw 0x110 0x0 0x1 &&
	case $1 in 2500basex|hisgmii)
		sds_write 0x21500 0x10 && sds_write 0x21500 0x30 && sds_write 0x21500 0x0
	esac &&
	sds_shp "$SDS_SHP" &&
	sds_anf "$SDS_ANF"
}

# sds_bit ADDR MASK WANT: the bit MASK of ADDR := WANT (MASK or 0),
# read-modify-write, the other bits as read. Set: always written. Clear:
# written only when the bit reads set, so the Fiber 1G sequence from a stick
# that never ran another mode stays the stock one, write for write.
sds_bit() {
	if [ "$3" != 0x0 ]; then
		sds_rmw "$1" "$2" "$3"
		return
	fi
	cur=$(sds_read "$1")
	[ -n "$cur" ] || { echo "host-serdes: SerDes read $1 failed mid-sequence" >&2; return 1; }
	[ $(( 0x$cur & $2 )) -eq 0 ] || sds_write "$1" "$(( 0x$cur & ~$2 ))"
}

# sds_anf WANT: 0x21808 bit 8 := WANT (0x100 or 0).
sds_anf() { sds_bit 0x21808 0x100 "$1"; }

# sds_shp WANT: 0x02d8b8 bit 19 := WANT (0x80000 or 0). Last but one in the
# sequence, so that 0x21808 stays the last write.
sds_shp() { sds_bit 0x2d8b8 0x80000 "$1"; }

# sds_relatch MODE: the lane parked and started again in MODE, one of the
# SerDes modes (sds_mode, below): HOLD_CLK_GLITCH set, LINK_MODE parked (0x1f), 20 ms, then the
# mode word (SDS_MODE under 0xa11f, the other bits as read) with the clock
# running. On a lane in MODE that is the word it held. It is not the word
# read back: a re-latch cut before its restore (a diag timeout, a failed
# write) leaves the lane parked, and the next one starts it again. A lane
# started before the host sends 3.125 Gbaud does not sync when the host
# starts later (a host port switched to 2.5G by hand after the stick, as a
# trial asks), in 2500BASE-X and in HiSGMII alike; started again while the
# host sends, it syncs within seconds. Run only on a lane in MODE whose bit
# 17 read clear, under the lock: its own read of 0x214 looks at bit 17
# again, and a lane that synced since the caller read it is left alone,
# so a lane in sync is never touched. Returns 0 once re-latched, 2 when
# that read found the lane in sync (nothing written), and 1 when the read
# or any write fails; the restore is written even after a failed park.
sds_relatch() {
	mode_vars "$1"
	cur=$(sds_read 0x214)
	[ -n "$cur" ] || return 1
	[ $(( 0x$cur & 0x20000 )) -eq 0 ] || return 2
	rl=0
	sds_put 0x214 "$(printf '0x%x' $(( 0x$cur | 0x2000 )))" || rl=1
	sds_put 0x214 "$(printf '0x%x' $(( ((0x$cur | 0x2000) & ~0x801f) | 0x1f )))" || rl=1
	usleep 20000 2>/dev/null || "$SLEEP" 1
	sds_put 0x214 "$(printf '0x%x' $(( (0x$cur & ~0xa11f) | $SDS_MODE )))" || rl=1
	return "$rl"
}

# apply_boot MODE: what the boot does. Every register is read first; if all
# of them already hold MODE (the normal Fiber 1G case after the stock image
# or U-Boot configured it), nothing is written. Otherwise the sequence is
# applied whole. Returns 0 when the registers read back as MODE, 1 when
# they do not after the sequence, 2 when they could not be read (and
# nothing was written).
apply_boot() {
	l=$(label "$1")
	state=$(sds_check "$1")
	case $state in
	ok)
		if [ "$1" = fiber1g ]; then say "SerDes already Fiber 1G (option 1)"
		else say "SerDes already $l"; fi
		return 0
		;;
	unreadable)
		echo "host-serdes: could not read the SerDes registers, leaving them alone" >&2
		return 2
		;;
	esac
	if [ "$1" = fiber1g ]; then
		echo "host-serdes: SerDes not in Fiber 1G (${state#differs: }), applying lan_sds_mode_set(1)" >&2
	else
		echo "host-serdes: SerDes not in $l (${state#differs: }), applying its sequence" >&2
	fi
	sds_seq "$1"
	after=$(sds_check "$1")
	if [ "$after" = ok ]; then
		say "SerDes now $l"
		return 0
	fi
	echo "host-serdes: SerDes still not $l after the sequence ($after)" >&2
	return 1
}

# ---- the kernel parameters

param_ok() { [ -w "$PARAM_DIR/host_forced" ] && [ -w "$PARAM_DIR/host_autoneg" ]; }

# param_write NAME 0|1
param_write() {
	# shellcheck disable=SC2016 # the inner shell expands them
	"$TIMEOUT" "$IO_S" sh -c 'echo "$1" > "$2"' _ "$2" "$PARAM_DIR/$1" 2>/dev/null
}

param_read() {
	"$TIMEOUT" "$IO_S" cat "$PARAM_DIR/$1" 2>/dev/null | sed -n '1s/^\([YN01]\)$/\1/p'
}

# The host-autoneg.sh state: what it last ran (on/off) and its phase. Read
# with the shell alone, under the shared lock.
an_field() {
	_v=$2
	if [ -f "$AN_STATE" ]; then
		while IFS='=' read -r _k _x; do
			[ "$_k" = "$1" ] && _v=$_x
		done < "$AN_STATE"
	fi
	echo "$_v"
}

# port_for MODE: the port side and the PCS auto-negotiation for MODE, after
# its sequence: the force (off in fiber1g, on in the others), then the
# auto-negotiation bit (off in 2500basex, on in hisgmii and sgmii, and in
# fiber1g what host-autoneg.sh last ran). Each write is one sysfs write the
# kernel applies at once, and writes nothing when the bit already holds
# the value; host_forced N while already N is not written at all.
port_for() {
	case $1 in
	2500basex) param_write host_forced 1 && param_write host_autoneg 0 ;;
	hisgmii|sgmii) param_write host_forced 1 && param_write host_autoneg 1 ;;
	*)
		# Cleared unless it reads as clear: a value that cannot be
		# read is as likely the force a trial left. A kernel without
		# the parameter has nothing to clear.
		if [ -e "$PARAM_DIR/host_forced" ]; then
			case $(param_read host_forced) in
			N|0) ;;
			*) param_write host_forced 0 || return 1 ;;
			esac
		fi
		if [ "$(an_field running on)" = off ]; then param_write host_autoneg 0
		else param_write host_autoneg 1; fi
		;;
	esac
}

# switch_to MODE: a live change (a trial, its revert, the boot watch,
# reapply): the sequence unconditionally, the port side, then the read
# back. Returns 1 when the registers do not read back as MODE or the port
# side could not be written, and says which in unverified.
switch_to() {
	unverified=
	sds_seq "$1"
	port_for "$1" || unverified="port side (host_forced, host_autoneg) could not be written"
	[ "$(sds_check "$1")" = ok ] || unverified="registers did not all read back"
	[ -z "$unverified" ]
}

# sds_sync: bit 17 of 0x214, the lane in sync: 1, 0, or nothing when the
# read failed.
sds_sync() {
	v=$(sds_read 0x214)
	[ -n "$v" ] || return 0
	if [ $(( 0x$v & 0x20000 )) -ne 0 ]; then echo 1; else echo 0; fi
}

# sds_mode MODE: true for the modes whose link is bit 17, 2500basex,
# hisgmii and sgmii. In HiSGMII bit 17 reads set with the lane in sync whether or
# not frames pass, and without 0x21808 bit 8 they did not pass; the
# sequence sets that bit, and with it the stick RX counter moved in 601 of
# 655 reads with bit 17 set (the rest: the copper side of the converter
# unplugged, and the second after a sync) and in 3 of 257 with it clear,
# the read at a drop (#478, an LL-XS2510 behind an LL-25SFMC). In SGMII
# the bit read set on a linked stick (0x214 0x00260002) and clear with the
# host port off (#680); in both modes it can read set with no frame received
# after the host reset its port (docs/SWITCH.md, "A link with no frames").
sds_mode() { case $1 in 2500basex|hisgmii|sgmii) return 0 ;; esac; return 1; }

# link MODE: 1, 0, or nothing when the read failed.
link() {
	case $1 in
	2500basex|hisgmii|sgmii) sds_sync ;;
	*) "$TIMEOUT" "$IO_S" cat "$PARAM_DIR/host_link" 2>/dev/null | sed -n '1s/^\([01]\)$/\1/p' ;;
	esac
}

link_source() {
	case $1 in
	2500basex|hisgmii|sgmii) echo serdes_sync ;;
	*)         echo host_link ;;
	esac
}

# ---- auto: the candidates
#
# A candidate is a mode and, for Fiber 1G, the auto-negotiation:
# 2500basex, fiber1g-an, fiber1g-forced. cand in the state file is the one
# applied, seek is searching, settled (link and frames from the host) or
# quiet (link, and no frame yet).

cand_mode() { case $1 in 2500basex) echo 2500basex ;; *) echo fiber1g ;; esac; }
cand_label() {
	case $1 in
	fiber1g-an)     echo "Fiber 1G" ;;
	fiber1g-forced) echo "Fiber 1G with no negotiation" ;;
	*)              label "$1" ;;
	esac
}

# The order of the search. HOST_AUTONEG=off says the host does not
# negotiate: the forced Fiber 1G goes first then.
auto_order() {
	if [ "$("$TIMEOUT" "$IO_S" "$FLASH" get HOST_AUTONEG 2>/dev/null)" = HOST_AUTONEG=off ]; then
		echo "2500basex fiber1g-forced fiber1g-an"
	else
		echo "2500basex fiber1g-an fiber1g-forced"
	fi
}

# cand_apply CAND: under the lock. The port side first and the whole
# sequence after it, so that the lane is parked and latched again with the
# negotiation word already in place, between the two Fiber 1G candidates
# too. The order of the two parameters does not matter for PAUSE: the
# kernel applies that policy again on a write of either one. Returns 1 as
# switch_to does, with unverified set.
cand_apply() {
	unverified=
	_m=$(cand_mode "$1")
	case $1 in
	2500basex) param_write host_autoneg 0 && param_write host_forced 1 ;;
	*)
		case $(param_read host_forced) in
		N|0) : ;;
		*) param_write host_forced 0 ;;
		esac &&
		if [ "$1" = fiber1g-forced ]; then param_write host_autoneg 0
		else param_write host_autoneg 1; fi
		;;
	esac || unverified="port side (host_forced, host_autoneg) could not be written"
	sds_seq "$_m"
	[ "$(sds_check "$_m")" = ok ] || unverified="registers did not all read back"
	[ -z "$unverified" ]
}

# cand_link CAND: 1, 0, or nothing. Fiber 1G with no negotiation takes the
# lane in sync as well as the port link: what a forced PCS reports to the
# port with no host is not measured.
cand_link() {
	case $1 in
	2500basex) sds_sync ;;
	fiber1g-forced)
		_l=$(link fiber1g)
		[ "$_l" != 1 ] || _l=$(sds_sync)
		echo "$_l"
		;;
	*) link fiber1g ;;
	esac
}

# The bytes the host port took in from the host; nothing when the kernel
# does not say. Compared as text only: it is a 64-bit counter.
rx_octets() {
	"$TIMEOUT" "$IO_S" cat "$MIB" 2>/dev/null | sed -n 's/^ctr ifInOctets //p'
}

# frames_in: whether the host sent a byte since auto_mark. A kernel with no
# counter file answers yes, the link alone decides there. A read that fails
# is no proof either way: taken as one, a single timeout would keep a
# candidate that passes nothing for as long as its link stays up.
frames_in() {
	[ -e "$MIB" ] || return 0
	a_rx=$(rx_octets)
	[ -n "$a_rx" ] || return 1
	[ -n "$a_base" ] || { a_base=$a_rx; return 1; }
	[ "$a_rx" != "$a_base" ]
}

# uni_locked: an OLT lock of the Ethernet UNI holds the port link down (the
# LINK select bit set and the forced LINK value 0, port 0). No candidate
# can link then, and the search waits.
uni_locked() {
	_s=$(sds_read 0x1b4)
	_a=$(sds_read 0x180)
	[ -n "$_s" ] && [ -n "$_a" ] && [ $(( 0x$_s & 0x10 )) -ne 0 ] && [ $(( 0x$_a & 0x10 )) -eq 0 ]
}

# ---- auto: the search, one step (auto_tick), run by the keeper and by the
# window of a trial of auto. It keeps its own counts in the a_ variables;
# what another process needs is in the state file.

a_order='' a_seen='' a_ctx=steady a_id='' a_max=3600 a_start='' a_wait=$AUTO_QUIET_S

# Sleep SECONDS, not past what the caller has left (a_max).
a_sleep() {
	if [ "$1" -gt "$a_max" ]; then "$SLEEP" "$a_max"; else "$SLEEP" "$1"; fi
}

auto_first() { echo "${a_order%% *}"; }
auto_next() {
	_hit=''
	for _c in $a_order; do
		[ -z "$_hit" ] || { echo "$_c"; return; }
		[ "$_c" != "$1" ] || _hit=1
	done
	auto_first
}

auto_dwell() {
	_d=$AUTO_DWELL_S
	[ "$cand" != fiber1g-forced ] || _d=$AUTO_FORCED_S
	# Longer by 0, 2 and 4 s from one round to the next: a host that
	# hunts between speeds itself must not stay in step with the search.
	_d=$(( _d + (a_round % 3) * 2 ))
	[ $(( $(uptime_s) - a_start )) -lt "$AUTO_SLOW_S" ] || _d=$(( _d * 3 ))
	echo "$_d"
}

# The counts of a new search.
auto_reset() { a_round=0 a_tried=0 a_silent='' a_start=$(uptime_s); }
# The counts of the candidate just applied or found in the state file.
auto_mark() {
	a_seen="$seek:$cand" a_t0=$(uptime_s) a_base=$(rx_octets) a_linked='' a_lost=0
}

# auto_lock: the lock, and the search still the one that runs: the stored
# mode in phase steady, or the trial of auto a_id in its window. 1 without it.
auto_lock() {
	lock_try
	[ $? != 1 ] || return 1
	load
	case $a_ctx:$phase in
	steady:steady) [ "$setting" != auto ] || return 0 ;;
	trial:trial) [ "$trial_id" != "$a_id" ] || return 0 ;;
	esac
	unlock
	return 1
}

# auto_switch CAND SEEK [EVENT TEXT]: apply CAND.
auto_switch() {
	auto_lock || return 1
	cand=$1 seek=$2
	cand_apply "$cand" || say "$(cand_label "$cand"): its $unverified" >&2
	running=$(cand_mode "$cand")
	[ -z "${3:-}" ] || event "$3" "$4"
	save
	unlock
	auto_mark
}

auto_settle() {
	auto_lock || return 0
	seek=settled
	event auto_link "linked in $(cand_label "$cand"), with frames from the host, after $(( $(uptime_s) - a_start )) s"
	save
	unlock
	a_wait=$AUTO_QUIET_S
	auto_mark
}

# Searching: the candidate is kept once it has the link twice, a second
# apart, and a frame from the host. One that links with no frame by the end
# of its try is remembered, and after a whole round with no better one the
# first of those is kept (seek=quiet).
auto_seek() {
	a_sleep 1
	a_l=$(cand_link "$cand")
	if [ "$a_l" = 1 ]; then
		a_sleep 1
		a_l=$(cand_link "$cand")
	fi
	if [ "$a_l" = 1 ]; then
		if frames_in; then
			auto_settle
			return
		fi
		a_linked=1
	fi
	[ $(( $(uptime_s) - a_t0 )) -ge "$(auto_dwell)" ] || return 0
	[ -z "$a_linked" ] || [ -n "$a_silent" ] || a_silent=$cand
	a_n=$(auto_next "$cand")
	# A round is three tries, wherever the search started from.
	a_tried=$((a_tried + 1))
	if [ $(( a_tried % 3 )) = 0 ]; then
		if [ -n "$a_silent" ]; then
			auto_switch "$a_silent" quiet auto_quiet "a link in $(cand_label "$a_silent") and no frame from the host; keeping it, searching again in $a_wait s if none comes"
			return 0
		fi
		a_round=$((a_round + 1))
	fi
	auto_switch "$a_n" searching
}

# Settled or quiet: the link is watched. A 2500basex lane out of sync is
# latched again, as the keeper does. Lost for AUTO_LOST_TICKS ticks, the
# search starts again from the candidate it had.
auto_hold() {
	a_sleep "$RESYNC_S"
	a_l=$(cand_link "$cand")
	if [ "$a_l" = 0 ]; then
		a_sleep 1
		a_l=$(cand_link "$cand")
	fi
	if [ "$a_l" = 1 ]; then
		a_lost=0
		[ "$seek" = quiet ] || return 0
		if frames_in; then
			auto_settle
		elif [ $(( $(uptime_s) - a_t0 )) -ge "$a_wait" ]; then
			auto_reset
			auto_switch "$(auto_first)" searching auto_search "still no frame from the host in $(cand_label "$cand"); searching again" || return 0
			a_wait=$((a_wait * 2))
			[ "$a_wait" -le "$AUTO_QUIET_MAX_S" ] || a_wait=$AUTO_QUIET_MAX_S
		fi
		return 0
	fi
	[ "$a_l" = 0 ] || return 0
	a_lost=$((a_lost + 1))
	if [ "$a_lost" -ge "$AUTO_LOST_TICKS" ]; then
		auto_reset
		auto_switch "$cand" searching auto_lost "the link in $(cand_label "$cand") stayed down; searching again"
		return 0
	fi
	[ "$cand" = 2500basex ] || return 0
	auto_lock || return 0
	sds_relatch 2500basex
	[ $? != 1 ] || say "the lane could not be re-latched" >&2
	unlock
}

# auto_tick: one step, with the state loaded. An OLT lock of the UNI stops
# the counts.
auto_tick() {
	if uni_locked; then
		a_sleep "$RESYNC_S"
		a_seen=''
		return 0
	fi
	[ -n "$a_order" ] || a_order=$(auto_order)
	[ -n "$a_start" ] || auto_reset
	[ "$a_seen" = "$seek:$cand" ] || auto_mark
	case $seek in
	settled|quiet) auto_hold ;;
	*) auto_seek ;;
	esac
}

# auto_window ID SECONDS: the window of a trial of auto.
auto_window() {
	a_ctx=trial a_id=$1
	_end=$(( $(uptime_s) + $2 ))
	while :; do
		a_max=$(( _end - $(uptime_s) ))
		[ "$a_max" -gt 0 ] || return 0
		load
		if [ "$phase" != trial ] || [ "$trial_id" != "$1" ]; then
			return 0
		fi
		auto_tick
	done
}

# ---- the state file, /var/run/host-serdes

clear_trial() { trial_mode='' trial_prev='' trial_id='' trial_deadline=''; }

load() {
	setting=fiber1g running=fiber1g phase=steady fallback=0 fb_linked=''
	clear_trial
	watch_until='' seek='' cand='' ev='' ev_up='' ev_msg=''
	state_load
}
save() { state_save; }

# ---- boot

boot() {
	locked=0
	if lock_try; then locked=1; else say "no lock ($LOCKFILE); applying anyway, the boot needs the link" >&2; fi
	load
	raw=$(key_raw)
	setting=$(parse "$raw")
	running=fiber1g phase=steady fallback=0
	clear_trial
	watch_until='' seek='' cand=''
	ev=boot ev_up=$(uptime_s) ev_msg=""
	if ! valid "$raw"; then
		event bad_value "HOST_SERDES=$raw is not fiber1g, 2500basex, hisgmii, sgmii or auto; running Fiber 1G"
	fi
	if [ -f "$SDS_OFF" ]; then
		running=unmanaged
		event sds_off "$SDS_OFF: nothing written to the host port, HOST_SERDES not applied"
		boot_end
		return 0
	fi
	if [ ! -x "$DIAG" ]; then
		running=unmanaged
		event no_diag "no $DIAG: nothing written to the host port"
		boot_end
		return 0
	fi
	mode=$setting
	if [ -f "$SAFE_FLAG" ]; then
		mode=fiber1g
		event safe_mode_boot "a safe-mode boot: Fiber 1G, nothing applied, trials refused (HOST_SERDES=${raw:-unset})"
	elif [ "$mode" != fiber1g ] && ! param_ok; then
		mode=fiber1g
		event no_kernel "this kernel has no odi_switch.host_forced; running Fiber 1G"
	fi
	if [ "$mode" = auto ]; then
		boot_auto
		return 0
	fi
	apply_boot "$mode"
	rc=$?
	if [ "$rc" = 2 ]; then
		running=unknown
		[ "$mode" = fiber1g ] || event apply_failed "could not read the registers; nothing written, $(label "$mode") not applied"
		boot_end
		return 0
	fi
	running=$mode
	if [ "$mode" = fiber1g ]; then
		# The default is not an event: the port side and the
		# auto-negotiation are left to the kernel and host-autoneg.sh.
		[ "$ev" != boot ] || ev_msg="Fiber 1G"
		boot_end
		return 0
	fi
	port_for "$mode" || event apply_failed "could not write odi_switch.host_forced or host_autoneg for $(label "$mode")"
	[ "$rc" = 0 ] || event apply_unverified "the $(label "$mode") registers did not all read back; carrying on in that mode"
	phase=watch
	watch_until=$(( $(uptime_s) + WATCH_MAX_S ))
	if [ "$mode" = 2500basex ]; then
		event applied "2500BASE-X, port forced, auto-negotiation off; watching the SerDes sync for ${WATCH_S} s"
	else
		event applied "$(label "$mode"), port forced; watching the SerDes sync for ${WATCH_S} s"
	fi
	boot_end
	spawn watch
	return 0
}

# boot_auto: the first candidate, and the keeper to search from there.
boot_auto() {
	if [ "$(sds_check fiber1g)" = unreadable ]; then
		running=unknown
		event apply_failed "could not read the registers; nothing written, no search"
		boot_end
		return 0
	fi
	a_order=$(auto_order)
	cand=$(auto_first) seek=searching
	cand_apply "$cand" || event apply_unverified "$(cand_label "$cand"): its $unverified; searching all the same"
	running=$(cand_mode "$cand")
	event auto_search "searching the link mode of the host, $(cand_label "$cand") first"
	boot_end
	spawn keep
}

boot_end() {
	save
	[ "$locked" = 0 ] || unlock
}

# watch: the boot watch of a SerDes mode (above). Each phase polls the link
# of the mode it runs once a second.
watch() {
	t0=$(uptime_s)
	lock
	load
	unlock
	[ "$phase" = watch ] || return 0
	mode=$running
	while :; do
		i=0
		while :; do
			# Bit 17 of a lane out of sync can read set once (docs/SWITCH.md,
			# "The re-latch"): in a SerDes mode a sync is read again a
			# second later.
			if [ "$(link "$mode")" = 1 ] && { ! sds_mode "$mode" ||
				{ "$SLEEP" 1; i=$((i + 1)); [ "$(link "$mode")" = 1 ]; }; }; then
				lock
				load
				if [ "$phase" != watch ]; then
					unlock
					return 0
				fi
				phase=steady watch_until=
				if [ "$mode" = "$setting" ]; then
					fallback=0 fb_linked=""
					event serdes_link "the host SerDes is in sync in $(label "$mode") after $(( $(uptime_s) - t0 )) s"
				else
					fallback=1 fb_linked=1
					event fallback "no sync in $(label "$setting"); the host linked in $(label "$mode") after $(( $(uptime_s) - t0 )) s. HOST_SERDES stays $setting"
				fi
				save
				unlock
				spawn keep
				return 0
			fi
			[ "$i" -lt "$WATCH_S" ] || break
			"$SLEEP" 1
			i=$((i + 1))
			# A host that started to send after this phase
			# started the lane: start it again, every RESYNC_S s, while out
			# of sync.
			# lock_try counts with i as well, so i is kept aside around it:
			# reset, it would restart the phase at every re-latch and
			# Fiber 1G would never be tried.
			if sds_mode "$mode" && [ "$i" -lt "$WATCH_S" ] &&
				[ $(( i % RESYNC_S )) -eq 0 ] && [ "$(link "$mode")" = 0 ]; then
				w_i=$i
				lock_try
				w_rc=$?
				i=$w_i
				if [ "$w_rc" != 1 ]; then
					load
					if [ "$phase" != watch ]; then
						unlock
						return 0
					fi
					sds_relatch "$mode"
					[ $? != 1 ] || say "the lane could not be re-latched" >&2
					unlock
				fi
			fi
		done
		lock
		load
		if [ "$phase" != watch ]; then
			unlock
			return 0
		fi
		if [ $(( $(uptime_s) - t0 )) -ge "$WATCH_MAX_S" ]; then
			[ "$running" = fiber1g ] || switch_to fiber1g || true
			running=fiber1g fallback=1 fb_linked="" phase=steady watch_until=
			event fallback_nolink "no host link in either mode for $(( $(uptime_s) - t0 )) s; staying on Fiber 1G. HOST_SERDES stays $setting"
			save
			unlock
			return 0
		fi
		if [ "$mode" = "$setting" ]; then mode=fiber1g; else mode=$setting; fi
		switch_to "$mode" || say "$(label "$mode"): its $unverified" >&2
		running=$mode
		if [ "$mode" = "$setting" ]; then fallback=0; else fallback=1; fi
		event watch_switch "no host link for ${WATCH_S} s; trying $(label "$mode")"
		save
		unlock
	done
}

# ---- the trial

# refuse_busy: exit when the port is not ours to change now. Called under
# the lock, with the state loaded.
refuse_busy() {
	case $phase in
	watch) unlock; die "the boot watch is still deciding the mode (until uptime $watch_until s); try again after it" ;;
	trial) unlock; die "a trial of $trial_mode is already running; confirm or revert it first" ;;
	reapply) unlock; die "a reapply is running; try again in a few seconds" ;;
	esac
	case $running in
	unmanaged|unknown) unlock; die "this boot does not manage the host SerDes (running=$running, event=$ev)" ;;
	esac
	case $(an_field phase steady) in
	watch|trial) unlock; die "host-autoneg.sh has a trial or its boot watch running; try again after it" ;;
	esac
}

# precheck MODE: what a live change needs, before the lock.
precheck() {
	[ ! -f "$SDS_OFF" ] || die "$SDS_OFF is set: the host SerDes is left alone"
	[ -x "$DIAG" ] || die "no $DIAG"
	[ "$1" = fiber1g ] || param_ok || die "this kernel has no odi_switch.host_forced"
	[ ! -f "$SAFE_FLAG" ] || die "this is a safe-mode boot: it runs Fiber 1G; reboot to the saved configuration first"
}

try() {
	mode=${1:-} secs=${2:-$TRIAL_S}
	case $mode in fiber1g|2500basex|hisgmii|sgmii|auto) ;; *) die "usage: host-serdes.sh try fiber1g|2500basex|hisgmii|sgmii|auto [SECONDS]" ;; esac
	case $secs in ''|*[!0-9]*) die "SECONDS must be a number" ;; esac
	[ "$secs" -ge 10 ] && [ "$secs" -le "$TRIAL_MAX_S" ] || die "SECONDS must be 10 to $TRIAL_MAX_S"
	precheck "$mode"
	lock
	load
	refuse_busy
	if [ "$mode" = "$setting" ] && { [ "$mode" = "$running" ] || [ "$mode" = auto ]; }; then
		unlock
		say "already $mode, nothing to try (reapply runs its sequence again)"
		return 0
	fi
	up=$(uptime_s)
	trial_id="$up.$$" trial_mode=$mode trial_prev=$running
	# Under auto the way back is the search, from the candidate it had.
	[ "$setting" != auto ] || trial_prev=auto
	[ "$mode" != auto ] || seek='' cand=''
	# pending until trial_apply ran: the mode name alone does not say
	# that a trial out of auto was applied.
	[ "$mode" = auto ] || [ "$setting" != auto ] || seek=pending
	trial_deadline=$(( up + 1 + secs ))
	phase=trial
	event trial_started "trying $(label "$mode") for $secs s: confirm (host-serdes.sh confirm) or it reverts to $(label "$trial_prev")"
	save
	unlock
	spawn trial-run "$trial_id" "$secs"
	return 0
}

# The trial run (trial_run, trial-lib.sh): the switch, then the window.
trial_apply() {
	if [ "$trial_mode" != auto ]; then
		# Out of auto: the port side first, as back_to_prev does.
		if [ "$seek" = pending ]; then
			seek=''
			port_for "$trial_mode" || :
		fi
		switch_to "$trial_mode"
		return
	fi
	a_order=$(auto_order)
	cand=$(auto_first) seek=searching
	cand_apply "$cand"
}
# trial_window ID SECONDS: in a SerDes mode the window re-latches
# the lane every RESYNC_S s while bit 17 reads clear (sds_relatch, above):
# the host port is often switched to 2.5G by hand after the trial applied,
# over the link the trial just dropped. Fiber 1G sleeps the window as
# before. The window keeps its length; the expiry follows it as before.
trial_window() {
	[ "$trial_mode" != auto ] || { auto_window "$@"; return 0; }
	sds_mode "$trial_mode" || { "$SLEEP" "$2"; return 0; }
	w_id=$1 w_end=$(( $(uptime_s) + $2 )) w_n=0
	while :; do
		w_left=$(( w_end - $(uptime_s) ))
		[ "$w_left" -gt 0 ] || return 0
		[ "$w_left" -le "$RESYNC_S" ] || w_left=$RESYNC_S
		"$SLEEP" "$w_left"
		# Confirmed or reverted: the trial is over, so is the window.
		load
		if [ "$phase" != trial ] || [ "$trial_id" != "$w_id" ]; then
			return 0
		fi
		[ "$(sds_sync)" = 0 ] || continue
		# lock_try, not lock: a busy lock skips this re-latch; lock would
		# end the trial run here, before its expiry.
		lock_try
		[ $? != 1 ] || continue
		load
		if [ "$phase" != trial ] || [ "$trial_id" != "$w_id" ]; then
			unlock
			return 0
		fi
		if [ "$running" != "$trial_mode" ]; then
			unlock
			continue
		fi
		sds_relatch "$trial_mode"
		w_rc=$?
		unlock
		[ "$w_rc" != 1 ] || say "the lane could not be re-latched" >&2
		[ "$w_rc" != 2 ] || continue
		w_n=$((w_n + 1))
		[ "$w_n" != 1 ] || say "no sync in $(label "$trial_mode"): re-latching the lane every ${RESYNC_S} s until it syncs or the trial ends"
	done
}
trial_applied() {
	running=$trial_mode
	[ "$trial_mode" != auto ] || running=$(cand_mode "$cand")
	# expire and revert go by the file. If it cannot be written it still
	# says the mode before, and they would leave the port in the trial
	# mode: back at once. The expiry gets a second go at the file.
	save || back_to_prev trial_failed "could not write $STATE"
}
trial_apply_failed() {
	running=$trial_mode
	[ "$trial_mode" != auto ] || running=$(cand_mode "$cand")
	back_to_prev trial_failed "$(label "$trial_mode"): its ${unverified:-registers did not all read back}"
}

# back_to_prev NAME WHY: the mode before the trial, live. A sequence that
# does not read back, or a port side that cannot be written, is not "back
# to": the event is revert_unverified, as apply_unverified at boot, the port
# is taken to run that mode (reapply runs it again), and the status is 1. So
# it is when the state file cannot be written: the trial would still be
# there to confirm.
back_to_prev() {
	name=$1 why=$2 rc=0
	if [ "$trial_prev" = auto ]; then
		[ -n "$cand" ] || cand=$(a_order=$(auto_order); auto_first)
		cand_apply "$cand" || { name=revert_unverified rc=1; }
		running=$(cand_mode "$cand") seek=searching
	else
		# Out of auto the port may be in Fiber 1G with no negotiation:
		# the port side goes in before the lane is latched, and the
		# switch runs even when the mode name does not change.
		[ "$trial_mode" != auto ] || port_for "$trial_prev" || :
		if { [ "$running" != "$trial_prev" ] || [ "$trial_mode" = auto ]; } &&
			! switch_to "$trial_prev"; then
			name=revert_unverified rc=1
		fi
		running=$trial_prev seek='' cand=''
	fi
	phase=steady
	if [ "$rc" = 0 ]; then
		event "$name" "$why: back to $(label "$running"); HOST_SERDES unchanged ($setting)"
	else
		event "$name" "$why: back to $(label "$running"), but its $unverified (host-serdes.sh reapply runs the sequence again); HOST_SERDES unchanged ($setting)"
	fi
	back_to=$trial_prev
	clear_trial
	save || rc=1
	[ "$back_to" != auto ] || spawn keep
	return "$rc"
}

store() {
	v=$1
	"$TIMEOUT" "$IO_S" "$FLASH" set HOST_SERDES "$v" > /dev/null 2>&1
	[ "$(key_raw)" = "$v" ]
}

confirm() {
	lock
	load
	if [ "$phase" != trial ]; then
		unlock
		die "no trial is running"
	fi
	if [ "$trial_mode" = auto ]; then
		case $seek in
		settled|quiet) ;;
		*) unlock; die "the search has not found the link mode yet; confirm again in a few seconds" ;;
		esac
	elif [ "$running" != "$trial_mode" ] || [ "$seek" = pending ]; then
		unlock
		die "the trial mode is not applied yet; confirm again in a few seconds"
	fi
	if [ "$trial_mode" = fiber1g ]; then v=""; else v=$trial_mode; fi
	if ! store "$v"; then
		unlock
		die "could not store HOST_SERDES=$v; the trial carries on and reverts unless confirmed"
	fi
	setting=$trial_mode fallback=0 phase=steady
	[ "$setting" = auto ] || seek='' cand=''
	event trial_confirmed "$(label "$setting") confirmed and stored"
	clear_trial
	save
	unlock
	! { sds_mode "$setting" || [ "$setting" = auto ]; } || spawn keep
	return 0
}

# keep: the keeper of a link the boot watch found. A 2500basex, hisgmii or
# sgmii lane that loses the sync while the stick keeps power (the host port set
# to 1G and back to 2.5G, or disabled and enabled) did not sync again, in
# the runs, until it was re-latched, as in a trial (docs/SWITCH.md, "The
# re-latch"). Every RESYNC_S s, in phase steady, it reads bit 17; clear,
# and clear again a second later, it re-latches the lane, and again every
# RESYNC_S s until the bit reads set, and set again a second later. One
# event when the sync is lost and one when it is back. A lane in sync is
# never touched and the mode does not change. It acts under the lock and
# skips a tick when the lock is busy, and it ends once HOST_SERDES, in
# phase steady, is no longer a SerDes mode, or the running mode is neither
# that mode nor the Fiber 1G of a fallback. One keeper at a
# time, by a pid file (KEEP_PID) rather than a respawn entry: it starts
# only once the boot watch saw a link or a trial of a SerDes mode was
# confirmed, not with the boot, and it ends by itself.
#
# The fallback. A boot watch that linked in Fiber 1G (fallback=1) leaves
# the keeper watching host_link instead. A host that ran its port at 1G
# while the stick booted and moves it to 2.5G later (a UniFi gateway whose
# SFP+ port a tweak forces to 2.5G some time after its own boot) drops
# that link, and the stick stayed on Fiber 1G with no link until it
# rebooted. The UniFi script waits for the 1G link and switches its port
# to 2.5G right after it, so the link the watch saw (fb_linked=1 in the
# state) counts: the keeper may not see it up itself. Read down on
# FB_DOWN_TICKS ticks in a row (10 s and more; a short drop of a 1G host
# is not a move to 2.5G) and again under the lock, outside a host-autoneg.sh
# trial, it starts the boot watch again from the mode of the key, with its own
# WATCH_MAX_S. A working 1G link is never touched, and a fallback that
# never linked (fallback_nolink, fb_linked empty) is left as it is, also
# after a watch started again.
keep() {
	if [ -f "$KEEP_PID" ]; then
		k=$(cat "$KEEP_PID" 2>/dev/null)
		if [ -n "$k" ] && [ "$k" != "$$" ] && kill -0 "$k" 2>/dev/null; then
			say "a keeper runs already (pid $k)"
			return 0
		fi
	fi
	echo $$ > "$KEEP_PID" 2>/dev/null || say "could not write $KEEP_PID" >&2
	k_lost='' k_n=0 k_fd=0
	k_ev_from=0 k_ev_n=0 k_ev_out=0
	while :; do
		if [ "$KEEP_TICKS" -gt 0 ]; then
			[ "$k_n" -lt "$KEEP_TICKS" ] || break
			k_n=$((k_n + 1))
		fi
		load
		if [ "$setting" = auto ]; then
			case $phase:$running in
			steady:unmanaged|steady:unknown) break ;;
			steady:*) a_ctx=steady a_max=3600; auto_tick ;;
			*) a_seen=''; "$SLEEP" "$RESYNC_S" ;;
			esac
			continue
		fi
		"$SLEEP" "$RESYNC_S"
		load
		[ "$setting" != auto ] || continue
		sds_mode "$setting" || break
		if [ "$phase" != steady ]; then
			k_lost='' k_fd=0
			continue
		fi
		if [ "$running" = fiber1g ] && [ "$fallback" = 1 ]; then
			keep_fallback
			continue
		fi
		k_fd=0
		[ "$running" = "$setting" ] || break
		k_l=$(link "$setting")
		# One read is not a change yet, either way: a lane out of sync
		# reads bit 17 set for one read in fifteen to fifty (docs/SWITCH.md,
		# "The re-latch"). A lost sync, or one back, is read again a
		# second later.
		if { [ "$k_l" = 0 ] && [ -z "$k_lost" ]; } ||
			{ [ "$k_l" = 1 ] && [ -n "$k_lost" ]; }; then
			"$SLEEP" 1
			k_l=$(link "$setting")
		fi
		if [ "$k_l" = 1 ]; then
			if [ -n "$k_lost" ]; then
				keep_event serdes_back "the host SerDes is in sync again in $(label "$setting") after $(( $(uptime_s) - k_lost )) s" || continue
			fi
			k_lost=''
			continue
		fi
		[ "$k_l" = 0 ] || continue
		lock_try
		[ $? != 1 ] || continue
		load
		if [ "$phase" = steady ] && sds_mode "$setting" && [ "$running" = "$setting" ]; then
			# serdes_lost once the re-latch read bit 17 clear as well: a
			# lane in sync by then (2) is left alone, and no loss logged.
			sds_relatch "$setting"
			k_rc=$?
			[ "$k_rc" != 1 ] || say "the lane could not be re-latched" >&2
			if [ "$k_rc" != 2 ] && [ -z "$k_lost" ]; then
				k_lost=$(uptime_s)
				flap_event serdes_lost "the host SerDes lost the sync in $(label "$setting"); re-latching the lane every ${RESYNC_S} s until it syncs"
				save
			fi
		fi
		unlock
	done
	[ "$(cat "$KEEP_PID" 2>/dev/null)" != "$$" ] || rm -f "$KEEP_PID"
	return 0
}

# keep_fallback: one tick of the keeper on a Fiber 1G fallback. k_fd
# counts the ticks in a row the link read down; at FB_DOWN_TICKS, and the
# link still down under the lock, the boot watch starts again from the
# mode of the key. A host-autoneg.sh trial or boot watch drops the link on
# purpose: no tick of it counts. The keeper goes on: the watch spawns no
# second one.
an_busy() { case $(an_field phase steady) in watch|trial) return 0 ;; esac; return 1; }
keep_fallback() {
	if [ "$fb_linked" != 1 ] || an_busy || [ "$(link fiber1g)" != 0 ]; then
		k_fd=0
		return 0
	fi
	k_fd=$((k_fd + 1))
	[ "$k_fd" -ge "$FB_DOWN_TICKS" ] || return 0
	lock_try
	[ $? != 1 ] || return 0
	load
	k_fd=0
	if [ "$phase" != steady ] || ! sds_mode "$setting" ||
		[ "$running" != fiber1g ] || [ "$fallback" != 1 ] ||
		[ "$fb_linked" != 1 ] || an_busy || [ "$(link fiber1g)" != 0 ]; then
		unlock
		return 0
	fi
	switch_to "$setting" || say "$(label "$setting"): its $unverified" >&2
	running=$setting fallback=0 fb_linked="" phase=watch
	watch_until=$(( $(uptime_s) + WATCH_MAX_S ))
	event fallback_lost "the Fiber 1G link of the fallback stayed down; watching the $(label "$setting") sync again for ${WATCH_S} s"
	if ! save; then
		# The file still says the fallback, and the watch would not
		# start: the port goes back to Fiber 1G with it.
		switch_to fiber1g || say "Fiber 1G: its $unverified" >&2
		load
		unlock
		say "could not write $STATE; back on Fiber 1G" >&2
		return 0
	fi
	unlock
	spawn watch
	return 0
}

# flap_event NAME TEXT: event, for the lines a flapping link repeats. Past
# KEEP_EV_MAX of them in KEEP_EV_S the state still moves and nothing is
# written to the logs; the first line of a later window says how many were
# left out. The kernel counts every loss and return of the link too
# (odi_hostlink.c).
flap_event() {
	_now=$(uptime_s)
	if [ $(( _now - k_ev_from )) -ge "$KEEP_EV_S" ]; then
		k_ev_from=$_now k_ev_n=0
	fi
	k_ev_n=$(( k_ev_n + 1 ))
	if [ "$k_ev_n" -gt "$KEEP_EV_MAX" ]; then
		k_ev_out=$(( k_ev_out + 1 ))
		ev=$1 ev_up=$_now ev_msg=$2
		return 0
	fi
	if [ "$k_ev_out" -gt 0 ]; then
		event "$1" "$2 ($k_ev_out lines of a flapping link left out before this one)"
		k_ev_out=0
	else
		event "$1" "$2"
	fi
}

# keep_event NAME TEXT: an event of the keeper, saved under the lock in
# phase steady; 1 when the lock is busy, so the keeper tries again.
keep_event() {
	lock_try
	[ $? != 1 ] || return 1
	load
	if [ "$phase" = steady ]; then
		flap_event "$1" "$2"
		save
	fi
	unlock
	return 0
}

# reapply: the sequence of the running mode again, live, one second later
# (so this answer leaves first). No trial and nothing stored: it is the mode
# the port runs already, and a reboot applies the same one.
reapply() {
	[ ! -f "$SDS_OFF" ] || die "$SDS_OFF is set: the host SerDes is left alone"
	[ -x "$DIAG" ] || die "no $DIAG"
	lock
	load
	refuse_busy
	if [ "$running" != fiber1g ] && ! param_ok; then
		unlock
		die "this kernel has no odi_switch.host_forced"
	fi
	phase=reapply
	event reapply_started "running the $(label "$running") sequence again in a second"
	save
	unlock
	spawn reapply-run
	return 0
}

# The candidate of auto, not only its mode name, when auto runs.
reapply_apply() {
	if [ "$setting" = auto ] && [ -n "$cand" ]; then cand_apply "$cand"
	else switch_to "$running"; fi
}

reapply_run() {
	"$SLEEP" 1
	lock
	load
	if [ "$phase" != reapply ]; then
		unlock
		return 0
	fi
	phase=steady
	if reapply_apply; then
		event reapplied "the $(label "$running") sequence ran again and reads back"
	else
		event reapply_failed "the $(label "$running") sequence ran again, but its $unverified"
	fi
	save
	unlock
}

status() {
	load
	if [ ! -f "$STATE" ]; then
		setting=$(parse "$(key_raw)")
		running=unknown
	fi
	echo "setting=$setting"
	echo "running=$running"
	echo "phase=$phase"
	echo "fallback=$fallback"
	echo "trial_mode=$trial_mode"
	echo "trial_deadline=$trial_deadline"
	echo "watch_until=$watch_until"
	echo "search=$seek"
	echo "candidate=$cand"
	echo "uptime=$(uptime_s)"
	case $(param_read host_autoneg) in Y|1) echo "autoneg=on" ;; N|0) echo "autoneg=off" ;; *) echo "autoneg=unknown" ;; esac
	case $(param_read host_forced) in Y|1) echo "forced=1" ;; N|0) echo "forced=0" ;; *) echo "forced=unknown" ;; esac
	m=$running
	sds_mode "$m" || m=fiber1g
	l=$(link "$m")
	if [ -n "$cand" ] && { { [ "$phase" = trial ] && [ "$trial_mode" = auto ]; } ||
		{ [ "$phase" != trial ] && [ "$setting" = auto ]; }; }; then
		l=$(cand_link "$cand")
	fi
	echo "link=${l:-unknown}"
	echo "link_source=$(link_source "$m")"
	echo "event=$ev"
	echo "event_uptime=$ev_up"
	echo "message=$ev_msg"
	[ -f "$SAFE_FLAG" ] && echo "safe_mode_boot=1" || echo "safe_mode_boot=0"
	# Nothing starts a keeper again once it is gone: say whether one runs.
	k=$(cat "$KEEP_PID" 2>/dev/null)
	if [ -n "$k" ] && kill -0 "$k" 2>/dev/null; then
		echo "keeper=$k"
	else
		echo "keeper=none"
	fi
	return 0
}

case "${1:-}" in
boot)        boot ;;
watch)       watch ;;
keep)        keep ;;
try)        shift; try "$@" ;;
trial-run)   shift; trial_run "$@" ;;
expire)      shift; expire "$@" ;;
confirm)     confirm ;;
revert)      revert ;;
reapply)     reapply ;;
reapply-run) reapply_run ;;
status)      status ;;
parse)       parse "${2:-}" ;;
*)           echo "usage: $0 boot|try fiber1g|2500basex|hisgmii|sgmii|auto [SECONDS]|confirm|revert|reapply|status" >&2; exit 1 ;;
esac

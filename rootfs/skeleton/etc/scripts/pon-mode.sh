#!/bin/sh
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# pon-mode.sh -- which PON this stick boots as: prints `epon` or `gpon`.
#
# EPON takes two settings, both (docs/EPON.md):
#
#   PON_MODE 2            the stock key (1 GPON, 2 EPON), in the hardware
#                         settings, /etc/config/lastgood_hs.xml
#   EPON_MAC_ADDR=<mac>   an odi-only key, in /etc/config/odi.conf: the MAC
#                         address the EPON link registers with
#
# Anything else is GPON: another PON_MODE, no key, no store, PON_MODE 2
# without an EPON_MAC_ADDR that is a usable address, and every safe-mode
# boot. The second key is there for two reasons.
#
# PON_MODE 2 is not always a decision: the stock firmware rewrites PON_MODE
# to 2 by itself when it sees light and cannot sync (docs/kb/rtl9601-
# pondetect-pon-mode-rewrite.md), and a stick that went through that runs
# GPON on this image with a 2 in its store. It must keep doing so.
#
# And the address of the link is not ELAN_MAC_ADDR, though the stock
# firmware registers with that one. An operator may bind a line to the
# address of its own ONT, and the stick then has to register with that
# address; but ELAN_MAC_ADDR goes with MAC_KEY, which the stock firmware
# holds against it before it lets the ONU register, on GPON and on EPON. A
# stick whose ELAN_MAC_ADDR was changed for a line, without the MAC_KEY of
# the new address, is one the stock firmware no longer brings up. So the
# address for EPON is a key of this image, the stock two stay as the stick
# was made, and the way back to the stock firmware stays open.
#
#     flash set PON_MODE 2; flash set EPON_MAC_ADDR 02aabbccddee; reboot   EPON
#     flash set EPON_MAC_ADDR ""; reboot                                   GPON again
#
# Two users: the boot (rcs-lib.sh sources this file and runs one PON step
# list or the other) and the service scripts (omcid and igmpd only on a
# GPON boot, oamd only on an EPON one), which run it.
#
# Shell builtins only: the boot calls these on every start, and a GPON boot
# must run exactly the commands it ran before this file existed
# (test/rcs_trace_test.sh pins them).

# The store says EPON, whatever the boot makes of it.
pon_store_is_epon() {
	_hs=${HS:-/etc/config/lastgood_hs.xml}
	[ -r "$_hs" ] || return 1
	while IFS= read -r _line; do
		case $_line in
		*'Name="PON_MODE" Value="2"'*) return 0 ;;
		esac
	done < "$_hs"
	return 1
}

# pon_mac_usable VALUE: VALUE is an address a link can register with: six
# bytes in hex, run together or with a colon or a dash between every two,
# not a group address (the low bit of the first byte) and not all zeros.
# What oamd takes (src/epon/main.c), and what `flash set` lets in.
pon_mac_usable() {
	_pm_h='[0-9a-fA-F]'
	_pm_e='[02468aAcCeE]'
	# shellcheck disable=SC2254 # the two are patterns, on purpose
	case $1 in
	000000000000 | 00:00:00:00:00:00 | 00-00-00-00-00-00) return 1 ;;
	$_pm_h$_pm_e$_pm_h$_pm_h$_pm_h$_pm_h$_pm_h$_pm_h$_pm_h$_pm_h$_pm_h$_pm_h) return 0 ;;
	$_pm_h$_pm_e:$_pm_h$_pm_h:$_pm_h$_pm_h:$_pm_h$_pm_h:$_pm_h$_pm_h:$_pm_h$_pm_h) return 0 ;;
	$_pm_h$_pm_e-$_pm_h$_pm_h-$_pm_h$_pm_h-$_pm_h$_pm_h-$_pm_h$_pm_h-$_pm_h$_pm_h) return 0 ;;
	esac
	return 1
}

# pon_epon_mac: 0 when odi.conf has an EPON_MAC_ADDR that is usable, 1 when
# it has none (or an empty one), 2 when it has one that is not usable. The
# first line of the key is the one, as `flash get` reads it.
pon_epon_mac() {
	_conf=${ODI_CONF:-/etc/config/odi.conf}
	[ -r "$_conf" ] || return 1
	while IFS= read -r _line; do
		case $_line in
		EPON_MAC_ADDR=)
			return 1
			;;
		EPON_MAC_ADDR=*)
			pon_mac_usable "${_line#EPON_MAC_ADDR=}" && return 0
			return 2
			;;
		esac
	done < "$_conf"
	return 1
}

# A safe-mode boot (safe-mode.sh) is never an EPON boot: it exists to be
# reached, and the GPON path is the one that has run on hardware. The keys
# stay as they are; the next normal boot is EPON again.
pon_is_epon() {
	[ -f "${SAFE_FLAG:-/var/run/safe-mode}" ] && return 1
	pon_store_is_epon && pon_epon_mac
}

# Run, not sourced: print the mode. A sourcing shell has another $0.
case ${0##*/} in
pon-mode.sh)
	if pon_is_epon; then
		echo epon
	else
		echo gpon
	fi
	;;
esac

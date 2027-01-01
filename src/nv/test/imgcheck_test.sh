#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
#
# `nv imgcheck` as built for the stick, under qemu-user: the verb, the size it
# takes from /proc/mtd, its exit status and its usage. Run in the toolchain
# image from src/nv, with the images imgcheck_images.py made in build/img.
# qemu -L answers an open of /proc/mtd with the file under that directory.
set -u
fail=0
rm -rf build/qroot
mkdir -p build/qroot/proc
cat > build/qroot/proc/mtd <<'MTD'
dev:    size   erasesize  name
mtd4: 0014c000 00001000 "k0"
mtd5: 00274000 00001000 "r0"
mtd6: 00002000 00001000 "k1"
MTD
run() { qemu-mips-static -L build/qroot build/nv "$@"; }
t() {   # t <name> <want status> <want text> <image> <args...>
	name=$1 want=$2 text=$3 img=$4
	shift 4
	out=$(run "$@" < "build/img/$img" 2>&1)
	rc=$?
	case $out in
	*"$text"*) [ "$rc" = "$want" ] && { echo "ok    $name"; return; } ;;
	esac
	echo "FAIL  $name: status $rc, $out"
	fail=1
}
t "a whole kernel passes" 0 "kernel is whole" uImage imgcheck 0 kernel
t "a whole rootfs passes" 0 "rootfs is whole" rootfs imgcheck 0 rootfs
t "a damaged kernel is refused" 1 "REFUSED, kernel: uImage data CRC" uImage.bad imgcheck 0 kernel
t "a cut rootfs is refused" 1 "REFUSED, rootfs: shorter" rootfs.cut imgcheck 0 rootfs
t "the size is the one of the partition named" 1 "size runs past the partition" uImage imgcheck 1 kernel
t "a partition /proc/mtd does not have" 2 "no partition r1" rootfs imgcheck 1 rootfs
t "a slot that is not 0 or 1" 2 "takes 0 or 1" uImage imgcheck 2 kernel
t "a part that is neither" 2 "takes 0 or 1" uImage imgcheck 0 env
t "too few words" 2 "nv imgcheck slot kernel|rootfs" uImage imgcheck 0
t "the usage still names the fallback verb, which fwu.sh looks for" 1 "nv fallback [" uImage
rm -rf build/qroot
exit $fail

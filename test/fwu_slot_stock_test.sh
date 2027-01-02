#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# Putting the STOCK firmware back from a whole-flash file, run with the
# userland it runs on: the busybox, fwu_starter.sh and fwu.sh of an image of
# this tree and its MIPS nv, under qemu, on the kernel and root filesystem of a
# stock release tarball, into loop devices. The archive is the one the web UI
# sends: uImage and rootfs, each without its erased tail. The stock bytes are
# data here and are never run.
#
#   STICK_ROOTFS=dir  an unpacked root filesystem of an image of this tree
#   STOCK_TARS="a.tar b.tar"  stock release tarballs
#
# It needs `make -C src/nv nv`, docker and a privileged container (losetup,
# binfmt_misc). When something is missing it SKIPS with exit status 77.
set -u
cd "$(dirname "$0")/.." || exit 1

skip() { printf 'SKIP  %s\n' "$1"; printf '\nskipped -- this path was NOT verified\n'; exit 77; }

STICK=${STICK_ROOTFS:-}
[ -n "$STICK" ] && [ -x "$STICK/bin/busybox" ] || skip "set STICK_ROOTFS to an unpacked rootfs of an image"
[ -n "${STOCK_TARS:-}" ] || skip "set STOCK_TARS to stock release tarballs"
[ -x src/nv/build/nv ] || skip "no src/nv/build/nv (make -C src/nv nv)"
command -v docker >/dev/null 2>&1 || skip "docker is not available"

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
n=0
for f in $STOCK_TARS; do
	n=$((n + 1))
	cp "$f" "$T/stock$n.tar" || exit 1
done

docker run --rm --privileged --platform linux/amd64 \
	-v "$STICK:/stick:ro" -v "$T:/tars:ro" -v "$PWD:/src:ro" \
	-v "$PWD/tools/ci-apt.sh:/ci-apt.sh:ro" \
	debian:bookworm-slim bash /src/test/fwu_slot_stock_inner.sh

#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# Runs inside the privileged container. See test/fwu_slot_stock_test.sh.
set -u
pass=0
fail=0
ok()  { printf 'ok    %s\n' "$1"; pass=$((pass + 1)); }
bad() { printf 'FAIL  %s\n' "$1"; fail=$((fail + 1)); }

bash /ci-apt.sh qemu-user-static python3 >/dev/null 2>&1 || { bad "could not install qemu-user-static and python3"; exit 1; }

# binfmt_misc is kernel-global: registered here, and taken away on the way out
# (see fwu_stock_flash_inner.sh).
cleanup() {
	[ -e /proc/sys/fs/binfmt_misc/qmips ] && echo -1 > /proc/sys/fs/binfmt_misc/qmips
	losetup -D 2>/dev/null
	return 0
}
trap cleanup EXIT
mount -t binfmt_misc none /proc/sys/fs/binfmt_misc 2>/dev/null
printf '%s' ':qmips:M::\x7fELF\x01\x02\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x02\x00\x08:\xff\xff\xff\xff\xff\xff\xff\x00\xff\xff\xff\xff\xff\xff\xff\xff\xfe\xff\xff\xff:/usr/bin/qemu-mips-static:F' \
	> /proc/sys/fs/binfmt_misc/register 2>/dev/null
[ -e /proc/sys/fs/binfmt_misc/qmips ] || { echo "FAIL  could not register binfmt for mips"; exit 1; }

R=/root/stick
rm -rf "$R"; mkdir -p "$R"
cp -a /stick/. "$R"/
mkdir -p "$R/proc" "$R/dev" "$R/var/tmp" "$R/t/qroot/proc" "$R/etc/scripts"
rm -f "$R/dev/null"; mknod -m 666 "$R/dev/null" c 1 3
mknod -m 666 "$R/dev/zero" c 1 5 2>/dev/null
mount -t proc proc "$R/proc" 2>/dev/null
# The scripts and the nv of this tree over the ones of the image.
cp /src/rootfs/skeleton/etc/scripts/fwu_starter.sh "$R/etc/scripts/"
cp /src/image/fwu.sh "$R/etc/scripts/fwu.sh"
cp /src/src/nv/build/nv "$R/t/nv.real"
chmod 755 "$R/etc/scripts/fwu_starter.sh" "$R/etc/scripts/fwu.sh" "$R/t/nv.real"

cp /src/test/fixtures/fwu-proc-mtd.txt "$R/t/mtd"
cp /src/test/fixtures/fwu-meminfo.txt "$R/t/meminfo"
# What nv reads the partition sizes from (QEMU_LD_PREFIX answers the open).
cp "$R/t/mtd" "$R/t/qroot/proc/mtd"
echo "console=ttyS0,115200 root=31:5 rw" > "$R/t/cmdline"
# The environment is a stub; imgcheck is the real MIPS nv.
rm -f "$R/bin/nv"
cat > "$R/bin/nv" <<'STUB'
#!/bin/sh
case $1 in
imgcheck) QEMU_LD_PREFIX=/t/qroot exec /t/nv.real "$@" ;;
getenv)
	case $2 in sw_commit) echo sw_commit=0 ;; sw_active) echo sw_active=0 ;; sw_tryactive) echo sw_tryactive=2 ;; esac ;;
fallback) echo sw_commit=0 ;;
setenv) echo "$*" >> /t/setenv ;;
*) echo "Usage: nv getenv [parameter_name]"; echo "       nv fallback [parameter_name]"; exit 1 ;;
esac
STUB
cat > "$R/bin/flash_eraseall.stub" <<'STUB'
#!/bin/sh
tr '\000' '\377' < /dev/zero | dd of="$1" bs=4096 2>/dev/null
exit 0
STUB
rm -f "$R/bin/flash_eraseall" "$R/usr/sbin/flash_eraseall" "$R/sbin/flash_eraseall"
mv "$R/bin/flash_eraseall.stub" "$R/bin/flash_eraseall"
chmod 755 "$R/bin/nv" "$R/bin/flash_eraseall"

for i in 0 1 2 3 4 5 6 7; do
	[ -e "/dev/loop$i" ] || mknod "/dev/loop$i" b 7 "$i" 2>/dev/null
done
losetup -D 2>/dev/null
truncate -s $((0x14c000)) /root/p6.img
truncate -s $((0x274000)) /root/p7.img
L6=$(losetup --find --show /root/p6.img) || { echo "FAIL  losetup"; exit 1; }
L7=$(losetup --find --show /root/p7.img) || { echo "FAIL  losetup"; exit 1; }
mknod "$R/dev/mtd6" b "$(stat -c '%t' "$L6")" "$(stat -c '%T' "$L6")"
mknod "$R/dev/mtd7" b "$(stat -c '%t' "$L7")" "$(stat -c '%T' "$L7")"

for tar in /tars/stock*.tar; do
	name=${tar##*/}
	: > "$R/t/setenv"
	# The members a slot holds, cut as the web UI cuts them.
	python3 -I - "$tar" "$R/t" <<'PY' || { bad "$name: not a stock tarball"; continue; }
import io, sys, tarfile
src = tarfile.open(sys.argv[1])
with tarfile.open(sys.argv[2] + "/slot.tar", "w", format=tarfile.USTAR_FORMAT) as out:
    for m in ("uImage", "rootfs"):
        data = src.extractfile(m).read()
        open(sys.argv[2] + "/" + m, "wb").write(data)
        cut = data.rstrip(b"\xff")
        info = tarfile.TarInfo(m)
        info.size = len(cut)
        out.addfile(info, io.BytesIO(cut))
PY
	out=$(chroot "$R" /bin/ash -c \
		"PROC_MTD=/t/mtd PROC_MEMINFO=/t/meminfo PROC_CMDLINE=/t/cmdline FWU_DIR=/var/tmp/fwu.d FWU_LOG=/var/tmp/fwu.log FWU_STATE=/var/tmp/fwu.state SLOT_STATE=true /etc/scripts/fwu_starter.sh --foreground --slot-image 1 /t/slot.tar" 2>&1)
	rc=$?
	printf '%s\n' "$out" | sed 's/^/      /'
	if [ "$rc" = 0 ] && printf '%s\n' "$out" | grep -q 'kernel is whole' &&
	   printf '%s\n' "$out" | grep -q 'rootfs is whole' && ! printf '%s\n' "$out" | grep -q 'not found'; then
		ok "$name: the stock pair passes the checks and is written"
	else
		bad "$name: exit $rc"
	fi
	sync
	if python3 -I - "$R/t" "$L6" "$L7" <<'PY'
import sys
for member, dev in (("uImage", sys.argv[2]), ("rootfs", sys.argv[3])):
    want = open(sys.argv[1] + "/" + member, "rb").read()
    got = open(dev, "rb").read()
    if got[:len(want)] != want or set(got[len(want):]) - {0xff}:
        sys.exit(1)
PY
	then ok "$name: both partitions hold the stock bytes, then erased flash"
	else bad "$name: the partitions do not hold the stock bytes"; fi
	[ ! -s "$R/t/setenv" ] && ok "$name: nothing is set in the environment" || bad "$name: the environment was written"
done

printf '\n%d passed, %d failed\n' "$pass" "$fail"
[ "$fail" -eq 0 ]

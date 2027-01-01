#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# image/fwu.sh run by the upload page of the stock web UI: the image is at
# /tmp/rtktmp (or /tmp/img) plus six characters and the nv is the stock one. It must arm one
# trial boot and exit 1, since exit 0 makes the stock firmware set sw_commit,
# and refuse before the erase unless both env copies name the running slot.
# Every other way of running it must behave as before: exit 0, no env write.
#
# The env partitions here are text files with one entry per line. On the
# stick an entry ends in a NUL; test/fwu_stock_flash_test.sh covers that with
# the stock busybox, which the sed of this host does not stand in for.
set -u
cd "$(dirname "$0")/.." || exit 1
ROOT=$PWD
FWU=$ROOT/image/fwu.sh
T=$(mktemp -d)
# The path the stock firmware uses. mktemp creates it, so nothing is taken over.
WEB=$(mktemp /tmp/rtktmpXXXXXX) || exit 1
MADE=
# shellcheck disable=SC2086 # a list of paths this run created
trap 'rm -rf "$T"; rm -f "$WEB" $MADE' EXIT
pass=0; fail=0
SH=$(command -v sh)

B=$T/bin
mkdir -p "$B" "$T/img" "$T/dev"
# fwu.sh puts -O after the member name, which GNU and busybox tar accept and
# bsdtar (macOS) does not.
if tar --version 2>/dev/null | grep -q GNU; then
	ln -s "$(command -v tar)" "$B/tar"
elif p=$(command -v gtar); then
	ln -s "$p" "$B/tar"
else
	cat > "$B/tar" <<SHIM
#!/bin/sh
if [ "\$1" = -xf ] && [ "\$4" = -O ]; then exec $(command -v tar) -xOf "\$2" "\$3"; fi
exec $(command -v tar) "\$@"
SHIM
	chmod +x "$B/tar"
fi
for c in sed cksum cmp cat grep; do
	p=$(command -v "$c") || { echo "SKIP  host has no $c"; exit 0; }
	ln -s "$p" "$B/$c"
done
if p=$(command -v md5sum); then
	ln -s "$p" "$B/md5sum"
else
	printf '#!/bin/sh\nexec md5 -r\n' > "$B/md5sum"; chmod +x "$B/md5sum"
fi

# The nv: the stock one (no fallback verb) unless NV_OWN=1. It keeps its
# values in $T/env.<key> and logs every setenv. NV_SET=ignore is a setenv that
# changes nothing, NV_SET=wrong one that stores another value, NV_SET=stuck one
# that stores another value for the cancel too.
cat > "$B/nv" <<STUB
#!/bin/sh
if [ \$# = 0 ]; then
	echo "Usage: nv getenv [parameter_name]"
	[ "\${NV_OWN:-0}" = 1 ] && echo "       nv fallback [parameter_name]"
	exit 1
fi
case \$1 in
getenv)
	[ "\${NV_GET_RC:-0}" = 0 ] || exit "\$NV_GET_RC"
	[ -f "$T/env.\$2" ] && echo "\$2=\$(cat "$T/env.\$2")"
	exit 0 ;;
setenv)
	echo "\$2 \$3" >> "$T/setenv.log"
	case \${NV_SET:-ok} in
	ok) echo "\$3" > "$T/env.\$2" ;;
	stuck) echo 0 > "$T/env.\$2" ;;
	wrong) if [ "\$3" = 2 ]; then echo 2 > "$T/env.\$2"; else echo 0 > "$T/env.\$2"; fi ;;
	esac
	exit 0 ;;
fallback)
	[ "\${NV_OWN:-0}" = 1 ] && { echo "nv: no valid second copy of the environment"; exit 1; }
	echo "Usage: nv getenv [parameter_name]"; exit 1 ;;
*)
	echo "Usage: nv getenv [parameter_name]"; exit 1 ;;
esac
STUB
cat > "$B/flash_eraseall" <<STUB
#!/bin/sh
echo "ERASE \$1" >> "$T/erase.log"
printf 'EEEE' > "\$1"
exit 0
STUB
chmod +x "$B/nv" "$B/flash_eraseall"

cp "$ROOT/test/fixtures/fwu-proc-mtd.txt" "$T/mtd"
cp "$ROOT/test/fixtures/fwu-meminfo.txt" "$T/meminfo"
printf 'KERNEL-IMAGE-BYTES' > "$T/img/uImage"
printf 'ROOTFS-IMAGE-BYTES-LONGER' > "$T/img/rootfs"
( cd "$T/img" && tar -cf ../good.tar uImage rootfs &&
  for m in uImage rootfs; do "$B/md5sum" < "$m" | sed "s/ .*/  $m/"; done > md5.txt )
cp "$T/good.tar" "$WEB"

ENV_MTD=$(sed -n 's/^\(mtd[0-9]*\):.*"env"$/\1/p' "$T/mtd")
ENV2_MTD=$(sed -n 's/^\(mtd[0-9]*\):.*"env2"$/\1/p' "$T/mtd")

# A stick running slot 0 from the stock firmware, both env copies good.
reset() {
	rm -rf "${T:?}/dev"; mkdir "$T/dev"
	rm -f "$T"/env.* "$T/setenv.log" "$T/erase.log"
	: > "$T/setenv.log"; : > "$T/erase.log"
	echo 0 > "$T/env.sw_commit"
	echo 0 > "$T/env.sw_active"
	echo 2 > "$T/env.sw_tryactive"
	printf 'addmisc=x\nsw_active=0\nsw_commit=0\nsw_tryactive=2\n' > "$T/dev/$ENV_MTD"
	printf 'addmisc=x\nsw_active=0\nsw_commit=0\nsw_tryactive=2\n' > "$T/dev/$ENV2_MTD"
	echo "console=ttyS0,115200 root=31:5" > "$T/cmdline"
}
run() {   # run <tarball> [env...]
	tb=$1; shift
	( cd "$T/img" && env -i PATH="$B" PROC_MTD="$T/mtd" PROC_MEMINFO="$T/meminfo" \
	    PROC_CMDLINE="$T/cmdline" DEV_DIR="$T/dev" ODI_BUILD="$T/none" STOCK_CONF="$T/conf" \
	    "$@" "$SH" "$FWU" 1 "$tb" 2>&1 )
}
t() {   # t <name> <want> <got>
	if [ "$2" = "$3" ]; then echo "ok    $1"; pass=$((pass + 1))
	else echo "FAIL  $1"; echo "        want [$2]"; echo "        got  [$3]"; fail=$((fail + 1)); fi
}
has() { printf '%s' "$1" | grep -c -- "$2"; }
setenvs() { while read -r l; do printf '%s,' "$l"; done < "$T/setenv.log"; }
erases() { grep -c ERASE "$T/erase.log"; }

# The stock web page, good case.
reset
out=$(run "$WEB"); rc=$?
t "web page: a good install exits 1" "1" "$rc"
t "web page: one trial of the written slot is armed, nothing else is set" \
  "sw_tryactive 1," "$(setenvs)"
t "web page: sw_commit is left" "0" "$(cat "$T/env.sw_commit")"
t "web page: both partitions were written" "KERNEL-IMAGE-BYTES ROOTFS-IMAGE-BYTES-LONGER" \
  "$(cat "$T/dev/mtd6") $(cat "$T/dev/mtd7")"
t "web page: it says this is a trial and not an error" "1 1 0" \
  "$(has "$out" 'NOT AN ERROR') $(has "$out" 'exits 1 on purpose') $(has "$out" 'NOT active yet')"

# The other name the stock firmware has for an upload.
if IMG=$(mktemp /tmp/imgXXXXXX); then
	MADE="$MADE $IMG"
	cp "$T/good.tar" "$IMG"
	reset
	out=$(run "$IMG"); rc=$?
	t "web page, the copied upload: exit 1 with one trial armed" "1 sw_tryactive 1," "$rc $(setenvs)"
fi

# Armed only after both read-backs: a partition that cannot be written.
reset
mkdir "$T/dev/mtd7"
out=$(run "$WEB"); rc=$?
t "web page: a failed write arms nothing" "1 " "$rc $(setenvs)"
reset
mkdir "$T/dev/mtd6"
out=$(run "$WEB"); rc=$?
t "web page: a failed kernel write arms nothing" "1 1 " "$rc $(has "$out" 'WRITE FAILED') $(setenvs)"

# The trial cannot be armed: cancelled, still exit 1.
for how in ignore wrong; do
	reset
	out=$(run "$WEB" NV_SET=$how); rc=$?
	t "web page, setenv $how: exit 1" "1" "$rc"
	t "web page, setenv $how: the trial is cancelled" "sw_tryactive 1,sw_tryactive 2," "$(setenvs)"
	t "web page, setenv $how: it says so" "1 0" "$(has "$out" 'could NOT be armed') $(has "$out" 'NOT AN ERROR')"
	t "web page, setenv $how: the cancel read back" "1 0" \
	  "$(has "$out" 'Cancelled:') $(has "$out" 'cancel did not read back')"
done
reset
out=$(run "$WEB" NV_SET=stuck); rc=$?
t "web page, cancel does not read back: exit 1, not said to be cancelled" "1 0 1" \
  "$rc $(has "$out" 'Cancelled') $(has "$out" 'cancel did not read back')"

# Refusals before the erase: the revert target must be sure.
refused() {   # refused <name> <why> [env...]
	name=$1 why=$2; shift 2
	out=$(run "$WEB" "$@"); rc=$?
	t "web page: $name is refused" "1 0 0 " "$rc $( [ "$(has "$out" "$why")" -ge 1 ] && echo 0 || echo "no-message") $(erases) $(setenvs)"
}
reset; printf 'sw_commit=1\n' > "$T/dev/$ENV2_MTD"
refused "a fallback copy naming the other slot" "env2 partition does not say sw_commit=0"
reset; printf 'sw_commit=1\n' > "$T/dev/$ENV_MTD"
refused "an env partition naming the other slot" "env partition does not say sw_commit=0"
reset; printf 'addmisc=x\n' > "$T/dev/$ENV2_MTD"
refused "a fallback copy with no sw_commit" "env2 partition does not say"
reset; rm "$T/dev/$ENV2_MTD"
refused "a fallback copy that cannot be read" "env2 partition does not say"
reset; printf 'sw_commit=1\nsw_commit=0\n' > "$T/dev/$ENV2_MTD"
refused "a copy whose first sw_commit names the other slot" "env2 partition does not say"
# What is left behind the end of a list is not read after its first entry.
reset; printf 'addmisc=x\nsw_commit=0\n\nsw_commit=1\n' > "$T/dev/$ENV2_MTD"
out=$(run "$WEB"); rc=$?
t "web page: a stale sw_commit behind the live one is ignored" "1 sw_tryactive 1," "$rc $(setenvs)"
# No sw_commit in the list the nv reads, one left behind it: nv prints none.
reset; rm "$T/env.sw_commit"
printf 'addmisc=x\n\nsw_commit=0\n' > "$T/dev/$ENV_MTD"
refused "only a stale sw_commit in the copy nv reads" "nv getenv does not say sw_commit=0"
reset; rm "$T/env.sw_commit"
refused "a sw_commit nv does not print" "nv getenv does not say sw_commit=0"
reset; rm "$T/env.sw_commit"
refused "the same with FWU_FORCE=1" "nv getenv does not say sw_commit=0" FWU_FORCE=1
reset; echo 1 > "$T/env.sw_tryactive"
refused "a trial of the target slot already armed" "next reboot boots slot 1 once, as it is now"
reset
refused "a failed getenv" "nv getenv does not say sw_commit=0" NV_GET_RC=1
reset; echo "root=/dev/nowhere" > "$T/cmdline"; rm "$T/env.sw_active"
refused "an unknown running slot, FWU_FORCE=1 included" "running slot is not known" FWU_FORCE=1

# Everything that is not the stock web page: as before, exit 0, no env write.
as_before() {   # as_before <name> <tarball> [env...]
	name=$1 tb=$2; shift 2
	reset
	# No env partitions: nothing on this path may need them.
	rm "$T/dev/$ENV_MTD" "$T/dev/$ENV2_MTD"
	out=$(run "$tb" "$@"); rc=$?
	t "$name: exit 0, the environment not written" "0  1" "$rc $(setenvs) $(has "$out" 'NOT active yet')"
}
as_before "stock shell, fwu.sh by hand, a release file name" "$T/good.tar"
as_before "our nv, the stock path" "$WEB" NV_OWN=1
for f in /tmp/img.upload.tar /tmp/img.tar "${WEB}x" /tmp/img.v1.26; do
	if [ -e "$f" ]; then
		echo "skip  $f exists on this host, not touched"
		continue
	fi
	cp "$T/good.tar" "$f"; MADE="$MADE $f"
	as_before "stock nv, $f" "$f"
	rm -f "$f"
done

printf '\n%d passed, %d failed\n' "$pass" "$fail"
[ "$fail" -eq 0 ]

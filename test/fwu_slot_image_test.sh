#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# fwu_starter.sh --slot-image end to end: one firmware partition cut out of a
# whole-flash file, as the web UI sends it (a tar of uImage and rootfs), run
# through the real starter and the real fwu.sh.
#
# The partitions are plain files (DEV_DIR). nv is a stub for the environment,
# and its imgcheck is slot.c built for the host; flash_eraseall is a stub. A
# power cut is the flasher killed right before or after one step of the write.
set -u
cd "$(dirname "$0")/.." || exit 1
ROOT=$PWD
S=$ROOT/rootfs/skeleton/etc/scripts/fwu_starter.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0; fail=0

t() {   # t <name> <want-substring> <got>
	case $3 in
	*"$2"*) echo "ok    $1"; pass=$((pass + 1)) ;;
	*) echo "FAIL  $1"; echo "        want [$2]"; echo "$3" | sed 's/^/        /'; fail=$((fail + 1)) ;;
	esac
}
same() {   # same <name> <want> <got>
	if [ "$2" = "$3" ]; then echo "ok    $1"; pass=$((pass + 1))
	else echo "FAIL  $1: want [$2] got [$3]"; fail=$((fail + 1)); fi
}

B=$T/bin
mkdir -p "$B"
if ! tar --version 2>/dev/null | grep -q GNU; then
	# fwu.sh puts -O after the member name, which bsdtar does not take.
	if p=$(command -v gtar); then
		ln -s "$p" "$B/tar"
	else
		cat > "$B/tar" <<SHIM
#!/bin/sh
if [ "\$1" = -xf ] && [ "\$4" = -O ]; then exec $(command -v tar) -xOf "\$2" "\$3"; fi
exec $(command -v tar) "\$@"
SHIM
		chmod +x "$B/tar"
	fi
fi
command -v md5sum >/dev/null || { printf '#!/bin/sh\nexec md5 -r "$@"\n' > "$B/md5sum"; chmod +x "$B/md5sum"; }
command -v flock >/dev/null || { printf '#!/bin/sh\nexit 0\n' > "$B/flock"; chmod +x "$B/flock"; }
cc -std=c11 -Wall -Wextra -Werror -D_DEFAULT_SOURCE -o "$B/imgcheck_host" \
	src/nv/test/imgcheck_host.c src/nv/slot.c src/nv/env.c || exit 1

# The environment: NV_COMMIT, NV_TRY, NV_FALLBACK, as the starter test has them.
cat > "$B/nv" <<STUB
#!/bin/sh
case "\$1" in
getenv)
	case "\$2" in
	sw_commit) echo "sw_commit=\${NV_COMMIT-0}" ;;
	sw_active) echo "sw_active=\${NV_ACTIVE-0}" ;;
	sw_tryactive) echo "sw_tryactive=\${NV_TRY-2}" ;;
	esac ;;
fallback) echo "sw_commit=\${NV_FALLBACK-\${NV_COMMIT-0}}" ;;
imgcheck)
	case "\$3" in kernel) n=1359872 ;; *) n=2572288 ;; esac
	exec "$B/imgcheck_host" "\$3" "\$n" ;;
setenv) echo "setenv \$*" >> "$T/setenv" ;;
*) echo "Usage: nv getenv [name]"; echo "       nv fallback [name]"; exit 1 ;;
esac
STUB
# The stub erase: the partition is then all ff, as flash is. CUT names a step
# at which the power goes: "erase mtd6 before" or "... after".
cat > "$B/flash_eraseall" <<STUB
#!/bin/sh
d=\${1##*/}
echo "ERASE \$d" >> "$T/log"
[ "\${CUT:-}" != "erase \$d before" ] || { kill -9 \$PPID; exit 1; }
head -c 4096 /dev/zero | tr '\\000' '\\377' > "\$1"
[ "\${CUT:-}" != "erase \$d after" ] || { kill -9 \$PPID; exit 1; }
exit 0
STUB
chmod +x "$B/nv" "$B/flash_eraseall"

cp test/fixtures/fwu-proc-mtd.txt "$T/mtd"
cp test/fixtures/fwu-meminfo.txt "$T/meminfo"

# The images, and the archives the web UI would send.
python3 src/nv/test/imgcheck_images.py "$T/img" || exit 1
pack() {   # pack <tar> <kernel> <rootfs> [extra member]
	rm -rf "$T/p"; mkdir -p "$T/p"
	cp "$T/img/$2" "$T/p/uImage"
	[ -z "$3" ] || cp "$T/img/$3" "$T/p/rootfs"
	[ -z "${4:-}" ] || printf '#!/bin/sh\necho EVIL FLASHER\n' > "$T/p/$4"
	( cd "$T/p" && tar -cf "$T/$1" uImage ${3:+rootfs} ${4:+"$4"} )
}
: > "$T/img/empty"
head -c 300000 /dev/zero | tr '\000' '\377' > "$T/img/erased"
pack good.tar uImage rootfs
pack badk.tar uImage.bad rootfs
pack cutr.tar uImage rootfs.cut
pack emptyk.tar erased rootfs
pack emptyr.tar uImage erased
pack nor.tar uImage ""
pack evil.tar uImage rootfs fwu.sh
head -c 150000 "$T/good.tar" > "$T/cut.tar"

run() {   # run <slot> <tar>, root on r0 unless RUNNING says r1
	rm -rf "${T:?}/dev"; mkdir -p "$T/dev"
	for d in mtd4 mtd5 mtd6 mtd7; do printf 'OLD %s' "$d" > "$T/dev/$d"; done
	: > "$T/log"; : > "$T/setenv"
	echo "console=ttyS0 root=31:${RUNNING:-5}" > "$T/cmdline"
	env PATH="$B:$PATH" PROC_MTD="$T/mtd" PROC_MEMINFO="$T/meminfo" PROC_CMDLINE="$T/cmdline" DEV_DIR="$T/dev" \
	    NV="$B/nv" FWU_DIR="$T/fwu.d" FWU_LOG="$T/fwu.log" FWU_STATE="$T/fwu.state" SLOT_STATE=true \
	    FWU_SCRIPT="${FWU_SCRIPT-$ROOT/image/fwu.sh}" \
	    sh "$S" --foreground --slot-image "$1" "$T/$2" 2>&1
}
untouched() {   # the four partitions as run() made them, and nothing set
	echo "$(cat "$T/dev/mtd4" "$T/dev/mtd5" "$T/dev/mtd6" "$T/dev/mtd7" | tr -d '\377')|$(cat "$T/setenv")"
}
OLD='OLD mtd4OLD mtd5OLD mtd6OLD mtd7|'

out=$(run 1 good.tar); rc=$?
same "a good pair is written to slot 1" "0" "$rc"
t "by the flasher of the image" "written by $ROOT/image/fwu.sh" "$out"
same "kernel and rootfs are what was sent" "yes yes" \
	"$(cmp -s "$T/dev/mtd6" "$T/img/uImage" && echo yes) $(cmp -s "$T/dev/mtd7" "$T/img/rootfs" && echo yes)"
same "slot 0 and the environment are not touched" "OLD mtd4 OLD mtd5 " "$(cat "$T/dev/mtd4") $(cat "$T/dev/mtd5") $(cat "$T/setenv")"
out=$(RUNNING=7 NV_ACTIVE=1 NV_COMMIT=1 run 0 good.tar); rc=$?
same "running slot 1, it goes to slot 0" "0 yes yes" \
	"$rc $(cmp -s "$T/dev/mtd4" "$T/img/uImage" && echo yes) $(cmp -s "$T/dev/mtd5" "$T/img/rootfs" && echo yes)"

# The refusals of any write.
t "the running slot is refused" "running; write slot 1" "$(run 0 good.tar)"
same "  nothing touched" "$OLD" "$(untouched)"
# The starter refuses these, and fwu.sh behind it does again.
t "the committed slot is refused" "sw_commit is 1" "$(NV_COMMIT=1 NV_FALLBACK=0 run 1 good.tar)"
same "  nothing touched" "$OLD" "$(cat "$T/dev/mtd4" "$T/dev/mtd5" "$T/dev/mtd6" "$T/dev/mtd7")|"
NV_FALLBACK=1 run 1 good.tar > "$T/out"
t "the slot the fallback copy names is refused" "fallback environment copy" "$(cat "$T/out")"
same "  nothing touched" "$OLD" "$(untouched)"
NV_TRY=1 run 1 good.tar > "$T/out"
t "an armed slot is refused" "sw_tryactive is 1" "$(cat "$T/out")"
same "  nothing touched" "$OLD" "$(untouched)"
echo "MemTotal: 61000 kB" > "$T/meminfo"
t "another board is refused" "REFUSING" "$(run 1 good.tar)"
same "  nothing touched" "$OLD" "$(untouched)"
cp test/fixtures/fwu-meminfo.txt "$T/meminfo"

# The content, before anything is erased.
for c in "badk.tar|data CRC" "cutr.tar|shorter than its squashfs" "emptyk.tar|uImage magic" \
         "emptyr.tar|no squashfs magic" "nor.tar|rootfs" "cut.tar|"; do
	f=${c%%|*}
	out=$(run 1 "$f"); rc=$?
	same "$f is refused" "1" "$rc"
	t "  with the reason" "${c#*|}" "$out"
	same "  and nothing erased or written" "$OLD" "$(untouched)"
done
out=$(run 1 evil.tar); rc=$?
same "a fwu.sh inside the archive is not run" "0 0" "$rc $(printf '%s' "$out" | grep -c 'EVIL')"
out=$(FWU_SCRIPT="$T/none" run 1 good.tar); rc=$?
same "an image without the flasher refuses" "1" "$rc"
t "  and says so" "no $T/none on this image" "$out"
# An ordinary upload still needs its own fwu.sh: without --slot-image the same
# archive is refused.
out=$(env PATH="$B:$PATH" PROC_MTD="$T/mtd" PROC_CMDLINE="$T/cmdline" NV="$B/nv" FWU_DIR="$T/fwu.d" \
	FWU_LOG="$T/fwu.log" FWU_STATE="$T/fwu.state" SLOT_STATE=true sh "$S" --foreground 1 "$T/good.tar" 2>&1)
t "without --slot-image a pair is not an image" "has no fwu.sh and md5.txt" "$out"

# The web UI starts it in the background: the same checks are made there.
command -v setsid >/dev/null || { printf '#!/bin/sh\nexec "$@"\n' > "$B/setsid"; chmod +x "$B/setsid"; }
bg() {   # bg <tar>: start, then the state once it is no longer running
	rm -rf "${T:?}/dev"; mkdir -p "$T/dev"
	for d in mtd4 mtd5 mtd6 mtd7; do printf 'OLD %s' "$d" > "$T/dev/$d"; done
	: > "$T/setenv"; rm -f "$T/fwu.state"
	echo "console=ttyS0 root=31:5" > "$T/cmdline"
	env PATH="$B:$PATH" PROC_MTD="$T/mtd" PROC_MEMINFO="$T/meminfo" PROC_CMDLINE="$T/cmdline" DEV_DIR="$T/dev" \
	    NV="$B/nv" FWU_DIR="$T/fwu.d" FWU_LOG="$T/fwu.log" FWU_STATE="$T/fwu.state" SLOT_STATE=true \
	    FWU_SCRIPT="$ROOT/image/fwu.sh" sh "$S" --slot-image 1 "$T/$1" >/dev/null 2>&1
	n=0
	while [ "$n" -lt 100 ]; do
		case $(cat "$T/fwu.state" 2>/dev/null) in ok*|failed*) break ;; esac
		sleep 0.1; n=$((n + 1))
	done
	cut -d' ' -f1 "$T/fwu.state"
}
same "in the background a damaged kernel fails the write" "failed" "$(bg badk.tar)"
same "  with nothing erased or written" "$OLD" "$(untouched)"
same "and a good pair is written" "ok yes" "$(bg good.tar) $(cmp -s "$T/dev/mtd6" "$T/img/uImage" && echo yes)"

# No room to stage the flasher: nothing starts.
printf '#!/bin/sh\necho "cp: No space left on device" >&2\nexit 1\n' > "$B/cp"; chmod +x "$B/cp"
out=$(run 1 good.tar); rc=$?
rm "$B/cp"
same "a full /tmp refuses" "1" "$rc"
same "  with nothing touched" "$OLD" "$(untouched)"

# A power cut at each step of the write. The slot being written is left with a
# kernel U-Boot refuses (the same check its bootm makes), except the last cut,
# which is a finished write; slot 0 and the environment are never touched.
refused() { "$B/imgcheck_host" kernel 1359872 < "$T/dev/mtd6" >/dev/null 2>&1 && echo bootable || echo refused; }
for c in "erase mtd6 after" "erase mtd7 before" "erase mtd7 after"; do
	CUT=$c run 1 good.tar >/dev/null 2>&1
	same "cut at $c: slot 1 is refused by the bootloader" "refused" "$(refused)"
	same "  slot 0 and the environment untouched" "OLD mtd4OLD mtd5|" "$(cat "$T/dev/mtd4" "$T/dev/mtd5")|$(cat "$T/setenv")"
done
CUT="erase mtd6 before" run 1 good.tar >/dev/null 2>&1
same "cut before the first erase: slot 1 is as it was" "$OLD" "$(untouched)"
# During the two writes: tar sends half a member to the partition and the
# flasher dies.
[ -e "$B/tar" ] && mv "$B/tar" "$B/tar.real" || printf '#!/bin/sh\nexec %s "$@"\n' "$(command -v tar)" > "$B/tar.real"
chmod +x "$B/tar.real"
cat > "$B/tar" <<WRAP
#!/bin/sh
if [ "\$3" = "\${CUT_WRITE:-none}" ] && [ "\${4:-}" = -O ]; then
	n=\$((\$(cat "$T/tarcalls" 2>/dev/null || echo 0) + 1)); echo "\$n" > "$T/tarcalls"
	# The last two extractions of a member are the write and its read-back;
	# the ones before (md5, content, size) are counted by a run with no cut.
	if [ "\$n" = "\${CUT_CALL:-0}" ]; then
		"$B/tar.real" "\$@" | head -c 50000
		kill -9 \$PPID
		exit 1
	fi
fi
exec "$B/tar.real" "\$@"
WRAP
chmod +x "$B/tar"
for m in rootfs uImage; do
	rm -f "$T/tarcalls"
	CUT_WRITE=$m run 1 good.tar >/dev/null 2>&1
	last=$(cat "$T/tarcalls")
	rm -f "$T/tarcalls"
	CUT_WRITE=$m CUT_CALL=$((last - 1)) run 1 good.tar >/dev/null 2>&1
	d=mtd7; [ "$m" = rootfs ] || d=mtd6
	same "cut while writing $m: that partition holds a part of it" "50000" "$(wc -c < "$T/dev/$d" | tr -d ' ')"
	same "  slot 1 is refused by the bootloader" "refused" "$(refused)"
	same "  slot 0 and the environment untouched" "OLD mtd4OLD mtd5|" "$(cat "$T/dev/mtd4" "$T/dev/mtd5")|$(cat "$T/setenv")"
done

# The image must carry the flasher the starter runs. The qemu rootfs is put
# together by its own script, so the line of the image build is read here.
same "the image build installs the flasher" 1 \
	"$(grep -c '^install -m 755 "$ROOT/image/fwu.sh" "$STAGE/etc/scripts/fwu.sh"$' "$ROOT/image/build.sh")"

printf '\n%d passed, %d failed\n' "$pass" "$fail"
[ "$fail" -eq 0 ]

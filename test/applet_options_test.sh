#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
# The option check of tools/check-applets.py, on the busybox we built
# (out/busybox): the scripts pass it, and an option busybox does not have,
# planted in a script, fails it wherever it sits. With STOCK_ROOTFS set to
# an extracted stock root, what image/fwu.sh passes is tried there too.
# Needs docker: the probes run busybox under qemu-user in the toolchain
# image, with no network, as nobody, on a read-only tree.
set -u
cd "$(dirname "$0")/.." || exit 1
BB=out/busybox
[ -x "$BB" ] || { echo "FAIL  no $BB: make busybox first"; exit 1; }
IMG=$(toolchain/image.sh diag) || exit 1
# Inside the tree, not /tmp: the docker daemon may not see the /tmp of the caller.
T=$(mktemp -d out/applet-plant.XXXXXX) || exit 1
trap 'rm -rf "$T"' EXIT
chmod 755 "$T"
stock=()
stockarg=()
if [ -n "${STOCK_ROOTFS:-}" ]; then
	stock=(-v "$(cd "$STOCK_ROOTFS" && pwd):/stock:ro")
	stockarg=(--stock /stock)
fi
pass=0; fail=0

# check ARGS...: the tool with the probes, on those scripts.
check() {
	docker run --rm --network none --user 65534:65534 --stop-timeout 5 \
		-v "$PWD":/src:ro ${stock[@]+"${stock[@]}"} -w /src "$IMG" \
		timeout 120 python3 -I tools/check-applets.py --options "$BB" ${stockarg[@]+"${stockarg[@]}"} "$@" 2>&1
}
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; printf '%s\n' "$2" | sed 's/^/        /'; fail=$((fail + 1)); }

# The scripts the Makefile checks for commands, and the installer.
scripts=$(make -s --no-print-directory print-device-scripts) || exit 1
# shellcheck disable=SC2086 # a list of paths without spaces
if out=$(check rootfs/skeleton/etc/inittab $scripts image/fwu.sh); then
	printf '%s\n' "$out"; ok "every option the on-device scripts pass"
else no "every option the on-device scripts pass" "$out"; fi

# Each planted option fails the check, which names it. All in one
# run, so one container covers every case.
cat > "$T/plant.sh" <<'PLANT'
grep -Q x /etc/passwd
cat /etc/passwd | head -n 1 -Z
x=$(timeout -t 5 cat /etc/passwd)
sed -n -e 1p --no-such-long /etc/passwd
find /tmp -newerthan 1
read -t 1 -Y line
sort -rz9 /etc/passwd
[ -Z /etc/passwd ]
wc -c "$1" -Q
PLANT
chmod 644 "$T/plant.sh"
out=$(check "$T/plant.sh"); rc=$?
for want in 'grep -Q' 'head -Z' 'timeout -t' 'sed --no-such-long' 'find -newerthan' 'read -Y' \
	'sort -rz9' '\[ -Z' 'wc -Q'; do
	if [ "$rc" = 1 ] && printf '%s\n' "$out" | grep -q "plant.sh:[0-9]*: \`$want\`"; then
		ok "planted: $want"
	else no "planted: $want (rc $rc)" "$out"; fi
done

echo; echo "$pass passed, $fail failed"
[ "$fail" = 0 ]

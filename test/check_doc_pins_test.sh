#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/check-doc-pins.sh: the tracked tree passes, and a copy of the files
# it reads fails, naming the file, when one of them states another version:
# the kernel, the confd tag, a package row of the component table in
# docs/LICENSING.md, the dropbear version in docs/ACCESS.md. Needs bash.
set -u
cd "$(dirname "$0")/.." || exit 1
T=$(mktemp -d) || exit 1
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
TOOL=$PWD/tools/check-doc-pins.sh
FILES="README.md docs/COMPARISON.md docs/BUILDING.md docs/LICENSING.md docs/ACCESS.md
kernel/618/fetch.sh src/fetch-releases.sh packages/busybox/build.sh
packages/dropbear/build.sh packages/iproute2/build.sh"

# fresh: a new copy of the files the tool reads, under $T/w.
fresh() {
	rm -rf "$T/w"
	for f in $FILES; do
		mkdir -p "$T/w/$(dirname "$f")" && cp "$f" "$T/w/$f" || exit 1
	done
}
# sedi EXPR FILE: sed in place, for GNU and BSD sed alike.
sedi() { sed -i.bak -E "$1" "$2" && rm -f "$2.bak"; }
run() { out=$(cd "$T/w" && "$TOOL" 2>&1); rc=$?; }
ok() {
	if [ "$2" = "$3" ]; then echo "ok    $1"; pass=$((pass + 1))
	else echo "FAIL  $1: wanted '$2', got '$3'"; fail=$((fail + 1)); fi
}
# refused NAME WANTED: the last run failed and its output holds WANTED.
refused() {
	if [ "$rc" = 1 ] && printf '%s\n' "$out" | grep -qF -- "$2"; then
		echo "ok    refused: $1"; pass=$((pass + 1))
	else
		echo "FAIL  not refused: $1 (rc $rc, wanted: $2, got: $out)"; fail=$((fail + 1))
	fi
}

fresh; run
ok "the tracked files pass" "0:" "$rc:$out"

pinned() { sed -n 's/^VERSION=\([0-9][0-9.]*\)$/\1/p' "packages/$1/build.sh"; }

fresh; sedi "s/dropbear $(pinned dropbear)/dropbear 2020.81/" "$T/w/docs/ACCESS.md"; run
refused "another dropbear in docs/ACCESS.md" "docs/ACCESS.md names a dropbear other than the pinned $(pinned dropbear)"

fresh; sedi "s/dropbear [0-9.]+//" "$T/w/docs/ACCESS.md"; run
refused "no dropbear version in docs/ACCESS.md" "docs/ACCESS.md does not say \"dropbear $(pinned dropbear)\""

for pkg in busybox dropbear iproute2; do
	fresh; sedi "s/^(\| ${pkg}[^|]*\| )[0-9.]+ \|/\10.0.1 |/" "$T/w/docs/LICENSING.md"; run
	refused "another $pkg in the docs/LICENSING.md table" "docs/LICENSING.md names a $pkg other than the pinned $(pinned "$pkg")"
done

fresh; sedi "/^\| iproute2 /d" "$T/w/docs/LICENSING.md"; run
refused "no iproute2 row in docs/LICENSING.md" "docs/LICENSING.md has no table row for iproute2"

# A version pinned ahead of the docs, which is what a bump without the docs is.
fresh; sedi "s/^VERSION=.*/VERSION=9999.1/" "$T/w/packages/dropbear/build.sh"; run
refused "dropbear bumped, docs/LICENSING.md not" "docs/LICENSING.md names a dropbear other than the pinned 9999.1"
refused "dropbear bumped, docs/ACCESS.md not" "docs/ACCESS.md names a dropbear other than the pinned 9999.1"

fresh; sedi "s/^VERSION=6\.18\..*/VERSION=6.18.9999/" "$T/w/kernel/618/fetch.sh"; run
refused "kernel bumped, the docs not" "docs/BUILDING.md names a kernel other than the pinned 6.18.9999"

fresh; sedi "s/confd v[0-9.]+, metricsd/confd v0.0.1, metricsd/" "$T/w/docs/BUILDING.md"; run
refused "another confd tag in docs/BUILDING.md" "docs/BUILDING.md does not say"

echo
echo "check_doc_pins_test: $pass passed, $fail failed"
[ "$fail" = 0 ]

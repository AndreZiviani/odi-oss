#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# Docs that name a pinned version must name the pinned one. The kernel
# version is read from VERSION= in kernel/618/fetch.sh; every 6.18.N in
# README.md, docs/COMPARISON.md and docs/BUILDING.md has to equal it.
# docs/BUILDING.md also names the confd and metricsd tags, checked against
# src/fetch-releases.sh. The busybox, dropbear and iproute2 rows of the
# component table in docs/LICENSING.md, and the dropbear version in
# docs/ACCESS.md, are checked against VERSION= in packages/*/build.sh.
# Run by `make lint`; run from the repository root.
set -eu

status=0

kver=$(sed -n 's/^VERSION=\(6\.18\.[0-9][0-9]*\)$/\1/p' kernel/618/fetch.sh)
if [ -z "$kver" ]; then
	echo "check-doc-pins: no VERSION=6.18.N in kernel/618/fetch.sh" >&2
	exit 1
fi
for f in README.md docs/COMPARISON.md docs/BUILDING.md; do
	bad=$(grep -noE '6\.18\.[0-9]+' "$f" | grep -v ":$kver\$" || true)
	if [ -n "$bad" ]; then
		echo "check-doc-pins: $f names a kernel other than the pinned $kver:" >&2
		echo "$bad" >&2
		status=1
	fi
done

confd=$(sed -n 's/^CONFD_TAG=\${CONFD_TAG-\(v[0-9.]*\)}$/\1/p' src/fetch-releases.sh)
metricsd=$(sed -n 's/^METRICSD_TAG=\${METRICSD_TAG:-\(v[0-9.]*\)}$/\1/p' src/fetch-releases.sh)
if [ -z "$confd" ] || [ -z "$metricsd" ]; then
	echo "check-doc-pins: cannot read the confd/metricsd tags from src/fetch-releases.sh" >&2
	exit 1
fi
if ! grep -qF "confd $confd, metricsd $metricsd" docs/BUILDING.md; then
	echo "check-doc-pins: docs/BUILDING.md does not say \"confd $confd, metricsd $metricsd\"" >&2
	status=1
fi

# One table row per package in docs/LICENSING.md: | name ... | version | ...
# Other mentions in that file are left alone: a CVE note there is about the
# version it names.
for pkg in busybox dropbear iproute2; do
	pver=$(sed -n 's/^VERSION=\([0-9][0-9.]*\)$/\1/p' "packages/$pkg/build.sh")
	if [ -z "$pver" ]; then
		echo "check-doc-pins: no VERSION= in packages/$pkg/build.sh" >&2
		exit 1
	fi
	row=$(grep -nE "^\| ${pkg}[ |]" docs/LICENSING.md || true)
	if [ -z "$row" ]; then
		echo "check-doc-pins: docs/LICENSING.md has no table row for $pkg" >&2
		status=1
	elif ! printf '%s\n' "$row" | grep -qE "^[0-9]+:\| ${pkg}[^|]*\| ${pver//./\\.} \|"; then
		echo "check-doc-pins: docs/LICENSING.md names a $pkg other than the pinned $pver:" >&2
		echo "$row" >&2
		status=1
	fi
	if [ "$pkg" = dropbear ]; then
		bad=$(grep -noE 'dropbear [0-9]{4}\.[0-9]+' docs/ACCESS.md | grep -v ":dropbear $pver\$" || true)
		if [ -n "$bad" ]; then
			echo "check-doc-pins: docs/ACCESS.md names a dropbear other than the pinned $pver:" >&2
			echo "$bad" >&2
			status=1
		elif ! grep -qF "dropbear $pver" docs/ACCESS.md; then
			echo "check-doc-pins: docs/ACCESS.md does not say \"dropbear $pver\"" >&2
			status=1
		fi
	fi
done

exit "$status"

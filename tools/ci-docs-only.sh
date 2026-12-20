#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Decide whether a pull request changes documentation and nothing else, so
# that ci.yml can leave out the jobs that build and test code.
#
#   tools/ci-docs-only.sh [<merge commit>]
#
# <merge commit> defaults to HEAD. On a pull_request event the checkout is
# the test merge commit GitHub makes (refs/pull/N/merge): its first parent
# is the tip of the base branch, its second the head of the pull request.
# Its diff against the first parent is what merging the pull request would
# change on the base, in the same tree every other job tests.
#
# Exit 0 when every changed path is documentation. Exit 1 when anything
# else changed, and whenever the answer is not known: <merge commit> is not
# a merge, a parent is missing (a depth-1 clone), the diff fails, or it is
# empty. Every doubt runs every job.
#
# Documentation, and nothing else:
#   docs/**                    the manuals and their images
#   LICENSES/**                license texts (make lint still checks REUSE)
#   .github/ISSUE_TEMPLATE/**  issue forms, read by GitHub only
#   **/*.md                    any other markdown file, wherever it is,
#                              except in a tree that is copied into the
#                              image or the kernel: rootfs/skeleton/ (image/
#                              build.sh copies all of it) and kernel/extra/
#                              (kernel/build.sh copies all of it but the
#                              README.md files). A markdown file there is a
#                              shipped file, and is code.
# A path git prints quoted (unusual characters) matches none of these and
# counts as code.
#
# Renames are listed as a deletion and an addition (--no-renames): moving a
# source file into docs/ deletes code, and is not a documentation change.
#
# make lint reads the docs (links and anchors, the doc pins, REUSE). The
# lint and changelog jobs are not among the jobs this decides about; they
# run on every pull request.
set -uo pipefail

rev=${1:-HEAD}

if ! git rev-parse --verify --quiet "$rev^1^{commit}" >/dev/null ||
	! git rev-parse --verify --quiet "$rev^2^{commit}" >/dev/null; then
	echo "ci-docs-only: $rev is not a merge commit with both parents in this checkout; every job runs"
	exit 1
fi

if ! changed=$(git diff --no-renames --name-only "$rev^1" "$rev"); then
	echo "ci-docs-only: cannot diff $rev against its first parent; every job runs"
	exit 1
fi
if [ -z "$changed" ]; then
	echo "ci-docs-only: no changed paths; every job runs"
	exit 1
fi

code=0
while IFS= read -r f; do
	case $f in
	rootfs/skeleton/* | kernel/extra/*)
		if [ "${f##*/}" = README.md ] && [ "${f#rootfs/}" = "$f" ]; then
			echo "docs  $f"
		else
			echo "code  $f"
			code=1
		fi
		;;
	docs/* | LICENSES/* | .github/ISSUE_TEMPLATE/* | *.md)
		echo "docs  $f"
		;;
	*)
		echo "code  $f"
		code=1
		;;
	esac
done <<<"$changed"

if [ "$code" = 0 ]; then
	echo "ci-docs-only: documentation only; the jobs that build and test code are left out"
	exit 0
fi
echo "ci-docs-only: code changed; every job runs"
exit 1

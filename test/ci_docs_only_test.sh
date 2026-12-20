#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
#
# tools/ci-docs-only.sh against throwaway repositories. Each case is a
# branch merged into main with --no-ff, the shape of the test merge commit
# a pull_request checkout is on: documentation only (docs, top-level and
# nested markdown, an issue form, a license text, an image in docs/) must
# pass; C, a workflow, and a source file renamed into docs/ must not. A commit that is not a merge, and a depth-1
# clone whose parents are missing, must not pass either.
set -u
cd "$(dirname "$0")/.." || exit 1
S=$PWD/tools/ci-docs-only.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; fail=$((fail + 1)); }

g() { git -c user.name=t -c user.email=t@example.invalid -c commit.gpgsign=false "$@"; }

cd "$T" || exit 1
g init -q -b main repo
cd repo || exit 1
mkdir -p docs src test/fixtures/doc-links src/omci/test .github/workflows
seq 1 200 > src/a.c
echo base > docs/GUIDE.md
echo base > test/fixtures/doc-links/README.md
echo base > src/omci/test/README.md
echo base > .github/workflows/ci.yml
g add -A && g commit -q -m base

# case_ <paths...>: a branch off main that writes each path, merged
# into main with --no-ff; leaves HEAD on the merge commit.
n=0
case_() {
	n=$((n + 1))
	g checkout -q -b "c$n" main
	for p in "$@"; do
		mkdir -p "$(dirname "$p")"
		echo "change $n" >> "$p"
	done
	g add -A && g commit -q -m "c$n"
	g checkout -q --detach main
	g merge -q --no-ff -m "merge c$n" "c$n"
}

# expect <0|1> <description>: runs the script on HEAD.
expect() {
	"$S" > "$T/out" 2>&1
	rc=$?
	if [ "$rc" = "$1" ]; then ok "$2"; else no "$2 (exit $rc, wanted $1)"; cat "$T/out"; fi
}

case_ CHANGELOG.md docs/SETTINGS.md docs/QUALIFICATION.md
expect 0 "CHANGELOG.md and docs/: documentation only"

case_ .github/ISSUE_TEMPLATE/bug.yml AGENTS.md README.md docs/TOOLS.md
expect 0 "an issue form and top-level markdown: documentation only"

case_ LICENSES/GPL-2.0-only.txt docs/images/ui.png kernel/README.md tools/regdump/README.md
expect 0 "a license text, an image in docs/, nested READMEs: documentation only"

case_ rootfs/skeleton/etc/NOTE.md
expect 1 "markdown in the image skeleton: shipped, code"

case_ kernel/extra/drivers/odi/DRIVER.md
expect 1 "markdown in the kernel overlay (not README.md): code"

case_ kernel/extra/README.md
expect 0 "README.md of the kernel overlay: documentation only"

case_ src/a.c docs/TOOLS.md
expect 1 "C next to docs: code"

case_ .github/workflows/ci.yml
expect 1 "a workflow: code"

case_ test/fixtures/doc-links/README.md src/omci/test/README.md
expect 0 "markdown under test and fixtures directories: documentation only"

case_ REUSE.toml
expect 1 "REUSE.toml: code"

# A source file moved into docs/ unchanged: with rename detection the diff
# would name only docs/a.md.
g checkout -q -b mv main
g mv src/a.c docs/a.md
g commit -q -m mv
g checkout -q --detach main
g merge -q --no-ff -m "merge mv" mv
expect 1 "a source file renamed into docs/: code"

# Not a merge commit: what a push checkout would be.
g checkout -q c1
expect 1 "a commit that is not a merge: every job"

# A depth-1 clone of a documentation-only merge: its parents are missing.
g checkout -q main
g merge -q --no-ff -m "merge c2" c2
g clone -q --depth 1 --branch main "file://$T/repo" "$T/shallow" 2>/dev/null
(cd "$T/shallow" && "$S") > "$T/out" 2>&1
rc=$?
if [ "$rc" = 1 ]; then ok "a depth-1 clone without the parents: every job"
else no "a depth-1 clone without the parents: every job (exit $rc)"; cat "$T/out"; fi

# The same merge at depth 2, what ci.yml fetches: the answer is known.
g clone -q --depth 2 --branch main "file://$T/repo" "$T/depth2" 2>/dev/null
(cd "$T/depth2" && "$S") > "$T/out" 2>&1
rc=$?
if [ "$rc" = 0 ]; then ok "the same merge at depth 2: documentation only"
else no "the same merge at depth 2: documentation only (exit $rc)"; cat "$T/out"; fi

echo "ci-docs-only: $pass ok, $fail failed"
[ "$fail" = 0 ]

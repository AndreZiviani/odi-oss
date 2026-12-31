#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The ci job of .github/workflows/ci.yml is the one check the main ruleset
# requires. Two things keep it honest: every job of the file is in its
# needs list (except itself and the tag-only full and reproducible), so a
# new job cannot be forgotten; and its script, run here against made-up
# needs results, passes and fails where it should.
set -u
cd "$(dirname "$0")/.." || exit 1
Y=.github/workflows/ci.yml
pass=0; fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; fail=$((fail + 1)); }

jobs=$(awk '/^jobs:/{f=1;next} f&&/^  [a-z][a-z0-9-]*:[[:space:]]*$/{sub(/^  /,"");sub(/:.*/,"");print}' "$Y" | tr '\n' ' ')
needs=$(awk '/^  ci:[[:space:]]*$/{f=1;next} f&&/^    needs:/{print;exit} f&&/^  [a-z]/{exit}' "$Y" | sed 's/.*\[//;s/\].*//;s/,/ /g')
[ -n "$jobs" ] && [ -n "$needs" ] && ok "parsed jobs and the needs of ci" || no "could not parse $Y"
for j in $jobs; do
	case "$j" in ci|full|reproducible) continue ;; esac
	case " $needs " in
	*" $j "*) ok "ci needs $j" ;;
	*) no "job $j is not in the needs list of ci" ;;
	esac
done
for n in $needs; do
	case " $jobs " in
	*" $n "*) ;;
	*) no "ci needs $n, which is not a job" ;;
	esac
done

# The host job runs every part of make test-host.
parts=$(sed -n 's/^HOST_PARTS := //p' Makefile)
legs=$(sed -n 's/^ *part: \[\(.*\)\]$/\1/p' "$Y" | tr -d ,)
[ -n "$parts" ] && [ "$parts" = "$legs" ] && ok "the host job runs every part of test-host" \
	|| no "HOST_PARTS is $parts, the host job runs $legs"
# Both ways: a part with no target, and a target that no part list names, would
# each leave tests out of test-host.
targets=$(sed -n 's/^test-host-\([0-9][0-9]*\):.*/\1/p' Makefile | paste -s -d ' ' -)
[ "$targets" = "$parts" ] && ok "HOST_PARTS names every test-host-N target" \
	|| no "HOST_PARTS is $parts, the targets are $targets"

gate=$(mktemp)
trap 'rm -f "$gate"' EXIT
awk '/^  ci:[[:space:]]*$/{f=1} f&&/run: \|/{r=1;next} r&&/^  [a-z]/{exit} r{sub(/^          /,"");print}' "$Y" > "$gate"
[ -s "$gate" ] && ok "extracted the gate script" || no "no gate script found"

# mk <default> [job=result...]: a toJSON(needs) of every needed job.
mk() {
	local d=$1 j='{' n r o; shift
	for n in $needs; do
		r=$d
		for o in "$@"; do [ "${o%%=*}" = "$n" ] && r=${o#*=}; done
		j="$j\"$n\":{\"result\":\"$r\",\"outputs\":{}},"
	done
	echo "${j%,}}"
}
# t <expected rc> <name> <docs_only> <event> <needs json>
t() {
	NEEDS=$5 DOCS_ONLY=$3 EVENT=$4 bash -e "$gate" >/dev/null 2>&1
	[ $? = "$1" ] && ok "gate: $2" || no "gate: $2 (wanted rc $1)"
}
t 0 "all passed" false pull_request "$(mk success)"
t 0 "changelog skipped on a push" false push "$(mk success changelog=skipped)"
t 1 "changelog skipped on a pull request" false pull_request "$(mk success changelog=skipped)"
t 0 "documentation only" true pull_request "$(mk skipped changes=success changelog=success lint=success)"
t 1 "documentation only, changelog failed" true pull_request "$(mk skipped changes=success changelog=failure lint=success)"
t 1 "documentation only, lint skipped" true pull_request "$(mk skipped changes=success changelog=success)"
t 1 "one failed" false pull_request "$(mk success omci=failure)"
t 1 "one cancelled" false pull_request "$(mk success omci=cancelled)"
t 1 "build job skipped on a code change" false pull_request "$(mk success host=skipped)"

# VERSION is a file name under out/image: a branch with a slash, in a manual
# run, must not put a directory in it.
for f in "$Y" .github/workflows/release.yml; do
	line=$(sed -n 's/^ *run: \(.*"VERSION=.*\)$/\1/p' "$f")
	got=$(GITHUB_REF_NAME=feature/x GITHUB_ENV=/dev/stdout bash -c "$line" 2>&1)
	[ "$got" = VERSION=feature-x ] && ok "$f: no slash in VERSION" || no "$f: from feature/x: $got"
done

echo "ci_needs_test: $pass passed, $fail failed"
[ "$fail" = 0 ]

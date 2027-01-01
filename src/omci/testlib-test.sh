#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# Host test of testlib.sh itself: the helpers must fail the suite when the
# daemon is dead or a wait times out, and must not when the line shows up.
# No daemon and no container; a stub stands in for the qemu-user omcli.
# Run from anywhere: sh src/omci/testlib-test.sh
set -u
cd "$(dirname "$0")" || exit 1
T=$(mktemp -d) || exit 1
trap 'rm -rf "$T"' EXIT
bad=0
ck() {
	if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: got '$2', want '$3'"; bad=$((bad + 1)); fi
}

# Each case runs the helpers in a fresh shell, as a suite does, and prints
# the failure count they left. Q is the command that stands in for qemu-user.
run() { # <Q> <body>
	WAIT_S=1 Q=$1 sh -c '. ./testlib.sh; fail=0; log=$1; shift; '"$2" _ "$T/log" 2>/dev/null | tail -1
}

: > "$T/log"
ck "a wait for a line that is not there fails the suite" \
	"$(run true 'wait_for "$log" "^never" 1 >/dev/null; echo $fail')" 1
ck "need counts that failure once" \
	"$(run true 'need "$log" "^never" 1 >/dev/null; echo $fail')" 1
echo "hello" > "$T/log"
ck "a wait for a line that is there passes" \
	"$(run true 'wait_for "$log" "^hello" 1; echo $fail')" 0
# A daemon that answers: the stub omcli appends the answer line to the log.
printf '#!/bin/sh\necho "-> 0001" >> "%s"\n' "$T/log" > "$T/answer"
chmod +x "$T/answer"
: > "$T/log"
ck "inject_wait on a daemon that answers passes" \
	"$(run "$T/answer" 'inject_wait "$log" 00014a0a >/dev/null; echo $fail')" 0
: > "$T/log"
ck "inject_wait on a dead daemon (empty log) fails" \
	"$(run true 'inject_wait "$log" 00014a0a >/dev/null; echo $fail')" 1
ck "inject_wait fails at once when the frame cannot be sent" \
	"$(run false 'inject_wait "$log" 00014a0a; echo $fail')" 1
# A daemon that answers the frame and is gone before the omcli round trip
# that closes inject_wait: the stub answers --inject and refuses help.
printf '#!/bin/sh\n[ "$2" = help ] && exit 1\necho "-> 0001" >> "%s"\n' "$T/log" > "$T/half"
chmod +x "$T/half"
: > "$T/log"
ck "inject_wait fails when omcid answers the frame and then not omcli" \
	"$(run "$T/half" 'inject_wait "$log" 00014a0a >/dev/null; echo $fail')" 1
ck "settled on a dead daemon fails" \
	"$(run true 'settled "$log" >/dev/null; echo $fail')" 2
# A daemon that rebuilt after half of the session: another rebuild is due at the
# first question, and has run at the second.
cat > "$T/twice" <<STUB
#!/bin/sh
case "\$2" in
--inject) printf '%s\n' "-> \$(printf %s "\$3" | cut -c1-4)" 'bridge connections rebuilt' >> "$T/log";;
services) [ -e "$T/asked" ]; echo "summary live=1 rebuild_pending=\$?"; : > "$T/asked";;
esac
STUB
chmod +x "$T/twice"
: > "$T/log"; rm -f "$T/asked"
ck "settled waits for a rebuild that is still due" \
	"$(run "$T/twice" 'settled "$log" >/dev/null; echo $fail')" 1
rm -f "$T/asked"
ck "and passes when it has run" \
	"$(WAIT_S=5 Q=$T/twice sh -c '. ./testlib.sh; fail=0; settled "$1"; echo $fail' _ "$T/log")" 0
# The rebuild ran before settled was called: nothing more is due or comes.
cat > "$T/early" <<STUB
#!/bin/sh
case "\$2" in
--inject) printf '%s\n' "-> \$(printf %s "\$3" | cut -c1-4)" >> "$T/log";;
services) echo "summary live=1 rebuild_pending=0";;
esac
STUB
chmod +x "$T/early"
echo 'bridge connections rebuilt' > "$T/log"
ck "settled passes when the rebuild ran before the call" \
	"$(run "$T/early" 'settled "$log" >/dev/null; echo $fail')" 0
: > "$T/log"
ck "and fails when none ever ran" \
	"$(run "$T/early" 'settled "$log" >/dev/null; echo $fail')" 1
ck "omcid_up on a daemon that never serves fails" \
	"$(run true 'omcid_up "$log" 1 >/dev/null; echo $fail')" 1
ck "suite_exit with 256 failures is not 0" \
	"$(sh -c '. ./testlib.sh; fail=256; suite_exit'; echo $?)" 1
ck "suite_exit with none is 0" \
	"$(sh -c '. ./testlib.sh; fail=0; suite_exit'; echo $?)" 0

[ "$bad" -eq 0 ] || { echo "FAILED ($bad)"; exit 1; }
echo "all ok"

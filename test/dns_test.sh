#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

#
# rootfs/skeleton/etc/scripts/dns.sh, its apply.sh verb, its call from
# network.sh and the two service scripts, and the resolv.conf link in the
# skeleton, off the device (DNS_SERVERS).
#
# The real flash wrapper stores the key in a temporary odi.conf, and the
# resolver file goes to a temporary directory through RESOLV_FILE.
#
# What is checked: the writer (a valid list, three entries, a fourth, a
# duplicate, garbage and out-of-range addresses, an empty key and an absent
# key removing the file, a re-write replacing the file with no temporary
# left behind, a failed write leaving the old file), route-check (a literal
# with and without a route, a name, a host:port), the apply.sh verb (writer
# first, then ntpd and syslogd, nothing signalled when the write failed),
# the call order in network.sh and the service scripts, the symlink in the
# skeleton, and that DNS_SERVERS is a key flash stores.
set -u
cd "$(dirname "$0")/.." || exit 1
# shellcheck source=test/host-flock.sh
. test/host-flock.sh
D=$PWD/rootfs/skeleton/etc/scripts
S=$D/dns.sh
F=$D/flash
A=$D/apply.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0 fail=0
ok() { echo "ok    $1"; pass=$((pass + 1)); }
no() { echo "FAIL  $1"; [ -n "${2:-}" ] && printf '%s\n' "$2" | sed 's/^/        /'; fail=$((fail + 1)); }
# t NAME PATTERN TEXT: TEXT matches the extended regex PATTERN.
t() { if [[ $3 =~ $2 ]]; then ok "$1"; else no "$1" "wanted /$2/, got: $3"; fi; }
# n NAME PATTERN TEXT: TEXT does not match.
n() { if [[ $3 =~ $2 ]]; then no "$1" "did not want /$2/, got: $3"; else ok "$1"; fi; }

mkdir -p "$T/bin" "$T/config" "$T/run"
cat > "$T/bin/timeout" <<'STUB'
#!/bin/sh
shift
exec "$@"
STUB
chmod +x "$T/bin/timeout"

export PATH="$T/bin:$PATH"
export FLASH=$F RESOLV_FILE=$T/run/resolv.conf KMSG=$T/kmsg TIMEOUT=$T/bin/timeout DNS_SH=$S
export ODI_CONF=$T/config/odi.conf CS=$T/config/lastgood.xml HS=$T/config/lastgood_hs.xml TMPDIR_=$T

setkey() { "$F" set DNS_SERVERS "$1" > /dev/null; }
file() { cat "$RESOLV_FILE" 2>/dev/null | tr '\n' '|'; }
fresh() { rm -f "$RESOLV_FILE" "$RESOLV_FILE".new.* "$T/kmsg"; : > "$T/kmsg"; }

# ---- the key is one flash stores
t "flash stores DNS_SERVERS" "^DNS_SERVERS=1.1.1.1 8.8.8.8$" "$("$F" set DNS_SERVERS '1.1.1.1 8.8.8.8')"
t "and reads it back" "^DNS_SERVERS=1.1.1.1 8.8.8.8$" "$("$F" get DNS_SERVERS)"

# ---- the writer
fresh; setkey "192.168.1.2"
out=$(sh "$S" apply); rc=$?
[ "$rc" = 0 ] && ok "one server: exit 0" || no "one server: exit 0" "rc $rc"
eq() { if [ "$2" = "$3" ]; then ok "$1"; else no "$1" "wanted [$2], got [$3]"; fi; }
eq "one server: the file" "nameserver 192.168.1.2|" "$(file)"
t "one server: event=written" "event=written 1 server" "$out"
t "one server: logged at notice" "^<5>dns: event=written " "$(cat "$T/kmsg")"

fresh; setkey "192.168.1.2 1.1.1.1 8.8.8.8"
sh "$S" apply > /dev/null
eq "three servers, in order" "nameserver 192.168.1.2|nameserver 1.1.1.1|nameserver 8.8.8.8|" "$(file)"

fresh; setkey "192.168.1.2 1.1.1.1 8.8.8.8 9.9.9.9"
out=$(sh "$S" apply)
eq "a fourth server is not written" "nameserver 192.168.1.2|nameserver 1.1.1.1|nameserver 8.8.8.8|" "$(file)"
t "a fourth server: one dropped line" "event=dropped 9.9.9.9 is past the third" "$out"

fresh; setkey "1.1.1.1 1.1.1.1 8.8.8.8"
out=$(sh "$S" apply)
eq "a duplicate is written once" "nameserver 1.1.1.1|nameserver 8.8.8.8|" "$(file)"
t "a duplicate: one dropped line" "event=dropped 1.1.1.1 is listed twice" "$out"

# Garbage and addresses no server can have: each dropped, the good one kept.
for bad in "dns.example.org" "1.1.1" "1.1.1.1.1" "256.1.1.1" "01.1.1.1" "1.1.1.01" "1.1.1." ".1.1.1" "1..1.1" "1.1.1.1,8.8.8.8" '$(id)' '*' "::1" "0.0.0.0" "127.0.0.1" "224.0.0.1" "255.255.255.255" "-1.1.1.1" "1.1.1.1/24" "1.1.1.1:53"; do
	fresh; setkey "$bad 192.168.1.2"
	out=$(sh "$S" apply)
	eq "dropped: [$bad]" "nameserver 192.168.1.2|" "$(file)"
	t "dropped: [$bad] is logged" "event=dropped " "$out"
done

fresh; setkey "dns.example.org"
out=$(sh "$S" apply); rc=$?
[ "$rc" = 0 ] && ok "only garbage: exit 0" || no "only garbage: exit 0" "rc $rc"
[ ! -e "$RESOLV_FILE" ] && ok "only garbage: no file" || no "only garbage: no file" "$(file)"
t "only garbage: event=none" "event=none" "$out"

# Empty and absent keys remove the file.
fresh; setkey "1.1.1.1"; sh "$S" apply > /dev/null
setkey ""
out=$(sh "$S" apply); rc=$?
[ "$rc" = 0 ] && ok "empty key: exit 0" || no "empty key: exit 0" "rc $rc"
[ ! -e "$RESOLV_FILE" ] && ok "empty key removes the file" || no "empty key removes the file" "$(file)"
t "empty key: event=none" "event=none" "$out"
fresh; sh "$S" apply > /dev/null; rc=$?
[ "$rc" = 0 ] && ok "absent key, no file: exit 0" || no "absent key, no file: exit 0" "rc $rc"
[ ! -e "$RESOLV_FILE" ] && ok "absent key: still no file" || no "absent key: still no file" ""

# A re-write replaces the file and leaves no temporary behind.
fresh; setkey "1.1.1.1"; sh "$S" apply > /dev/null
setkey "8.8.8.8"; sh "$S" apply > /dev/null
eq "a re-write replaces the file" "nameserver 8.8.8.8|" "$(file)"
left=
for f in "$T"/run/*; do [ "${f##*/}" = resolv.conf ] || left="$left ${f##*/}"; done
eq "no temporary file is left" "" "$left"

# A failed write leaves the old file alone and exits 1 from apply, 0 from boot.
fresh; setkey "1.1.1.1"; sh "$S" apply > /dev/null
setkey "8.8.8.8"
out=$(RESOLV_FILE=$T/nodir/resolv.conf sh "$S" apply); rc=$?
[ "$rc" = 1 ] && ok "write failure: apply exits 1" || no "write failure: apply exits 1" "rc $rc"
t "write failure: event=write_failed" "event=write_failed" "$out"
eq "write failure: the old file stays" "nameserver 1.1.1.1|" "$(file)"
RESOLV_FILE=$T/nodir/resolv.conf sh "$S" boot > /dev/null; rc=$?
[ "$rc" = 0 ] && ok "write failure: boot still exits 0" || no "write failure: boot still exits 0" "rc $rc"

# boot writes the same file; status shows the key and the file.
fresh; setkey "1.1.1.1 8.8.8.8"; sh "$S" boot > /dev/null
eq "boot writes the file" "nameserver 1.1.1.1|nameserver 8.8.8.8|" "$(file)"
out=$(sh "$S" status)
t "status: the key" "key=1.1.1.1 8.8.8.8" "$out"
t "status: the file" "file=1.1.1.1 8.8.8.8" "$out"
sh "$S" nonsense 2>/dev/null; rc=$?
[ "$rc" = 2 ] && ok "an unknown verb exits 2" || no "an unknown verb exits 2" "rc $rc"

# ---- route-check: ip is a stub that knows one route
cat > "$T/bin/ip" <<'STUB'
#!/bin/sh
echo "$*" >> "${IP_LOG:-/dev/null}"
[ "$1 $2" = "route get" ] || exit 1
case $3 in 192.168.1.*|10.9.9.9) exit 0 ;; esac
echo "RTNETLINK answers: Network is unreachable" >&2
exit 2
STUB
chmod +x "$T/bin/ip"
export IP_LOG=$T/iplog
fresh; : > "$IP_LOG"
out=$(sh "$S" route-check 192.168.1.2); rc=$?
[ "$rc" = 0 ] && ok "route-check, routed literal: exit 0" || no "route-check, routed literal: exit 0" "rc $rc"
eq "routed literal: silent" "" "$out"
out=$(sh "$S" route-check 8.8.8.8); rc=$?
[ "$rc" = 0 ] && ok "route-check, no route: still exit 0" || no "route-check, no route: still exit 0" "rc $rc"
t "no route: event=no_route names the address" "event=no_route no route to 8.8.8.8: add a LAN_ROUTES entry" "$out"
t "no route: logged at notice" "^<5>dns: event=no_route " "$(cat "$T/kmsg")"
out=$(sh "$S" route-check 8.8.8.8:123)
t "host:port: the port is not part of the address" "no route to 8.8.8.8:" "$out"
out=$(sh "$S" route-check 10.9.9.9:514)
eq "host:port with a route: silent" "" "$out"
: > "$IP_LOG"
out=$(sh "$S" route-check pool.ntp.org); rc=$?
eq "a name: silent" "" "$out"
eq "a name: ip is not asked" "" "$(cat "$IP_LOG")"
out=$(sh "$S" route-check ""); eq "empty: silent" "" "$out"
out=$(sh "$S" route-check 300.1.1.1); eq "a malformed literal: silent" "" "$out"

# ---- apply.sh dns: the writer first, then ntpd and syslogd restarted
cat > "$T/runapply.sh" <<'RUN'
pidof() { printf '%s\n' "${DAEMON_PIDS:-}"; }
pgrep() { printf '%s\n' "${OFF_PIDS:-}"; }
kill() {
	if [ "$1" = -0 ]; then return 0; fi
	printf 'signal %s\n' "$*"; return 0
}
. "$APPLY_SCRIPT" dns
RUN
fresh; setkey "1.1.1.1"
out=$(DAEMON_PIDS=4321 APPLY_SCRIPT=$A bash "$T/runapply.sh"); rc=$?
[ "$rc" = 0 ] && ok "apply.sh dns: exit 0" || no "apply.sh dns: exit 0" "rc $rc"
eq "apply.sh dns: the file is written" "nameserver 1.1.1.1|" "$(file)"
t "apply.sh dns: ntpd and syslogd are both signalled" "signal 4321.*signal 4321" "$(echo "$out" | tr '\n' ' ')"
fresh; setkey "1.1.1.1"
out=$(RESOLV_FILE=$T/nodir/resolv.conf DAEMON_PIDS=4321 APPLY_SCRIPT=$A bash "$T/runapply.sh"); rc=$?
[ "$rc" = 1 ] && ok "apply.sh dns: a failed write exits 1" || no "apply.sh dns: a failed write exits 1" "rc $rc"
n "apply.sh dns: a failed write signals nothing" "signal" "$out"
out=$(sh "$A" bogus 2>&1)
t "the usage line names dns" "ntp\|dns\|igmp" "$out"

# ---- where it is called
line() { grep -n "$2" "$1" | head -n 1 | cut -d: -f1; }
nl=$(line "$D/network.sh" 'DNS_SH" boot')
hp=$(line "$D/network.sh" 'HOST_PAUSE_SH" boot')
if [ -n "$nl" ] && [ -n "$hp" ] && [ "$nl" -gt "$hp" ]; then ok "network.sh writes the resolver at boot, after the host mode steps"
else no "network.sh writes the resolver at boot" "dns line [$nl], host-pause line [$hp]"; fi
for v in svc-ntpd.sh svc-syslogd.sh; do
	rc_l=$(line "$D/$v" 'dns.sh route-check')
	ex_l=$(line "$D/$v" 'exec /etc/scripts/respawn.sh')
	if [ -n "$rc_l" ] && [ -n "$ex_l" ] && [ "$rc_l" -lt "$ex_l" ]; then ok "$v checks the route before it starts the daemon"
	else no "$v checks the route before it starts the daemon" "check [$rc_l], exec [$ex_l]"; fi
done

# ---- the link in the image
eq "skeleton: /etc/resolv.conf points into /var/run" "/var/run/resolv.conf" "$(readlink rootfs/skeleton/etc/resolv.conf)"

echo
echo "dns_test: $pass passed, $fail failed"
[ "$fail" = 0 ]

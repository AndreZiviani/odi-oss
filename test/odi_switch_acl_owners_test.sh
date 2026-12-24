#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# odi_switch_acl_owners_test.sh -- compiles and runs
# odi_switch_acl_owners_test.c: every owner of ACL rules at once (the
# management VLAN, snooping, a group counter, a discard), what a MIB reset and
# the boot step leave of them, and table writes that time out. No kernel, no
# target toolchain. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(mktemp -t odi_switch_acl_owners_test.XXXXXX)
trap 'rm -f "$BIN"' EXIT
cc ${ODI_SAN_CFLAGS-} -std=c99 -Wall -Wextra -Werror -I "$ROOT/test" -I "$ROOT/src/omci" \
	-I "$ROOT/kernel/extra/drivers/net/ethernet/odi/uapi" \
	-o "$BIN" "$ROOT/test/odi_switch_acl_owners_test.c"
"$BIN"

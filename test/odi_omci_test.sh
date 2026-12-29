#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# odi_omci_test.sh -- compiles and runs odi_omci_test.c with the host cc.
# No kernel, no target toolchain: odi_omci_wire.h has no kernel dependency
# (guarded by #ifdef __KERNEL__ / else). The constants of the other end of
# the socket are cut out of src/omci/nl.h. Part of `make test-host`.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
DIR=$(mktemp -d -t odi_omci_test.XXXXXX)
trap 'rm -rf "$DIR"' EXIT
grep -E '^#define NL(MSG)?_[A-Z_]+ +[0-9]' "$ROOT/src/omci/nl.h" > "$DIR/nl_defs.inc"
cc ${ODI_SAN_CFLAGS-} -std=c99 -Wall -Wextra -I "$DIR" -o "$DIR/test" "$ROOT/test/odi_omci_test.c"
"$DIR/test"

#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The kernel must flush the TLB from entry 0, not from the mainline 8
# (docs/KERNEL.md, "The CPU"). test-host has no kernel tree, so this reads
# the patch that says so: a text check, not a run of the function.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
P=$ROOT/kernel/618/patches/0001-mips-rlx5281-cpu.patch

# The hunks of tlb-r3k.c alone.
hunk=$(awk '/^\+\+\+ /{on = ($2 == "b/arch/mips/mm/tlb-r3k.c")} on' "$P")

if printf '%s\n' "$hunk" | grep -qx -- '-	local_flush_tlb_from(8);' &&
	printf '%s\n' "$hunk" | grep -qx -- '+	local_flush_tlb_from(0);'; then
	echo "ok    local_flush_tlb_all() starts at entry 0"
else
	echo "FAIL  $P no longer makes local_flush_tlb_all() start at entry 0"
	exit 1
fi

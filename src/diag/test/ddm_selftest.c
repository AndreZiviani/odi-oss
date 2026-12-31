/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The same conversion vectors as ddm_test.c, but built for the target and run
 * under qemu. The host test proves the maths; this proves it survives
 * big-endian MIPS, 32-bit longs, and the absence of libgcc -- which is where
 * fixed-point arithmetic tends to go wrong. `make selftest` diffs the output
 * against what the host test prints for the same vectors. */
#include "ddm.h"
#include "hw.h"
#include "io.h"
#include "ddm_cases.h"

static void show(int type, unsigned raw)
{
	unsigned char blk[24];
	char got[64];
	int i;

	for (i = 0; i < 24; i++)
		blk[i] = 0;
	blk[0] = (unsigned char)(raw >> 8);
	blk[1] = (unsigned char)(raw & 0xff);
	ddm_format(type, blk, got, sizeof got);
	out_fmt("%d %u %s\n", (long)type, (unsigned long)raw, got);
}

#define SHOW(type, raw, expect, unit) show(type, raw)

int main(void)
{
	DDM_CASES(SHOW)
	out_flush();
	return 0;
}

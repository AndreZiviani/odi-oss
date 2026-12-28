/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Checks the fixed-point SFF-8472 conversions against double-precision
 * reference values computed the way the vendor does. Host-side: ddm.c touches
 * no syscalls, so it builds natively. */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "ddm.h"
#include "hw.h"
#include "ddm_cases.h"

static int failures;

static void check(int type, unsigned raw, double expect, const char *unit)
{
	unsigned char blk[24] = {0};
	char got[64];
	double parsed;
	const char *p;

	blk[0] = (unsigned char)(raw >> 8);
	blk[1] = (unsigned char)(raw & 0xff);
	ddm_format(type, blk, got, sizeof got);

	parsed = atof(got);
	p = strstr(got, unit);
	double diff = fabs(parsed - expect);
	int ok = p && diff < 2e-5;

	printf("  type %d raw %5u -> %-22s expect %12.6f%-5s diff %.2e  %s\n",
	       type, raw, got, expect, unit, diff, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

static void show(int type, unsigned raw, double expect, const char *unit)
{
	unsigned char blk[24] = {0};
	char got[64];

	(void)expect;
	(void)unit;
	blk[0] = (unsigned char)(raw >> 8);
	blk[1] = (unsigned char)(raw & 0xff);
	ddm_format(type, blk, got, sizeof got);
	printf("%d %u %s\n", type, raw, got);
}

int main(int argc, char **argv)
{
	(void)argv;
	/* With an argument: each vector with the text it gives, as
	 * ddm_selftest.c prints them on the target. */
	if (argc > 1) {
		DDM_CASES(show)
		return 0;
	}
	puts("SFF-8472 conversions (reference computed in double):");
	DDM_CASES(check)

	printf("%s (%d failures)\n", failures ? "FAILED" : "all ok", failures);
	return failures != 0;
}

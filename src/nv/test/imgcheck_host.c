// SPDX-FileCopyrightText: 2026 Andre Ziviani
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * `nv imgcheck` on the host, for test/fwu_slot_image_test.sh: the same check
 * from slot.c over stdin, the partition size taken from the arguments instead
 * of /proc/mtd. The verb itself runs under qemu in imgcheck_test.sh.
 *
 *     imgcheck_host kernel|rootfs partition_size < file
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../slot.h"

static long stdin_read(void *ctx, uint8_t *buf, uint32_t n)
{
	(void)ctx;
	return (long)read(0, buf, n);
}

int main(int argc, char **argv)
{
	static uint8_t buf[4096];
	struct slot_report r = { 0, 0 };
	struct slot_src src = { 0, stdin_read, 0 };
	int rc;

	if (argc != 3)
		return 2;
	src.size = (uint32_t)strtoul(argv[2], 0, 0);
	rc = slot_check_image(&src, !strcmp(argv[1], "kernel"), buf, sizeof buf, &r);
	if (rc != SLOT_OK)
		printf("nv: imgcheck: REFUSED, %s\n", slot_check_msg(rc));
	return rc != SLOT_OK;
}

/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_hostlink_test.c -- the host link lines of odi_hostlink.c: which word
 * each host mode reads, that a loss and a return are each one line, that a
 * single odd sample is not one, and that a flapping link is counted rather
 * than logged line by line, and still ends with the state it is left in.
 */
#include <stdio.h>
#include <string.h>

#include "odi_switch_unity.h"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_hostlink.c"

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} else { \
		printf("ok    %s\n", msg); \
	} \
} while (0)

static struct odi_hostlink h;
static char line[ODI_HOSTLINK_LINE];
static char last[ODI_HOSTLINK_LINE];
static unsigned int lines;

/* S seconds at UP. */
static void run(int up, unsigned int s)
{
	while (s--)
		if (odi_hostlink_tick(&h, up, line, sizeof(line))) {
			lines++;
			strcpy(last, line);
		}
}

static void fresh(void)
{
	odi_hostlink_init(&h);
	lines = 0;
	last[0] = 0;
}

static void test_sample(void)
{
	odi_mock_reset();
	odi_sw_host_forced = false;
	odi_mock.regs[odi_mock_slot(ODI_SW_PORT_ABILITY(0))] = 1U << 4;
	CHECK(odi_hostlink_sample() == 1, "Fiber 1G: the port link");
	odi_mock.regs[odi_mock_slot(ODI_SW_HOST_SERDES_MODE_OFF)] = ODI_SW_HOST_SERDES_MODE_LINK_OK;
	odi_mock.regs[odi_mock_slot(ODI_SW_PORT_ABILITY(0))] = 0;
	CHECK(odi_hostlink_sample() == 0, "Fiber 1G: not the SerDes word");
	odi_sw_host_forced = true;
	CHECK(odi_hostlink_sample() == 1, "a forced port: the lane in sync");
	odi_mock.regs[odi_mock_slot(ODI_SW_HOST_SERDES_MODE_OFF)] = 0x16U;
	odi_mock.regs[odi_mock_slot(ODI_SW_PORT_ABILITY(0))] = 1U << 4;
	CHECK(odi_hostlink_sample() == 0, "a forced port: out of sync, whatever the forced link reads");
	odi_sw_host_forced = false;
}

static void test_lines(void)
{
	fresh();
	run(1, 2);
	CHECK(lines == 0, "no state before three samples up");
	run(1, 1);
	CHECK(lines == 1 && !strcmp(last, "host port link up"), "the first state is logged");
	run(1, 100);
	CHECK(lines == 1, "a steady link logs nothing");
	run(0, 1);
	run(1, 5);
	CHECK(lines == 1, "one sample down is not a loss");
	run(0, 2);
	CHECK(lines == 2 && !strcmp(last, "host port link down (up for 109 s before)"), "a loss, with how long it was up");
	run(1, 2);
	run(0, 1);
	CHECK(lines == 2, "two samples up on a lane out of sync are not a return");
	run(1, 3);
	CHECK(lines == 3 && strstr(last, "host port link up (down for "), "a return, with how long it was down");
}

static void test_flap(void)
{
	unsigned int i;

	fresh();
	run(1, 3);
	/* 300 changes in 750 s. */
	for (i = 0; i < 150; i++) {
		run(0, 2);
		run(1, 3);
	}
	CHECK(lines == ODI_HOSTLINK_BURST + 1, "a flapping link: the burst and one refill");
	CHECK(strstr(last, "changes since the last line"), "the refill line counts the changes");
	run(0, 2);
	run(0, ODI_HOSTLINK_REFILL_S);
	CHECK(strstr(last, "host port link down, "), "and the state it is left in is logged");
	i = lines;
	run(0, 10 * ODI_HOSTLINK_REFILL_S);
	CHECK(lines == i, "then nothing more");
	/* A change with no line left to spend is logged late, and says when. */
	run(1, ODI_HOSTLINK_REFILL_S);
	h.tokens = 0;
	h.refill_s = 0;
	run(0, ODI_HOSTLINK_REFILL_S);
	CHECK(!strcmp(last, "host port link down since 600 s ago"), "a late line says how long ago");

	/* The burst comes back after a quiet hour, and no more than that. */
	for (i = 0; i < 20; i++) {
		run(1, 3);
		run(0, 2);
	}
	CHECK(h.tokens == 0 && lines <= 20, "the burst is capped");
}

static void test_rate(void)
{
	unsigned int i;

	fresh();
	/* A day of a link that drops every 5 s. */
	for (i = 0; i < 86400 / 5; i++) {
		run(0, 2);
		run(1, 3);
	}
	CHECK(lines <= ODI_HOSTLINK_BURST + 86400 / ODI_HOSTLINK_REFILL_S,
	      "a day of flapping: at most one line each ten minutes after the burst");
}

int main(void)
{
	test_sample();
	test_lines();
	test_flap();
	test_rate();
	if (failures) {
		fprintf(stderr, "odi_hostlink_test: %d failed\n", failures);
		return 1;
	}
	printf("odi_hostlink_test: all passed\n");
	return 0;
}

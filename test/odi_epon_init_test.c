/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_epon_init_test.c -- the EPON bring-up replay (odi_epon_init.c) over
 * the shipped epon_init.bin, against the register mock.
 *
 * Without arguments: the unit checks (every phase has records, a phase
 * replays only its own, a wait reaches the delay hook, an unknown phase
 * does nothing).
 *
 * `dump <fill> <file>`: the four phases in order over a register file
 * that holds <fill> in every word, a mark before each, the write log to
 * <file>. odi_epon_init_test.sh compares it with what the emulated trace
 * says the bring-up writes (test/epon_init_expect.py), once from zeros
 * and once from ones, so a mask a bit too wide or too narrow shows.
 */
#include "odi_switch_unity.h"
#include "odi_replay_fw_host.h"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_epon_init.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

static unsigned int delays;
static uint32_t delay_total;

static void delay_hook(uint32_t usecs)
{
	delays++;
	delay_total += usecs;
	odi_mock_log_append('d', usecs, 0);
}

static void fill_regs(uint32_t fill)
{
	unsigned int i;

	odi_mock_reset();
	odi_soc_mock_reset();
	for (i = 0; i < ODI_MOCK_WORDS; i++)
		odi_mock.regs[i] = fill;
	/* The table engine: idle, whatever the rest holds. */
	for (i = ODI_MOCK_TBL_ACCESS_LO; i <= ODI_MOCK_TBL_ACCESS_HI; i += 4)
		odi_mock.regs[odi_mock_slot(i)] = 0;
}

static unsigned int log_count(char kind)
{
	unsigned int i, n = 0;

	for (i = 0; i < odi_mock.log_n; i++)
		if (odi_mock.log[i].kind == kind)
			n++;
	return n;
}

static int run_dump(uint32_t fill, const char *path)
{
	struct odi_replay_fw fw;
	const struct odi_replay_blob *t = &fw.blob;
	FILE *f;
	int p;

	if (odi_replay_fw_load(ODI_REPLAY_TABLE_EPON_INIT, &fw)) {
		fprintf(stderr, "odi_epon_init_test: epon_init.bin did not load\n");
		return 1;
	}
	fill_regs(fill);
	for (p = 0; p < ODI_EPON_INIT_PHASE_COUNT; p++) {
		odi_mock_mark((uint32_t)p);
		mutex_lock(&odi_switch_lock);
		odi_epon_init_phase(t, (enum odi_epon_init_phase)p, delay_hook);
		mutex_unlock(&odi_switch_lock);
	}
	odi_replay_fw_release(&fw);
	if (odi_mock.log_n >= ODI_MOCK_LOG_MAX) {
		fprintf(stderr, "odi_epon_init_test: the write log is full\n");
		return 1;
	}
	f = fopen(path, "w");
	if (!f) {
		perror(path);
		return 1;
	}
	odi_mock_dump(f);
	fclose(f);
	return 0;
}

static void test_phases(void)
{
	struct odi_replay_fw fw;
	const struct odi_replay_blob *t = &fw.blob;
	unsigned int n[ODI_EPON_INIT_PHASE_COUNT], total = 0;
	int p;

	CHECK(odi_replay_fw_load(ODI_REPLAY_TABLE_EPON_INIT, &fw) == 0, "the table loads");
	if (failures)
		return;

	for (p = 0; p < ODI_EPON_INIT_PHASE_COUNT; p++) {
		fill_regs(0);
		delays = 0;
		delay_total = 0;
		mutex_lock(&odi_switch_lock);
		n[p] = odi_epon_init_phase(t, (enum odi_epon_init_phase)p, delay_hook);
		mutex_unlock(&odi_switch_lock);
		total += n[p];
		CHECK(n[p] > 0, "the phase has records");
		CHECK(odi_epon_init_phase_names[p] != NULL, "the phase has a name");
		if (p == ODI_EPON_INIT_MODESET) {
			CHECK(delays == 3, "the mode set waits three times");
			CHECK(delay_total > 0 && delay_total <= 3U * ODI_REPLAY_BLOB_DELAY_MAX_US,
			      "its waits are bounded");
			CHECK(log_count('w') == 0, "the mode set writes no SoC register");
		} else {
			CHECK(delays == 0, "no other phase waits");
		}
		if (p == ODI_EPON_INIT_PINS) {
			CHECK(n[p] == 3, "the pins phase is three records");
			CHECK(log_count('w') == 2, "two of them SoC writes");
		}
		if (p == ODI_EPON_INIT_MAC)
			CHECK(log_count('w') == 0 && log_count('T') == 0,
			      "the MAC init is register fields only");
		if (p == ODI_EPON_INIT_DP)
			CHECK(log_count('T') > 0, "the data path writes table rows");
	}
	CHECK(total == t->count, "the four phases are the whole table");

	/* The laser and the interrupt line stay with the driver. */
	fill_regs(0);
	mutex_lock(&odi_switch_lock);
	for (p = 0; p < ODI_EPON_INIT_PHASE_COUNT; p++)
		odi_epon_init_phase(t, (enum odi_epon_init_phase)p, NULL);
	mutex_unlock(&odi_switch_lock);
	{
		unsigned int i, irq = 0, gpio = 0;

		for (i = 0; i < odi_mock.log_n; i++) {
			const struct odi_mock_write *e = &odi_mock.log[i];

			if (e->kind == 'W' && e->addr == ODI_SW_CHIP_IRQ_ENABLE_OFF)
				irq++;
			if (e->kind == 'w' && (e->addr == 0xb8003308U || e->addr == 0xb800330cU))
				gpio++;
		}
		CHECK(irq == 0, "no phase unmasks an interrupt source");
		CHECK(gpio == 0, "no phase drives the laser pin");
	}

	fill_regs(0);
	mutex_lock(&odi_switch_lock);
	CHECK(odi_epon_init_phase(t, ODI_EPON_INIT_PHASE_COUNT, NULL) == 0,
	      "a phase past the last replays nothing");
	mutex_unlock(&odi_switch_lock);
	CHECK(odi_mock.log_n == 0, "and writes nothing");

	odi_replay_fw_release(&fw);
	CHECK(odi_replay_fw_host_loads == odi_replay_fw_host_releases, "every load released");
	CHECK(odi_mock_locks_idle(), "no lock left held");
}

int main(int argc, char **argv)
{
	if (argc == 4 && !strcmp(argv[1], "dump"))
		return run_dump((uint32_t)strtoul(argv[2], NULL, 0), argv[3]);

	test_phases();
	if (failures) {
		fprintf(stderr, "odi_epon_init_test: %d FAILED\n", failures);
		return 1;
	}
	printf("odi_epon_init_test: ok\n");
	return 0;
}

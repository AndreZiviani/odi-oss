/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_board_test.c -- CONFIG_ODI_BOARD own odi_board_init() (odi_board.c),
 * exercised against the mock the same way odi_switch_sdkinit_test.c
 * exercises the sdkinit replay: two things.
 *
 * 1. Unit checks: replaying odi_board_init_events[] applies exactly
 *    odi_board_init_event_count writes, in order, kind for kind, address
 *    for address, value for value -- a REG entry through odi_reg_write()
 *    (mock kind 'W'), a SOC entry through odi_replay_soc_write() (mock
 *    kind 'w', and only ever reaches the log at all if the address is on
 *    the odi_replay.c allowlist -- so a missing allowlist entry
 *    fails this count check, not silently drops one write).
 * 2. `dump` mode: replays odi_board_init_events[] wrapped in ONE synthetic
 *    command-bracket mark pair (tag 0, the same "before/after" shape every
 *    other dump mode in this test suite uses) and writes a ring-dump file
 *    compare.py can read. odi_board_test.sh runs this and diffs the single
 *    resulting bracket, write for write, against test/fixtures/
 *    isp1-260923-g4-board-init-filtered.txt -- the reference capture own
 *    "== 2.94 boot" window, wrapped the same way (that window carries no
 *    real command mark of its own: it is before rcS ever runs). This is
 *    the host test for "the board replay order": a transposition, a
 *    dropped write, or a REG/SOC kind mismatch anywhere in the 88 entries
 *    fails this diff even though check 1 above (self-consistent against
 *    the same array) would not catch a transcription error shared by both.
 */
#include <stdio.h>
#include <string.h>

#include "odi_switch_unity.h"
#include "odi_replay_fw_host.h"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_switch_sdkinit.c"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_board_data.c"
#include <errno.h>

/* The laser driver behind A2h, as odi_board_optics() sees it: a page
 * select and the id byte at page 2 0xa0 (fake_ldd_id; -1 = no answer).
 * odi_switch_unity.h links the real odi_i2c.c (cmd 10 reads DDM through
 * it), so these two stand in for it under their own names, and only
 * odi_board.c is pointed at them (the defines around its include).
 */
static int fake_ldd_id = 0x6a;
static uint8_t fake_a2_page;
static uint8_t fake_table2[0x80];
static int fake_page_writes;
/* A part that stops acknowledging after a page-select write: this many
 * reads fail (-ENXIO) before it answers again; fake_stall_left counts them
 * down, fake_stall_reads is how many reads the stall has swallowed.
 */
static int fake_stall_after_write, fake_stall_left, fake_stall_reads;
static int fake_i2c_read_bytes(uint32_t sel, uint32_t addr, uint8_t *out, unsigned int n)
{
	(void)sel;
	if (n != 1 || fake_ldd_id < 0)
		return -ENXIO;
	if (fake_stall_left > 0) {
		fake_stall_left--;
		fake_stall_reads++;
		return -ENXIO;
	}
	*out = addr == 0x7fU ? fake_a2_page :
	       (fake_a2_page == 2U && addr == 0xa0U ? (uint8_t)fake_ldd_id :
		(fake_a2_page == 2U && addr >= 0x80U ? fake_table2[addr - 0x80U] : 0U));
	return 0;
}
/* The table of the laser driver, page 2: what the laser loop code reads and
 * the one byte it writes. fake_ldd_writes counts the writes, and a write
 * can be made to fail or to not take.
 */
static int fake_ldd_writes, fake_ldd_write_rc, fake_ldd_write_lost;
static int fake_i2c_write_ldd(uint32_t addr, uint8_t val)
{
	if (addr < 0x80U || addr > 0xffU || fake_a2_page != 2U)
		return -EPERM;
	fake_ldd_writes++;
	if (fake_ldd_write_rc)
		return fake_ldd_write_rc;
	if (!fake_ldd_write_lost)
		fake_table2[addr - 0x80U] = val;
	return 0;
}
static int fake_i2c_write_byte(uint32_t sel, uint32_t addr, uint8_t val)
{
	(void)sel;
	if (addr != 0x7fU)
		return -EPERM;
	fake_a2_page = val;
	fake_page_writes++;
	fake_stall_left = fake_stall_after_write;
	return 0;
}

#define odi_i2c_read_bytes fake_i2c_read_bytes
#define odi_i2c_write_byte fake_i2c_write_byte
#define odi_i2c_write_ldd fake_i2c_write_ldd
#include "../kernel/extra/drivers/net/ethernet/odi/odi_board.c"
#undef odi_i2c_read_bytes
#undef odi_i2c_write_byte
#undef odi_i2c_write_ldd

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

static void test_replay_order_and_kinds(void)
{
	unsigned int i;

	odi_mock_reset();
	odi_board_init();

	CHECK(odi_mock.log_n == odi_board_init_event_count,
	      "odi_board_init() logs exactly odi_board_init_event_count writes");

	for (i = 0; i < odi_board_init_event_count && i < odi_mock.log_n; i++) {
		const struct odi_replay_event *e = &odi_board_init_events[i];
		const struct odi_mock_write *w = &odi_mock.log[i];
		char expect_kind = (e->kind == ODI_REPLAY_SOC) ? 'w' : 'W';

		if (w->kind != expect_kind || w->addr != e->offset || w->val != e->value) {
			fprintf(stderr,
				"FAIL: event %u: expected kind %c addr 0x%08x val 0x%08x, "
				"got kind %c addr 0x%08x val 0x%08x (%s:%d)\n",
				i, expect_kind, e->offset, e->value,
				w->kind, w->addr, w->val, __FILE__, __LINE__);
			failures++;
		}
	}
}

/* The three board-init SoC addresses (0xb8000044, 0xb8003324, 0xb8003328)
 * must be on the odi_soc.c allowlist -- a regression
 * that removed one would silently drop that write instead of failing
 * loudly, which is exactly what the count check in the test above catches;
 * this second check names which address it would be.
 */
static void test_soc_addresses_allowlisted(void)
{
	static const uint32_t expect[] = { 0xb8000044U, 0xb8003324U, 0xb8003328U };
	unsigned int i;

	for (i = 0; i < sizeof(expect) / sizeof(expect[0]); i++) {
		odi_mock_reset();
		CHECK(odi_replay_soc_write(expect[i], 0x1) == 0,
		      "board-init SoC address is on the replay allowlist");
		CHECK(odi_mock.log_n == 1 && odi_mock.log[0].kind == 'w'
		      && odi_mock.log[0].addr == expect[i],
		      "allowed SoC write reaches the mock log");
	}
}

/* The optics verb: PIN_GPIO_SELECT, then GPIO 13 low, level before
 * direction, every other GPIO bit left as it was.
 */
static void optics_setup(int ldd_id, uint8_t page)
{
	odi_mock_reset();
	odi_soc_mock_reset();
	odi_soc_mock.regs[SOC_GPIO_DATA / 4] = 0x00002001U;
	odi_soc_mock.regs[SOC_GPIO_DIR / 4] = 0x00000004U;
	fake_ldd_id = ldd_id;
	fake_a2_page = page;
	fake_page_writes = 0;
	fake_stall_after_write = fake_stall_left = fake_stall_reads = 0;
}

/* Any laser driver but the GN25L95, or none answering: the I2C pins are
 * routed by optics, the laser verb leaves GPIO 13 alone, the laser stays
 * off and GPON activation is refused (odi_gpon.c reads laser_on).
 */
static void test_optics_unknown_laser_driver(void)
{
	struct odi_board_laser l;

	optics_setup(0x55, 0U);
	CHECK(odi_board_optics() == 0 && odi_board_laser(NULL) == -ENODEV, "unknown laser driver: -ENODEV");
	CHECK(odi_mock.log_n == 1 && odi_mock.log[0].addr == 0x48U,
	      "unknown laser driver: only PIN_GPIO_SELECT is written, GPIO 13 untouched");
	CHECK(odi_soc_mock.regs[SOC_GPIO_DIR / 4] == 0x00000004U, "unknown laser driver: GPIO 13 still an input");
	odi_board_laser_get(&l);
	CHECK(!l.laser_on && l.ldd_id == 0x55 && !l.unverified, "unknown laser driver: laser off, id recorded");
	CHECK(fake_a2_page == 0U, "unknown laser driver: page select put back");

	optics_setup(-1, 0U);
	CHECK(odi_board_laser(NULL) == -ENODEV, "no answer: -ENODEV");
	odi_board_laser_get(&l);
	CHECK(!l.laser_on && l.ldd_id == -1, "no answer: laser off, id -1");

	optics_setup(0x55, 0U);
	CHECK(odi_board_laser("unverified") == 0, "unverified: forced on");
	odi_board_laser_get(&l);
	CHECK(l.laser_on && l.unverified && l.ldd_id == 0x55, "unverified: laser on, flagged");
	CHECK(odi_soc_mock.regs[SOC_GPIO_DIR / 4] == 0x00002004U, "unverified: GPIO 13 an output");
}

/* Page select 0 at rest: selected for the id read, put back after. A part
 * that stalls after each write is waited for, bounded.
 */
static void test_optics_page_select(void)
{
	struct odi_board_laser l;

	optics_setup(0x6a, 0U);
	CHECK(odi_board_optics() == 0 && odi_board_laser(NULL) == 0, "page 0 at rest: laser verb ok");
	CHECK(fake_a2_page == 0U && fake_page_writes == 2, "page 0 at rest: selected 2, put back to 0");

	optics_setup(0x6a, 0U);
	fake_stall_after_write = 3;
	CHECK(odi_board_optics() == 0 && odi_board_laser(NULL) == 0, "stall after the write: waited out");
	odi_board_laser_get(&l);
	CHECK(l.laser_on && l.ldd_id == 0x6a && fake_a2_page == 0U, "stall after the write: id read, page restored");
	CHECK(fake_stall_reads == 6, "stall after the write: three failed reads each way, then it answers");

	optics_setup(0x6a, 0U);
	fake_stall_after_write = 1000;
	CHECK(odi_board_optics() == 0 && odi_board_laser(NULL) == -ENODEV, "a part that never answers: refused");
	CHECK(fake_stall_reads == 23, "a part that never answers: the wait is bounded (20 reads, then one per retry and one to put the page back)");
	odi_board_laser_get(&l);
	CHECK(!l.laser_on && l.ldd_id == -1, "a part that never answers: laser off");
}

/* The first reads of the id fail and the part answers on a later try. */
static void test_optics_id_retry(void)
{
	struct odi_board_laser l;

	optics_setup(0x6a, 0U);
	fake_stall_left = 2;
	CHECK(odi_board_optics() == 0 && odi_board_laser(NULL) == 0, "two failed id reads, third answers: laser on");
	odi_board_laser_get(&l);
	CHECK(l.laser_on && l.ldd_id == 0x6a && fake_a2_page == 0U, "retry: id read, page at rest restored");

	/* A try that fails after the page 2 write leaves page 2 selected; the
	 * retry must still put back page 0, not take 2 for the page at rest.
	 */
	optics_setup(0x6a, 0U);
	fake_stall_after_write = 21;
	CHECK(odi_board_optics() == 0 && odi_board_laser(NULL) == 0, "stall outlasting the first try: later try answers");
	odi_board_laser_get(&l);
	CHECK(l.laser_on && l.ldd_id == 0x6a && fake_a2_page == 0U, "stall outlasting the first try: page restored to 0");

	/* A read that succeeds with another id is an answer, not retried. */
	optics_setup(0x55, 0U);
	CHECK(odi_board_optics() == 0 && odi_board_laser(NULL) == -ENODEV, "other id: refused at once");
	CHECK(fake_page_writes == 2, "other id: read once (select 2, put back)");
}

static void test_optics(void)
{
	struct odi_board_laser l;

	optics_setup(0x6a, 2U);
	CHECK(odi_board_optics() == 0 && odi_board_laser(NULL) == 0, "optics and laser return 0");
	odi_board_laser_get(&l);
	CHECK(l.laser_on && l.ldd_id == 0x6a, "GN25L95: laser on");
	CHECK(fake_a2_page == 2U && fake_page_writes == 0, "page 2 already selected: no page-select write at all");
	CHECK(odi_mock.log_n == 3, "optics makes three writes");
	CHECK(odi_mock.log[0].kind == 'W' && odi_mock.log[0].addr == 0x48U &&
	      odi_mock.log[0].val == 0x08082001U, "first PIN_GPIO_SELECT = 0x08082001");
	CHECK(odi_mock.log[1].kind == 'w' && odi_mock.log[1].addr == 0xb800330cU &&
	      odi_mock.log[1].val == 0x00000001U, "then GPIO 13 low, the other data bits kept");
	CHECK(odi_mock.log[2].kind == 'w' && odi_mock.log[2].addr == 0xb8003308U &&
	      odi_mock.log[2].val == 0x00002004U, "then GPIO 13 an output, the other direction bits kept");
}

/* Emergency Stop: GPIO 13 high (laser off) and low again, the other data
 * bits kept; nothing at all for a laser the verb refused.
 */
static void test_tx_disable(void)
{
	struct odi_board_laser l;

	optics_setup(0x6a, 2U);
	(void)odi_board_optics();
	(void)odi_board_laser(NULL);
	CHECK(odi_board_tx_disable(1) == 0, "O7: tx_disable(1) returns 0");
	CHECK(odi_soc_mock.regs[SOC_GPIO_DATA / 4] == 0x00002001U, "O7: GPIO 13 high, bit 0 kept");
	odi_board_laser_get(&l);
	CHECK(l.emergency_stop && l.laser_on, "O7: recorded, laser verb state kept");
	CHECK(odi_board_tx_disable(0) == 0, "leaving O7: tx_disable(0) returns 0");
	CHECK(odi_soc_mock.regs[SOC_GPIO_DATA / 4] == 0x00000001U, "leaving O7: GPIO 13 low again");
	odi_board_laser_get(&l);
	CHECK(!l.emergency_stop, "leaving O7: recorded");

	optics_setup(0x55, 0U);
	(void)odi_board_laser(NULL);
	odi_mock.log_n = 0;
	CHECK(odi_board_tx_disable(1) == 0 && odi_board_tx_disable(0) == 0,
	      "refused laser: both calls return 0");
	CHECK(odi_mock.log_n == 0 && odi_soc_mock.regs[SOC_GPIO_DIR / 4] == 0x00000004U,
	      "refused laser: GPIO 13 never driven, still an input");
}

/* Pin 27, the SoC SFP slave's on v08: the optics verb leaves it out of
 * PIN_GPIO_SELECT while the host-side SFP EEPROM holds it, so a re-run of the
 * verb cannot take the pin back from a mirror that is on.
 */
static void test_optics_sfp_slave_pin(void)
{
	optics_setup(0x6a, 0U);
	CHECK(odi_board_optics() == 0 && odi_mock.log_n == 1 && odi_mock.log[0].addr == 0x48U &&
	      odi_mock.log[0].val == 0x08082001U, "optics: 0x08082001 with the mirror off");
	optics_setup(0x6a, 0U);
	odi_board_sfp_slave_pin(1);
	CHECK(odi_board_optics() == 0 && odi_mock.log_n == 1 && odi_mock.log[0].val == 0x00082001U,
	      "optics: 0x00082001, bit 27 left to the mirror while it holds the pin");
	optics_setup(0x6a, 0U);
	odi_board_sfp_slave_pin(0);
	CHECK(odi_board_optics() == 0 && odi_mock.log[0].val == 0x08082001U,
	      "optics: 0x08082001 again once the mirror gave the pin back");
}
/* The table of a laser driver as a module is made: its control byte, its
 * modulation words and its power set-point, none of which but the last is
 * ever to be written.
 */
static void ldd_setup(uint8_t page, uint8_t persist)
{
	optics_setup(0x6a, page);
	memset(fake_table2, 0, sizeof(fake_table2));
	fake_table2[0xa5 - 0x80] = 0xa3;
	fake_table2[0xab - 0x80] = 0x5f;
	fake_table2[0xac - 0x80] = 0x80;
	fake_table2[0xc7 - 0x80] = persist;
	fake_ldd_writes = 0;
	fake_ldd_write_rc = 0;
	fake_ldd_write_lost = 0;
	odi_board_ldd_made = 0;			/* a boot of its own */
	odi_board_ldd_power_steps = 0;
	fake_table2[0xa8 - 0x80] = 0x83;
}

/* The power set-point of the laser driver: one byte, raised by a bounded
 * number of steps above the made one, and never from a value that is not
 * known to be the made one.
 */
static void test_laser_power(void)
{
	uint8_t *set = &fake_table2[0xa8 - 0x80];
	unsigned int steps = 99;
	int made = 0;

	/* Before the laser verb found the chip: nothing is read or written. */
	ldd_setup(0, 0x03);
	odi_board_laser_state.ldd_id = -1;
	CHECK(odi_board_laser_power(19, -1) == -ENODEV && fake_ldd_writes == 0 && fake_page_writes == 0,
	      "power: no chip found yet, nothing touched");

	/* Not told the made set-point: what the chip holds at the first
	 * call is taken for it, and raised from there. */
	ldd_setup(0, 0x03);
	CHECK(odi_board_laser(NULL) == 0, "power: the laser verb finds the chip");
	odi_board_laser_power_get(&made, &steps);
	CHECK(made == -1 && steps == 0, "power: nothing known before the first look");
	fake_page_writes = 0;
	CHECK(odi_board_laser_power(19, -1) == 0 && *set == 0x96 && fake_ldd_writes == 1,
	      "power 19: 19 steps above the made set-point, one write");
	CHECK(fake_table2[0xa5 - 0x80] == 0xa3 && fake_table2[0xab - 0x80] == 0x5f &&
	      fake_table2[0xac - 0x80] == 0x80, "power 19: nothing else is written");
	CHECK(fake_a2_page == 0U && fake_page_writes == 2, "power 19: page 2 selected and put back");
	odi_board_laser_power_get(&made, &steps);
	CHECK(made == 0x83 && steps == 19, "power 19: the made set-point and the steps are known");
	/* Another raise counts from the made one, not from what is there. */
	CHECK(odi_board_laser_power(21, -1) == 0 && *set == 0x98 && fake_ldd_writes == 2,
	      "power 21 after 19: 21 above the made one");
	CHECK(odi_board_laser_power(21, -1) == 0 && fake_ldd_writes == 2, "the same again: no write");
	CHECK(odi_board_laser_power(22, -1) == -ERANGE && *set == 0x98 && fake_ldd_writes == 2,
	      "more than 21 steps: refused, nothing written");
	CHECK(odi_board_laser_power_restore() == 0 && *set == 0x83 && fake_ldd_writes == 3,
	      "restore: the made set-point again");
	CHECK(odi_board_laser_power_restore() == 0 && fake_ldd_writes == 3, "restore twice: nothing more");
	odi_board_laser_power_get(&made, &steps);
	CHECK(made == 0x83 && steps == 0, "restore: no steps left");
	CHECK(fake_table2[0xa5 - 0x80] == 0xa3 && fake_table2[0xab - 0x80] == 0x5f &&
	      fake_table2[0xac - 0x80] == 0x80, "and still nothing else was written");

	/* A boot that raised nothing has nothing to put back: not a read. */
	ldd_setup(0, 0x03);
	CHECK(odi_board_laser(NULL) == 0, "restore: chip found");
	fake_page_writes = 0;
	CHECK(odi_board_laser_power_restore() == 0 && fake_ldd_writes == 0 && fake_page_writes == 0,
	      "restore with nothing raised: the chip is not touched");
	CHECK(odi_board_laser_power(0, -1) == 0 && fake_ldd_writes == 0, "power 0 on a chip as made: no write");
	odi_board_laser_power_get(&made, &steps);
	CHECK(made == 0x83 && steps == 0, "but the made set-point is known from it");

	/* A chip that holds a raise a boot before left there: told the
	 * made set-point, the raise that is there is the raise. */
	ldd_setup(2, 0x03);
	*set = 0x96;
	CHECK(odi_board_laser(NULL) == 0 && odi_board_laser_power(19, 0x83) == 0 && *set == 0x96 &&
	      fake_ldd_writes == 0, "told the made set-point: what is there is 19 above it, no write");
	odi_board_laser_power_get(&made, &steps);
	CHECK(made == 0x83 && steps == 19, "told the made set-point: it is known now");
	CHECK(odi_board_laser_power(21, 0x83) == 0 && *set == 0x98 && fake_ldd_writes == 1,
	      "told the made set-point: 21 is 21 above it, not above what was there");
	CHECK(odi_board_laser_power(5, -1) == 0 && *set == 0x88,
	      "and a call that is not told it counts from the one that was told");
	CHECK(odi_board_laser_power_restore() == 0 && *set == 0x83, "restore: the made set-point it was told");

	/* Told a made set-point the chip does not fit: not that chip. */
	ldd_setup(0, 0x03);
	CHECK(odi_board_laser(NULL) == 0 && odi_board_laser_power(5, 0x90) == -ESTALE &&
	      *set == 0x83 && fake_ldd_writes == 0 && fake_a2_page == 0U,
	      "the chip holds less than the made set-point it was told: -ESTALE");
	CHECK(odi_board_laser_power(5, 0x6d) == -ESTALE && *set == 0x83 && fake_ldd_writes == 0,
	      "the chip holds more than any raise above it: -ESTALE");
	odi_board_laser_power_get(&made, &steps);
	CHECK(made == -1 && steps == 0, "and a made set-point that was refused is not kept");
	CHECK(odi_board_laser_power(5, 0x6e) == 0 && *set == 0x73,
	      "21 above it is the most it may hold");
	CHECK(odi_board_laser_power(5, 0x100) == -ERANGE, "a made set-point that is no byte: -ERANGE");

	/* The top of the byte. */
	ldd_setup(0, 0x03);
	*set = 0xf5;
	CHECK(odi_board_laser(NULL) == 0 && odi_board_laser_power(11, -1) == -ERANGE &&
	      *set == 0xf5 && fake_ldd_writes == 0, "a raise past the byte: -ERANGE, nothing written");
	CHECK(odi_board_laser_power(10, -1) == 0 && *set == 0xff, "to the top of it: written");

	/* A chip that would keep the write in its EEPROM is not written. */
	ldd_setup(0, 0x00);
	CHECK(odi_board_laser(NULL) == 0 && odi_board_laser_power(19, -1) == -EPERM &&
	      *set == 0x83 && fake_ldd_writes == 0 && fake_a2_page == 0U,
	      "writes persist: -EPERM, byte untouched, page put back");

	/* A write that fails, and one that does not take. */
	ldd_setup(0, 0x03);
	fake_ldd_write_rc = -ENXIO;
	CHECK(odi_board_laser(NULL) == 0 && odi_board_laser_power(19, -1) == -ENXIO && fake_a2_page == 0U,
	      "write fails: its error, page put back");
	odi_board_laser_power_get(&made, &steps);
	CHECK(steps == 0 && odi_board_laser_power_restore() == 0 && fake_ldd_writes == 1,
	      "write fails: nothing to restore");
	ldd_setup(0, 0x03);
	fake_ldd_write_lost = 1;
	CHECK(odi_board_laser(NULL) == 0 && odi_board_laser_power(19, -1) == -EIO, "write does not take: -EIO");

	/* Another chip under the id byte by the time of the call. */
	ldd_setup(0, 0x03);
	CHECK(odi_board_laser(NULL) == 0, "power: chip found");
	fake_ldd_id = 0x55;
	CHECK(odi_board_laser_power(19, -1) == -ENODEV && fake_ldd_writes == 0, "another chip now: -ENODEV, no write");
	fake_ldd_id = 0x6a;
	ldd_setup(0, 0x03);
}

static int run_unit_checks(void)
{
	test_replay_order_and_kinds();
	test_soc_addresses_allowlisted();
	test_optics();
	test_optics_page_select();
	test_optics_id_retry();
	test_optics_unknown_laser_driver();
	test_optics_sfp_slave_pin();
	test_tx_disable();
	test_laser_power();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("odi_board_test: ok\n");
	return 0;
}

static int run_dump(const char *out_path)
{
	FILE *f = fopen(out_path, "w");

	if (!f) {
		fprintf(stderr, "odi_board_test: cannot open %s for writing\n", out_path);
		return 1;
	}

	odi_mock_reset();
	odi_mock_mark(0);
	odi_board_init();
	odi_mock_mark(0x80000000U);

	odi_mock_dump(f);
	fclose(f);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc >= 3 && strcmp(argv[1], "dump") == 0)
		return run_dump(argv[2]);
	return run_unit_checks();
}

/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_epon_hw_test.c -- the EPON MAC register sequences of odi_epon_hw.c
 * against the register mock.
 *
 * The expected writes of the LLID entry set, the registration request and
 * the interrupt handler are the ones the stock kernel makes for the same
 * call from the same register state, as recorded under the emulator the
 * bring-up table comes from (docs/EPON.md): the registers start here
 * from the values that run started from, and every write is compared in
 * order, address and value. FEC, the churning keys and the OAM settings
 * are compared the same way, a field at a time.
 */
#include "odi_switch_unity.h"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_epon_hw.c"

#include <stdio.h>

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

struct wr {
	uint32_t addr;
	uint32_t val;
};

static void set_reg(uint32_t off, uint32_t v) { odi_mock.regs[odi_mock_slot(off)] = v; }
static uint32_t get_reg(uint32_t off) { return odi_mock.regs[odi_mock_slot(off)]; }

/* The registers as the emulated stock kernel has them after its EPON MAC
 * init, where a sequence reads them.
 */
static void stock_state(void)
{
	odi_mock_reset();
	set_reg(0x036010, 0x00000008);	/* pending grants 4 */
	set_reg(0x036020, 0x000a008f);	/* nothing pending, LOS enabled */
	set_reg(0xf0213c, 0x8fff0fff);	/* flows 0..31 */
	set_reg(0xf02140, 0x0fff0fff);	/* flows 32..63 */
	set_reg(0x022030, 0x00000300);
	set_reg(0x036014, 0x0001a000);
	set_reg(0x022a74, 0x00000010);	/* in sync */
}

static unsigned int delays;
static uint32_t delay_sum;

static void delay_hook(uint32_t usecs)
{
	delays++;
	delay_sum += usecs;
}

/* The writes logged since the last odi_mock_reset() or log_clear() are
 * exactly want[0..n).
 */
static void log_clear(void)
{
	odi_mock.log_n = 0;
	delays = 0;
	delay_sum = 0;
}

static void expect_writes(const struct wr *want, unsigned int n, const char *what)
{
	unsigned int i, got = 0;
	int bad = 0;

	for (i = 0; i < odi_mock.log_n; i++) {
		const struct odi_mock_write *e = &odi_mock.log[i];

		if (e->kind != 'W')
			continue;
		if (got < n && (e->addr != want[got].addr || e->val != want[got].val) && !bad) {
			fprintf(stderr, "%s: write %u is 0x%06x = 0x%08x, the stock write is 0x%06x = 0x%08x\n",
				what, got, (unsigned int)e->addr, (unsigned int)e->val,
				(unsigned int)want[got].addr, (unsigned int)want[got].val);
			bad = 1;
		}
		got++;
	}
	if (got != n) {
		fprintf(stderr, "%s: %u writes, the stock sequence has %u\n", what, got, n);
		bad = 1;
	}
	CHECK(!bad, what);
}

#define EXPECT(arr, what) expect_writes(arr, sizeof(arr) / sizeof((arr)[0]), what)

/* The eight data flows of entry idx going off (or on), from reg value v. */
static unsigned int flows(struct wr *w, unsigned int idx, int on, uint32_t *v)
{
	uint32_t first = 16U * (idx / 2U), off = first < 32U ? 0xf0213cU : 0xf02140U;
	unsigned int i;

	for (i = 0; i < 8; i++) {
		uint32_t bit = 1U << ((first + i) % 32U);

		*v = on ? (*v | bit) : (*v & ~bit);
		w[i].addr = off;
		w[i].val = *v;
	}
	return 8;
}

/* A drain engine that stays busy: the flag comes up with the command. */
static void drain_busy_hook(uint32_t off, uint32_t val)
{
	if (off == 0xf020e4U)
		odi_mock.regs[odi_mock_slot(off)] = val | 1U;
}

static void test_llid_set(void)
{
	static const uint8_t mac[6] = { 0x02, 0, 0, 0, 0, 0x02 };
	struct odi_epon_llid e = { .idx = 0, .valid = 0, .llid = 0x7fff };
	struct odi_epon_llid back = { .idx = 0 };
	struct wr want[32];
	uint32_t sid = 0x8fff0fff;
	unsigned int n = 0;

	memcpy(e.mac, mac, 6);
	stock_state();
	want[n++] = (struct wr){ 0x03603c, 0 };
	want[n++] = (struct wr){ 0x036040, 0 };
	want[n++] = (struct wr){ 0x036044, 0x7fff };
	n += flows(&want[n], 0, 0, &sid);
	want[n++] = (struct wr){ 0x03603c, 0x200 };
	want[n++] = (struct wr){ 0x036040, 0x2 };
	want[n++] = (struct wr){ 0x036044, 0x7fff };
	want[n++] = (struct wr){ 0xf020e4, 0xfe };	/* the dying gasp queue drained */
	CHECK(odi_epon_hw_llid_set(&e) == 0, "the entry is set");
	expect_writes(want, n, "LLID entry set, unregistered, a fresh table");

	odi_epon_hw_llid_get(&back);
	CHECK(back.valid == 0 && back.llid == 0x7fff && !memcmp(back.mac, mac, 6),
	      "the entry reads back");
	CHECK(!odi_epon_hw_any_llid(), "no entry is registered");

	/* What the MAC writes on a REGISTER: the LLID and the valid bit. */
	set_reg(0x036044, 0x00009234);
	odi_epon_hw_llid_get(&back);
	CHECK(back.valid == 1 && back.llid == 0x1234 && !memcmp(back.mac, mac, 6),
	      "a registered entry reads back");
	CHECK(odi_epon_hw_any_llid(), "an entry is registered");

	/* Another entry dropped while entry 0 is registered: no drain. */
	log_clear();
	e.idx = 2;
	CHECK(odi_epon_hw_llid_set(&e) == 0, "entry 2 is set");
	{
		unsigned int i, drains = 0;

		for (i = 0; i < odi_mock.log_n; i++)
			if (odi_mock.log[i].kind == 'W' && odi_mock.log[i].addr == 0xf020e4)
				drains++;
		CHECK(drains == 0, "the dying gasp queue is kept while a link is registered");
	}
	CHECK((get_reg(0xf0213c) & 0x00ff0000U) == 0, "the flows of entry 2 are off");
	CHECK((get_reg(0xf0213c) & 0x000000ffU) == 0, "the flows of entry 0 stay as they were");

	/* A valid entry written by hand keeps its flows as they are. */
	stock_state();
	e.idx = 0;
	e.valid = 1;
	e.llid = 0x0123;
	CHECK(odi_epon_hw_llid_set(&e) == 0, "a valid entry is set");
	CHECK(get_reg(0x036044) == 0x8123U, "LLID and valid in the low word");
	CHECK(get_reg(0xf0213c) == 0x8fff0fffU, "no flow touched");

	e.idx = 8;
	CHECK(odi_epon_hw_llid_set(&e) == -EINVAL, "an entry past the table is refused");

	/* A drain that never ends is reported. */
	stock_state();
	odi_mock.poll_stuck = 1;
	odi_mock_write_hook = drain_busy_hook;
	e.idx = 0;
	e.valid = 0;
	e.llid = 0x7fff;
	CHECK(odi_epon_hw_llid_set(&e) == -ETIMEDOUT, "a drain that never ends is an error");
	odi_mock.poll_stuck = 0;
	odi_mock_write_hook = NULL;
}

static void test_register(void)
{
	static const struct wr first[] = {
		{ 0x03600c, 0x0 },
		{ 0x036010, 0x8 },
		{ 0x036020, 0x000a00cf },	/* the REGISTER source enabled */
		{ 0x036010, 0x8 },		/* the request off */
		{ 0x022800, 0x10 },
		{ 0x022030, 0x100 },
		{ 0x022030, 0x300 },
		{ 0x022800, 0x0 },
		{ 0x036180, 0x0 },
		{ 0x036014, 0x18000 },
		{ 0x036014, 0x1a000 },
		{ 0x03614c, 0x2 },
		{ 0x03614c, 0x0 },
		{ 0x036010, 0x9 },		/* the request */
	};
	static const struct wr again[] = {
		{ 0x03600c, 0x0 },
		{ 0x036010, 0x9 },
		{ 0x036020, 0x000a00cf },
		{ 0x036010, 0x8 },
		{ 0x022800, 0x10 },
		{ 0x022030, 0x100 },
		{ 0x022030, 0x300 },
		{ 0x022800, 0x0 },
		{ 0x036180, 0x0 },
		{ 0x036014, 0x18000 },
		{ 0x036014, 0x1a000 },
		{ 0x03614c, 0x2 },
		{ 0x03614c, 0x0 },
		{ 0x036010, 0x9 },
	};
	static const struct wr registered[] = {
		{ 0x03600c, 0x2 },
		{ 0x036010, 0x8 },
		{ 0x036020, 0x000a00cf },
		{ 0x036010, 0x9 },
	};

	stock_state();
	set_reg(0x036044, 0x7fff);
	log_clear();
	odi_epon_hw_register(0, 0x5a, 0, delay_hook);
	EXPECT(first, "registration request, no entry registered");
	CHECK(delays == 1 && delay_sum == (0x5aU & 0x3fU), "the random wait is the low six bits");

	log_clear();
	odi_epon_hw_register(0, 0x5a, 0, delay_hook);
	EXPECT(again, "registration request, the retry");

	/* The seed lands in its field. */
	stock_state();
	odi_epon_hw_register(0, 0, 0xbeef, NULL);
	CHECK(get_reg(0x036180) == 0xbeefU, "the discovery seed is written");

	/* With an entry registered the MAC is not reset under it. */
	stock_state();
	set_reg(0x036044, 0x9234);
	log_clear();
	odi_epon_hw_register(2, 0x5a, 0x1111, delay_hook);
	EXPECT(registered, "registration request with a link up: no reset");
	CHECK(delays == 0, "and no wait");
}

static void test_irq(void)
{
	struct odi_epon_irq_events ev;
	struct wr want[80];
	uint32_t sid;
	unsigned int n, idx;

	/* A registration completed for entry 0: status bit 2 low, bit 8 set. */
	stock_state();
	set_reg(0x036020, 0x000a01cb);
	set_reg(0xf0213c, 0x8fff0f00);
	log_clear();
	odi_epon_hw_irq_service(&ev, 1, delay_hook);
	n = 0;
	want[n++] = (struct wr){ 0x036020, 0x000a01cf };	/* acknowledged */
	want[n++] = (struct wr){ 0x036020, 0x000a018f };	/* its source disabled */
	sid = 0x8fff0f00;
	n += flows(&want[n], 0, 1, &sid);
	expect_writes(want, n, "interrupt: a registration completed");
	CHECK(ev.registered && ev.reg_idx == 0 && !ev.reg_failed && !ev.los_changed,
	      "the event names entry 0");
	CHECK(get_reg(0xf0213c) == 0x8fff0fffU, "its data flows are on");

	/* The same registration with the flows held: told, and no flow. */
	stock_state();
	set_reg(0x036020, 0x000a01cb);
	set_reg(0xf0213c, 0x8fff0f00);
	odi_epon_hw_irq_service(&ev, 0, delay_hook);
	CHECK(ev.registered && ev.reg_idx == 0 && !ev.reg_failed,
	      "a registration with the flows held is told all the same");
	CHECK(get_reg(0xf0213c) == 0x8fff0f00U, "and its data flows stay off");

	/* A copy of every GATE to the CPU, and none: one bit, the rest kept. */
	set_reg(0x03609c, 0x00000005);
	odi_epon_hw_gate_trap(1);
	CHECK(get_reg(0x03609c) == 0x00000007U, "GATEs are copied to the CPU");
	odi_epon_hw_gate_trap(0);
	CHECK(get_reg(0x03609c) == 0x00000005U, "and kept from it again");

	/* How long a link lasted: the two timestamps, and the turns of their
	 * clock from the span the CPU saw. */
	CHECK(odi_epon_hw_span_ms(1000U, 1000U + 121U * 62500U, 150U) == 121U,
	      "a link of a tenth of a second is its two timestamps apart");
	CHECK(odi_epon_hw_span_ms(0xffff0000U, 0x00010000U + 62500U, 3U) == 3U,
	      "over the turn of the clock too");
	CHECK(odi_epon_hw_span_ms(5U, 5U + 28677U * 62500U, 853400U) == 853310U,
	      "a link of a quarter of an hour counts the twelve turns of the clock");
	CHECK(odi_epon_hw_span_ms(5U, 5U + 28677U * 62500U, 853250U) == 853310U,
	      "whether the CPU saw the frames late or early");
	CHECK(odi_epon_hw_span_ms(0U, 68000U * 62500U, 67990U) == 68000U,
	      "and none for a link just under one turn");
	CHECK(odi_epon_hw_span_ms(0U, 100U * 62500U, 68819U) == 68819U,
	      "one for a link just over it");
	CHECK(odi_epon_hw_span_ms(0U, 0U, 0xffffffffU) == 0xffffffffU,
	      "the longest span it can tell is where it stops");

	/* The same without the success bit: no flow. */
	stock_state();
	set_reg(0x036020, 0x000a00cb);
	set_reg(0xf0213c, 0x8fff0f00);
	odi_epon_hw_irq_service(&ev, 1, delay_hook);
	CHECK(!ev.registered && ev.reg_failed, "a registration that failed is told apart");
	CHECK(get_reg(0xf0213c) == 0x8fff0f00U, "and turns no flow on");

	/* The signal went, entry 0 registered. */
	stock_state();
	set_reg(0x036020, 0x000a0187);
	set_reg(0x022a74, 0x00000000);
	set_reg(0x03603c, 0x200);
	set_reg(0x036040, 0x2);
	set_reg(0x036044, 0x9234);
	log_clear();
	odi_epon_hw_irq_service(&ev, 1, delay_hook);
	n = 0;
	want[n++] = (struct wr){ 0x036020, 0x000a018f };	/* acknowledged */
	want[n++] = (struct wr){ 0x036020, 0x000a010f };	/* the LOS source disabled */
	sid = 0x8fff0fff;
	for (idx = 0; idx < 8; idx += 2) {
		uint32_t base = 0x03603cU + 12U * idx;
		uint32_t w0 = idx ? 0 : 0x200, w1 = idx ? 0 : 0x2;

		if (idx == 4)
			sid = 0x0fff0fff;
		want[n++] = (struct wr){ base, w0 };
		want[n++] = (struct wr){ base + 4, w1 };
		want[n++] = (struct wr){ base + 8, 0x7fff };
		n += flows(&want[n], idx, 0, &sid);
		want[n++] = (struct wr){ base, w0 };
		want[n++] = (struct wr){ base + 4, w1 };
		want[n++] = (struct wr){ base + 8, 0x7fff };
		want[n++] = (struct wr){ 0xf020e4, 0xfe };
	}
	want[n++] = (struct wr){ 0x036020, 0x000a018f };	/* enabled again */
	expect_writes(want, n, "interrupt: the signal went");
	CHECK(ev.los_changed && ev.los == 1 && !ev.registered, "the event says no signal");
	CHECK(delays == 51 && delay_sum == 102, "51 samples 2 us apart settle the state");
	CHECK(!odi_epon_hw_any_llid(), "no entry is left registered");

	/* The signal is back. */
	stock_state();
	set_reg(0x036020, 0x000a0187);
	log_clear();
	odi_epon_hw_irq_service(&ev, 1, delay_hook);
	n = 0;
	want[n++] = (struct wr){ 0x036020, 0x000a018f };
	want[n++] = (struct wr){ 0x036020, 0x000a010f };
	want[n++] = (struct wr){ 0x036020, 0x000a018f };
	expect_writes(want, n, "interrupt: the signal is back");
	CHECK(ev.los_changed && ev.los == 0, "the event says signal");

	/* Nothing pending: nothing written. */
	stock_state();
	log_clear();
	odi_epon_hw_irq_service(&ev, 1, delay_hook);
	expect_writes(want, 0, "interrupt: nothing pending");
	CHECK(!ev.registered && !ev.los_changed && !ev.others && !ev.llid_flags, "no event");

	/* The other sources: acknowledged, their enable bits left alone. */
	stock_state();
	set_reg(0x036020, 0x000a008fU & ~((1U << 1) | (1U << 19) | (1U << 17)));
	odi_epon_hw_irq_service(&ev, 1, delay_hook);
	CHECK(ev.others == ((1U << 0) | (1U << 4) | (1U << 5)), "sources 0, 4 and 5 are reported");
	CHECK(get_reg(0x036020) == 0x000a008fU, "acknowledged, no enable bit set");

	/* The per-LLID source: its flags read and cleared. */
	stock_state();
	set_reg(0x036020, (0x000a008fU & ~1U) | (0x05U << 9));
	odi_epon_hw_irq_service(&ev, 1, delay_hook);
	CHECK(ev.llid_flags == 0x05, "the per-LLID flags are reported");
	CHECK(get_reg(0x036020) == 0x000a008fU, "and cleared");

	/* A line that never holds still ends at the sample limit. */
	stock_state();
	log_clear();
	(void)odi_epon_hw_los_debounced(delay_hook);
	CHECK(delays == 51, "a steady line takes 51 samples");
}

static uint32_t flip;

static void flip_hook(uint32_t off)
{
	if (off == ODI_EPON_SIGNAL_OFF) {
		flip ^= 0x10U;
		odi_mock.regs[odi_mock_slot(off)] = flip;
	}
}

static void test_los_bounce(void)
{
	stock_state();
	log_clear();
	odi_mock_read_hook = flip_hook;
	(void)odi_epon_hw_los_debounced(delay_hook);
	odi_mock_read_hook = NULL;
	CHECK(delays == ODI_EPON_LOS_MAX_SAMPLES, "a line that never settles stops at the limit");

	set_reg(0x022a74, 0x10);
	CHECK(odi_epon_hw_los() == 0, "field 1: in sync");
	set_reg(0x022a74, 0x00);
	CHECK(odi_epon_hw_los() == 1, "field 0: no signal");
	set_reg(0x022a74, 0x30);
	CHECK(odi_epon_hw_los() == 1, "any other value: no signal");
}

/* The receiver state word and the clock recovery reset: the reads and the
 * writes of the stock link state call and of its reset, from the same
 * emulated run as the rest.
 */
static void test_rx_state_cdr(void)
{
	static const struct wr reset[] = {
		{ 0x0220a4, 0x0000 }, { 0x022800, 0x0000 }, { 0x022800, 0x0002 },
		{ 0x0220a4, 0x8000 },
	};
	static const struct wr reset_kept[] = {
		{ 0x0220a4, 0x0123 }, { 0x022800, 0x0010 }, { 0x022800, 0x0012 },
		{ 0x0220a4, 0x8123 },
	};
	struct odi_epon_rx_state rx;
	struct odi_epon_cdr_watch w = { 0 };

	stock_state();
	set_reg(0x022a74, 0x000);
	odi_epon_hw_rx_state(&rx);
	CHECK(!rx.detect && !rx.sync && rx.state == 0x000, "0x000: dark");
	set_reg(0x022a74, 0x100);
	odi_epon_hw_rx_state(&rx);
	CHECK(rx.detect && !rx.sync && rx.state == 0x100, "bit 8: light, no sync");
	set_reg(0x022a74, 0x110);
	odi_epon_hw_rx_state(&rx);
	CHECK(rx.detect && rx.sync && rx.state == 0x110, "bit 8 and bit 4: light and sync");
	set_reg(0x022a74, 0x020);
	odi_epon_hw_rx_state(&rx);
	CHECK(!rx.detect && !rx.sync, "field 7:4 at 2 is not sync");
	set_reg(0x022a74, 0xfffff0f0);
	odi_epon_hw_rx_state(&rx);
	CHECK(!rx.detect && rx.sync && rx.state == 0x0f0, "sync is bit 4 alone, the state nine bits");

	stock_state();
	log_clear();
	odi_epon_hw_cdr_reset(delay_hook);
	expect_writes(reset, 4, "clock recovery reset");
	CHECK(delays == 3 && delay_sum == 12000, "1 ms, 10 ms, 1 ms");

	/* The other bits of both words stay. */
	stock_state();
	set_reg(0x0220a4, 0x8123);
	set_reg(0x022800, 0x0012);
	log_clear();
	odi_epon_hw_cdr_reset(NULL);
	expect_writes(reset_kept, 4, "clock recovery reset, other bits kept");

	/* Dark: never. */
	stock_state();
	set_reg(0x022a74, 0x000);
	log_clear();
	CHECK(!odi_epon_hw_cdr_watch(&w, 0, delay_hook, NULL), "dark at 0 s");
	CHECK(!odi_epon_hw_cdr_watch(&w, 5000, delay_hook, NULL), "dark at 5 s");
	CHECK(!w.waiting && !w.resets, "dark: nothing counted");
	expect_writes(reset, 0, "dark: no write");

	/* In sync: never. */
	set_reg(0x022a74, 0x110);
	CHECK(!odi_epon_hw_cdr_watch(&w, 6000, delay_hook, &rx), "in sync");
	CHECK(!odi_epon_hw_cdr_watch(&w, 9000, delay_hook, &rx), "in sync, later");
	CHECK(!w.waiting && rx.detect && rx.sync, "in sync: nothing counted, the state handed back");
	expect_writes(reset, 0, "in sync: no write");

	/* Light without sync: after 2 s, and every 2 s. */
	set_reg(0x022a74, 0x100);
	CHECK(!odi_epon_hw_cdr_watch(&w, 10000, delay_hook, NULL), "first seen: no reset yet");
	CHECK(!odi_epon_hw_cdr_watch(&w, 11000, delay_hook, NULL), "1 s: not yet");
	CHECK(!odi_epon_hw_cdr_watch(&w, 11999, delay_hook, NULL), "1.999 s: not yet");
	expect_writes(reset, 0, "light without sync, under 2 s: no write");
	CHECK(odi_epon_hw_cdr_watch(&w, 12000, delay_hook, NULL) == 1, "2 s: reset");
	expect_writes(reset, 4, "the reset of the watch");
	CHECK(w.resets == 1, "counted");
	log_clear();
	CHECK(!odi_epon_hw_cdr_watch(&w, 13000, delay_hook, NULL), "1 s after a reset: not yet");
	CHECK(odi_epon_hw_cdr_watch(&w, 14000, delay_hook, NULL) == 1, "2 s after: again");
	CHECK(w.resets == 2, "counted again");

	/* Sync ends the count; so does darkness. */
	set_reg(0x022a74, 0x110);
	CHECK(!odi_epon_hw_cdr_watch(&w, 15000, delay_hook, NULL), "sync");
	set_reg(0x022a74, 0x100);
	CHECK(!odi_epon_hw_cdr_watch(&w, 16500, delay_hook, NULL), "light without sync again: from now");
	set_reg(0x022a74, 0x000);
	CHECK(!odi_epon_hw_cdr_watch(&w, 17500, delay_hook, NULL), "dark in between");
	set_reg(0x022a74, 0x100);
	CHECK(!odi_epon_hw_cdr_watch(&w, 18000, delay_hook, NULL), "and from now again");
	CHECK(!odi_epon_hw_cdr_watch(&w, 19999, delay_hook, NULL), "not 2 s yet");
	CHECK(odi_epon_hw_cdr_watch(&w, 20000, delay_hook, NULL) == 1, "2 s of it: reset");
	CHECK(w.resets == 3, "three in all");

	/* The clock wraps. */
	w.waiting = 0;
	CHECK(!odi_epon_hw_cdr_watch(&w, 0xfffffc18U, delay_hook, NULL), "first seen before the wrap");
	CHECK(!odi_epon_hw_cdr_watch(&w, 0x000003e7U, delay_hook, NULL), "1.999 s across it");
	CHECK(odi_epon_hw_cdr_watch(&w, 0x000003e8U, delay_hook, NULL) == 1, "2 s across it");
}

static void test_fec_keys_oam(void)
{
	static const struct wr us_on[] = {
		{ 0xf020d8, 0x8 }, { 0x036000, 0x8002 }, { 0x022808, 0x3000 },
	};
	static const struct wr ds_on[] = {
		{ 0x022030, 0x0 }, { 0x036000, 0x2 }, { 0x022030, 0x200 },
		{ 0x036034, 0x50e }, { 0x022800, 0x10 }, { 0x022030, 0x0 },
		{ 0x022030, 0x200 }, { 0x022800, 0x0 },
	};
	static const struct wr us_off[] = {
		{ 0x036000, 0x0 }, { 0xf020d8, 0x0 }, { 0x022808, 0x0 },
	};
	static const struct wr ds_off[] = {
		{ 0x022030, 0x0 }, { 0x036000, 0x8000 }, { 0x022030, 0x200 },
		{ 0x036034, 0x0 }, { 0x022800, 0x10 }, { 0x022030, 0x0 },
		{ 0x022030, 0x200 }, { 0x022800, 0x0 },
	};
	static const uint8_t k0[3] = { 0xc1, 0xc2, 0xc3 }, k1[3] = { 0xd1, 0xd2, 0xd3 };
	int us, ds;

	odi_mock_reset();
	set_reg(0x036000, 0x8000);	/* downstream FEC off, as after the MAC init */
	set_reg(0x022030, 0x200);
	odi_epon_hw_fec_get(&us, &ds);
	CHECK(us == 0 && ds == 0, "FEC off both ways");
	log_clear();
	odi_epon_hw_fec_us_set(1);
	EXPECT(us_on, "upstream FEC on");
	log_clear();
	odi_epon_hw_fec_ds_set(1);
	EXPECT(ds_on, "downstream FEC on");
	odi_epon_hw_fec_get(&us, &ds);
	CHECK(us == 1 && ds == 1, "FEC on both ways");
	log_clear();
	odi_epon_hw_fec_us_set(0);
	EXPECT(us_off, "upstream FEC off");
	log_clear();
	odi_epon_hw_fec_ds_set(0);
	EXPECT(ds_off, "downstream FEC off");
	odi_epon_hw_fec_get(&us, &ds);
	CHECK(us == 0 && ds == 0, "FEC off again");

	odi_mock_reset();
	set_reg(0x0360a8, 0xff000000);
	CHECK(odi_epon_hw_churn_key_set(0, 0, k0) == 0, "key 0 of entry 0");
	CHECK(get_reg(0x0360a8) == 0xffc1c2c3U, "24 bits, the rest kept");
	CHECK(odi_epon_hw_churn_key_set(0, 1, k1) == 0, "key 1 of entry 0");
	CHECK(get_reg(0x0360c8) == 0x00d1d2d3U, "at its own register");
	CHECK(odi_epon_hw_churn_key_set(2, 1, k1) == 0, "key 1 of entry 2");
	CHECK(get_reg(0x0360d0) == 0x00d1d2d3U, "a word an entry");
	CHECK(odi_epon_hw_churn_key_set(8, 0, k0) == -EINVAL, "an entry past the table");
	CHECK(odi_epon_hw_churn_key_set(0, 2, k0) == -EINVAL, "a third key");

	odi_mock_reset();
	set_reg(0x017088, 0xffffffff);
	set_reg(0x01708c, 0xffffffff);
	odi_epon_hw_oam_loopback(1);
	CHECK(get_reg(0x017088) == 0xffffffdfU, "the parser of the PON port loops back");
	odi_epon_hw_oam_loopback(0);
	CHECK(get_reg(0x017088) == 0xffffffcfU, "and forwards again");
	odi_epon_hw_oam_up();
	CHECK(get_reg(0x01708c) == 0xffffffcfU, "the multiplexer of the PON port forwards");

	CHECK(odi_epon_llid_oam_flow(0) == 8 && odi_epon_llid_oam_flow(1) == 10 &&
	      odi_epon_llid_oam_flow(2) == 24 && odi_epon_llid_oam_flow(3) == 26 &&
	      odi_epon_llid_oam_flow(4) == 40 && odi_epon_llid_oam_flow(5) == 42 &&
	      odi_epon_llid_oam_flow(6) == 56 && odi_epon_llid_oam_flow(7) == 58,
	      "the OAM flow of each entry");
	CHECK(odi_epon_llid_data_flow(0) == 0 && odi_epon_llid_data_flow(2) == 16 &&
	      odi_epon_llid_data_flow(4) == 32 && odi_epon_llid_data_flow(6) == 48,
	      "the first data flow of each even entry");
}

int main(void)
{
	test_llid_set();
	test_register();
	test_irq();
	test_los_bounce();
	test_rx_state_cdr();
	test_fec_keys_oam();
	if (failures) {
		fprintf(stderr, "odi_epon_hw_test: %d FAILED\n", failures);
		return 1;
	}
	printf("odi_epon_hw_test: ok\n");
	return 0;
}

/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_gpon_ctr_test.c -- host test for odi_gpon_ctr.c, the GPON link
 * counter sampler, against a register model that behaves the way the
 * hardware does: every counter register clears when it is read, the two
 * selector banks answer for the index last written, and an address the
 * sampler has no business reading aborts the test.
 *
 * Covers: every counter in the table exactly once; the baseline sample
 * that only clears; accumulation past 2^32 (the 64-bit totals); one read
 * per register per sample, so no packed field loses its neighbour's count;
 * the 16-bit and 8-bit field split; saturation; the REI count, gathered in
 * O5 only and clamped; the alarm events and times, including a wrapping
 * millisecond clock; the time per ONU state and the transition counts; the
 * wait for a grant in O5 (what counts as time without one, the doubling, its
 * cap and its reset); and
 * the /proc/odi_gpon/status and /proc/odi_gpon/counters lines, against
 * test/fixtures/odi_gpon_ctr_status.txt and odi_gpon_ctr_counters.txt
 * (UPDATE=1 rewrites them; metricsd's own tests read the same lines).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the register model ---------------------------------------------- */

#define DSF_LO	0x701180U
#define DSF_HI	0x7011c8U
#define NDSF	((DSF_HI - DSF_LO) / 4U + 1U)

static uint32_t dsf[NDSF];		/* the counter registers */
static uint32_t ds_gem[16], usf[8];	/* behind the two selectors */
static uint32_t ds_gem_sel = 0xffU, usf_sel = 0xffU;
static uint32_t alarm_state, us_state, superframe;
static unsigned int dsf_reads[NDSF], ds_gem_reads[16], usf_reads[8];

static void model_reset(void)
{
	memset(dsf, 0, sizeof(dsf));
	memset(ds_gem, 0, sizeof(ds_gem));
	memset(usf, 0, sizeof(usf));
	ds_gem_sel = usf_sel = 0xffU;
	alarm_state = us_state = superframe = 0;
}

static void reads_reset(void)
{
	memset(dsf_reads, 0, sizeof(dsf_reads));
	memset(ds_gem_reads, 0, sizeof(ds_gem_reads));
	memset(usf_reads, 0, sizeof(usf_reads));
}

static uint32_t take(uint32_t *r)
{
	uint32_t v = *r;

	*r = 0;
	return v;
}

static uint32_t odi_reg_read(uint32_t off)
{
	if (off >= DSF_LO && off <= DSF_HI && (off & 3U) == 0) {
		dsf_reads[(off - DSF_LO) / 4U]++;
		return take(&dsf[(off - DSF_LO) / 4U]);
	}
	switch (off) {
	case 0x701008U:
		return alarm_state;
	case 0x701048U:
		return superframe;
	case 0x705008U:
		return us_state;
	case 0x704068U:
		if (ds_gem_sel > 6U)
			break;
		ds_gem_reads[ds_gem_sel]++;
		return take(&ds_gem[ds_gem_sel]);
	case 0x705148U:
		if (usf_sel > 4U)
			break;
		usf_reads[usf_sel]++;
		return take(&usf[usf_sel]);
	}
	fprintf(stderr, "odi_gpon_ctr_test: read of 0x%06x, outside the counter set\n", off);
	abort();
}

static void odi_reg_write(uint32_t off, uint32_t val)
{
	if (off == 0x704064U && val <= 6U) {
		ds_gem_sel = val;
		return;
	}
	if (off == 0x705140U && val <= 4U) {
		usf_sel = val;
		return;
	}
	fprintf(stderr, "odi_gpon_ctr_test: write 0x%x to 0x%06x\n", val, off);
	abort();
}

#define DSF(off)	dsf[((off) - DSF_LO) / 4U]

#include "../kernel/extra/drivers/net/ethernet/odi/odi_gpon_ctr.c"

/* ---- checks ----------------------------------------------------------- */

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

#define O1	ODI_GPON_STATE_O1
#define O2	ODI_GPON_STATE_O2
#define O3	ODI_GPON_STATE_O3
#define O4	ODI_GPON_STATE_O4
#define O5	ODI_GPON_STATE_O5

static struct odi_gpon_ctr c;

static void start(void)
{
	model_reset();
	odi_gpon_ctr_reset(&c);
	odi_gpon_ctr_sample(&c, 1000U, O5);	/* the baseline */
}

static void test_table(void)
{
	unsigned int seen[ODI_GPON_CTR_COUNT] = { 0 };
	unsigned int i, k;

	for (i = 0; i < CTR_NREGS; i++) {
		unsigned int bits = 0;

		for (k = 0; k < ctr_regs[i].nfields; k++) {
			const struct ctr_field *f = &ctr_regs[i].f[k];

			seen[f->id]++;
			CHECK(f->lsb + f->width <= 32U, "a field fits its register");
			bits += f->width;
		}
		CHECK(bits == 32U, "the fields of a register cover all 32 bits");
	}
	for (i = 0; i < ODI_GPON_CTR_COUNT; i++) {
		CHECK(seen[i] == 1, "every counter comes from exactly one field");
		CHECK(odi_gpon_ctr_names[i] && odi_gpon_ctr_names[i][0], "every counter has a name");
	}
}

static void test_baseline_clears_only(void)
{
	unsigned int i;

	model_reset();
	odi_gpon_ctr_reset(&c);
	/* What the block holds after boot: a saturated idle count, and some
	 * errors from before the driver looked. */
	DSF(ODI_GPON_DSF_GEM_IDLE_OFF) = 0xffffffffU;
	DSF(ODI_GPON_DSF_BIP_ERR_BLOCKS_OFF) = 1234U;
	ds_gem[1] = 99U;
	usf[4] = 1000U;
	odi_gpon_ctr_sample(&c, 5U, O1);
	for (i = 0; i < ODI_GPON_CTR_COUNT; i++) {
		CHECK(c.total[i] == 0, "the baseline adds nothing");
		CHECK(c.saturated[i] == 0, "the baseline marks nothing saturated");
	}
	CHECK(c.samples == 1, "the baseline counts as a sample");
	CHECK(DSF(ODI_GPON_DSF_GEM_IDLE_OFF) == 0 && ds_gem[1] == 0 && usf[4] == 0,
	      "the baseline cleared the hardware counters");
	CHECK(odi_gpon_ctr_rei_take(&c) == 0, "the baseline gives the REI nothing");
}

static void test_accumulate_and_clear_on_read(void)
{
	start();
	DSF(ODI_GPON_DSF_FEC_CORR_CW_OFF) = 253000U;
	DSF(ODI_GPON_DSF_BWMAP_OK_OFF) = 20700U;
	ds_gem[1] = 500U;
	usf[4] = 64000U;
	odi_gpon_ctr_sample(&c, 2000U, O5);
	CHECK(c.total[ODI_GPON_CTR_DS_FEC_CORRECTED_CW] == 253000U, "a direct counter adds");
	CHECK(c.total[ODI_GPON_CTR_DS_BWMAP_ACCEPTED] == 20700U, "BWmap allocations add");
	CHECK(c.total[ODI_GPON_CTR_DS_ETH_UNICAST] == 500U, "a DS GEM selector counter adds");
	CHECK(c.total[ODI_GPON_CTR_US_GEM_BYTES] == 64000U, "an upstream selector counter adds");

	/* Nothing new in hardware: the registers read 0, the totals hold. */
	odi_gpon_ctr_sample(&c, 3000U, O5);
	CHECK(c.total[ODI_GPON_CTR_DS_FEC_CORRECTED_CW] == 253000U, "a cleared register adds 0");
	CHECK(c.total[ODI_GPON_CTR_US_GEM_BYTES] == 64000U, "a cleared upstream register adds 0");

	DSF(ODI_GPON_DSF_FEC_CORR_CW_OFF) = 1000U;
	odi_gpon_ctr_sample(&c, 4000U, O5);
	CHECK(c.total[ODI_GPON_CTR_DS_FEC_CORRECTED_CW] == 254000U, "the next count adds on");
}

static void test_past_32_bits(void)
{
	unsigned int i;

	start();
	for (i = 0; i < 5; i++) {
		DSF(ODI_GPON_DSF_GEM_NON_IDLE_OFF) = 0xf0000000U;
		usf[4] = 0xf0000000U;
		odi_gpon_ctr_sample(&c, 2000U + i * 1000U, O5);
	}
	CHECK(c.total[ODI_GPON_CTR_DS_GEM_NON_IDLE] == 5ULL * 0xf0000000ULL,
	      "a direct total passes 2^32");
	CHECK(c.total[ODI_GPON_CTR_US_GEM_BYTES] == 5ULL * 0xf0000000ULL,
	      "an upstream total passes 2^32");
	CHECK(c.saturated[ODI_GPON_CTR_DS_GEM_NON_IDLE] == 0, "below all ones is not saturated");
}

static void test_one_read_per_register(void)
{
	unsigned int i;

	start();
	reads_reset();
	odi_gpon_ctr_sample(&c, 2000U, O5);
	for (i = 0; i < NDSF; i++)
		CHECK(dsf_reads[i] == 1, "each framer counter register is read once per sample");
	for (i = 0; i <= 6U; i++)
		CHECK(ds_gem_reads[i] == 1, "each DS GEM index is read once per sample");
	for (i = 0; i <= 4U; i++)
		CHECK(usf_reads[i] == 1, "each upstream index is read once per sample");
}

static void test_packed_fields(void)
{
	start();
	DSF(ODI_GPON_DSF_SYNC_ERRS_OFF) = (7U << 16) | 3U;
	DSF(ODI_GPON_DSF_PLOAM_ERRS_OFF) = (2U << 16) | 5U;
	DSF(ODI_GPON_DSF_BWMAP_ERRS_OFF) = (11U << 16) | 13U;
	DSF(ODI_GPON_DSF_BWMAP_INVALID_OFF) = (17U << 16) | 19U;
	DSF(ODI_GPON_DSF_ACTIVATION_REQS_OFF) = (23U << 16) | 29U;
	DSF(ODI_GPON_DSF_GEM_ERRS_OFF) = (31U << 16) | 37U;
	DSF(ODI_GPON_DSF_PLEND_CORR_OFF) = (0x12U << 24) | (0x34U << 16) | 0x5678U;
	usf[0] = (40U << 16) | 8000U;
	usf[1] = (2000U << 16) | 300U;
	usf[2] = (6U << 16) | 1U;
	usf[3] = (9U << 16) | 7900U;
	odi_gpon_ctr_sample(&c, 2000U, O5);
	CHECK(c.total[ODI_GPON_CTR_DS_SUPERFRAME_LOSS] == 3U, "superframe loss: low half");
	CHECK(c.total[ODI_GPON_CTR_DS_PLEND_FAIL] == 7U, "PLend fail: high half");
	CHECK(c.total[ODI_GPON_CTR_DS_PLOAM_CRC_ERR] == 5U, "PLOAM CRC: low half");
	CHECK(c.total[ODI_GPON_CTR_DS_PLOAM_OVERFLOW] == 2U, "PLOAM overflow: high half");
	CHECK(c.total[ODI_GPON_CTR_DS_BWMAP_CRC_ERR] == 13U, "BWmap CRC: low half");
	CHECK(c.total[ODI_GPON_CTR_DS_BWMAP_OVERFLOW] == 11U, "BWmap overflow: high half");
	CHECK(c.total[ODI_GPON_CTR_DS_BWMAP_INVALID_0] == 19U, "BWmap invalid 0: low half");
	CHECK(c.total[ODI_GPON_CTR_DS_BWMAP_INVALID_1] == 17U, "BWmap invalid 1: high half");
	CHECK(c.total[ODI_GPON_CTR_DS_SN_REQUESTS] == 29U, "SN requests: low half");
	CHECK(c.total[ODI_GPON_CTR_DS_RANGING_REQUESTS] == 23U, "ranging requests: high half");
	CHECK(c.total[ODI_GPON_CTR_DS_GEM_LEN_MISMATCH] == 37U, "GEM length mismatch: low half");
	CHECK(c.total[ODI_GPON_CTR_DS_GEM_PORT_MISMATCH] == 31U, "GEM port mismatch: high half");
	CHECK(c.total[ODI_GPON_CTR_DS_PLEND_CORRECTED] == 0x5678U, "PLend corrected: bits 15:0");
	CHECK(c.total[ODI_GPON_CTR_DS_PLEND_UNCORRECTABLE] == 0x34U, "PLend uncorrectable: 23:16");
	CHECK(c.total[ODI_GPON_CTR_DS_BLEN_TOO_LONG] == 0x12U, "Blen too long: 31:24");
	CHECK(c.total[ODI_GPON_CTR_US_BURSTS] == 8000U, "bursts: low half");
	CHECK(c.total[ODI_GPON_CTR_US_PLOAM] == 40U, "PLOAMu: high half");
	CHECK(c.total[ODI_GPON_CTR_US_DBRU] == 300U, "DBRu: low half");
	CHECK(c.total[ODI_GPON_CTR_US_GEM_FRAMES] == 2000U, "GEM frames: high half");
	CHECK(c.total[ODI_GPON_CTR_US_PLOAM_CPU_NORMAL] == 1U, "CPU normal PLOAMu: low half");
	CHECK(c.total[ODI_GPON_CTR_US_PLOAM_CPU_URGENT] == 6U, "CPU urgent PLOAMu: high half");
	CHECK(c.total[ODI_GPON_CTR_US_PLOAM_NO_MESSAGE] == 7900U, "no-message PLOAMu: low half");
	CHECK(c.total[ODI_GPON_CTR_US_PLOAM_SN] == 9U, "serial-number PLOAMu: high half");
}

static void test_saturation(void)
{
	start();
	DSF(ODI_GPON_DSF_GEM_IDLE_OFF) = 0xffffffffU;
	usf[1] = 0xffffU << 16;			/* GEM frames full, DBRu 0 */
	DSF(ODI_GPON_DSF_PLEND_CORR_OFF) = 0xffU << 24;	/* the 8-bit field full */
	odi_gpon_ctr_sample(&c, 2000U, O5);
	CHECK(c.saturated[ODI_GPON_CTR_DS_GEM_IDLE] == 1, "a full 32-bit counter is saturated");
	CHECK(c.total[ODI_GPON_CTR_DS_GEM_IDLE] == 0xffffffffULL, "and still adds what it read");
	CHECK(c.saturated[ODI_GPON_CTR_US_GEM_FRAMES] == 1, "a full 16-bit field is saturated");
	CHECK(c.saturated[ODI_GPON_CTR_US_DBRU] == 0, "its neighbour is not");
	CHECK(c.saturated[ODI_GPON_CTR_DS_BLEN_TOO_LONG] == 1, "a full 8-bit field is saturated");
	CHECK(c.saturated[ODI_GPON_CTR_DS_PLEND_UNCORRECTABLE] == 0, "its neighbour is not");
}

static void test_rei(void)
{
	start();
	DSF(ODI_GPON_DSF_BIP_ERR_BLOCKS_OFF) = 40U;
	odi_gpon_ctr_sample(&c, 2000U, O4);
	CHECK(odi_gpon_ctr_rei_take(&c) == 0, "BIP errors outside O5 do not go into an REI");
	CHECK(c.total[ODI_GPON_CTR_DS_BIP_ERR_BLOCKS] == 40U, "but they are counted");

	DSF(ODI_GPON_DSF_BIP_ERR_BLOCKS_OFF) = 5U;
	odi_gpon_ctr_sample(&c, 3000U, O5);
	DSF(ODI_GPON_DSF_BIP_ERR_BLOCKS_OFF) = 6U;
	odi_gpon_ctr_sample(&c, 4000U, O5);
	CHECK(odi_gpon_ctr_rei_take(&c) == 11U, "the REI carries every O5 sample since the last one");
	CHECK(odi_gpon_ctr_rei_take(&c) == 0, "and the next interval starts empty");
	CHECK(c.total[ODI_GPON_CTR_DS_BIP_ERR_BLOCKS] == 51U, "the total keeps everything");

	c.rei_pending = 0x100000000ULL;
	CHECK(odi_gpon_ctr_rei_take(&c) == 0xffffffffU, "the REI count is clamped to 32 bits");
}

/* n samples one second apart from t, in state st, with bits BIP bit
 * errors in each.
 */
static uint32_t run_secs(uint32_t t, unsigned int n, unsigned int st, uint32_t bits)
{
	while (n--) {
		DSF(ODI_GPON_DSF_BIP_ERR_BITS_OFF) = bits;
		t += 1000U;
		odi_gpon_ctr_sample(&c, t, st);
	}
	return t;
}

/* SF and SD (G.984.3 11.1.2): over 10 s of O5, set at BER >= 10^-x,
 * cleared below 10^-(x+1), kept in between. 10 s at 2.48832 Gbit/s is
 * 24883200000 bits: 10^-9 is 24.9 errors, 10^-10 is 2.5; 10^-6 is
 * 24883.2; 10^-5 is 172960 (BIP-8 shows 2.162 a frame, not the 248832 bits in
 * error).
 */
static void test_signal(void)
{
	uint64_t o5_ms, o6_ms;
	uint32_t t;

	start();					/* t=1000, O5 */
	CHECK(c.signal_exp[0] == 5U && c.signal_exp[1] == 9U, "defaults SF 5, SD 9");
	t = run_secs(1000U, 9, O5, 3U);
	CHECK(!c.signal_on[1], "nothing decided before 10 s");
	t = run_secs(t, 1, O5, 3U);			/* 30 errors in 10 s */
	CHECK(c.signal_on[1] && !c.signal_on[0], "30 errors in 10 s: SD (>= 25), not SF");
	CHECK(c.signal_events[1] == 1U, "one SD event");
	CHECK(c.signal_last_bits == 30U && c.signal_last_ms == 10000U, "the window is recorded");

	t = run_secs(t, 10, O5, 1U);			/* 10: between 3 and 25 */
	CHECK(c.signal_on[1], "10 errors: kept (hysteresis)");
	t = run_secs(t, 10, O5, 0U);
	CHECK(!c.signal_on[1], "0 errors (< 3): SD cleared");

	/* The two edges of SD, in one sample of the ten. */
	(void)run_secs(t, 1, O5, 24U);
	t = run_secs(t + 1000U, 9, O5, 0U);
	CHECK(!c.signal_on[1], "24 errors are below 10^-9: not SD");
	(void)run_secs(t, 1, O5, 25U);
	t = run_secs(t + 1000U, 9, O5, 0U);
	CHECK(c.signal_on[1], "25 errors: SD");
	(void)run_secs(t, 1, O5, 3U);
	t = run_secs(t + 1000U, 9, O5, 0U);
	CHECK(c.signal_on[1], "3 errors are above 10^-10: SD kept");
	(void)run_secs(t, 1, O5, 2U);
	t = run_secs(t + 1000U, 9, O5, 0U);
	CHECK(!c.signal_on[1], "2 errors are below 10^-10: SD cleared");

	/* The most a BER of 10^-5 shows in BIP-8 is 2.162 a frame, 172960 in
	 * the 80000 frames of 10 s, not the 248832 bits in error. */
	t = run_secs(t, 10, O5, 17295U);
	CHECK(!c.signal_on[0], "172950 errors: below 10^-5, not SF");
	t = run_secs(t, 10, O5, 17296U);
	CHECK(c.signal_on[0], "172960 errors: SF at 10^-5");
	t = run_secs(t, 10, O5, 0U);
	CHECK(!c.signal_on[0] && !c.signal_on[1], "clean again: both cleared");
	c.signal_events[0] = 0U;
	c.signal_events[1] = 2U;

	t = run_secs(t, 10, O5, 30000U);		/* 300000 >= 172960 */
	CHECK(c.signal_on[0] && c.signal_on[1], "300000 errors: SF and SD");
	t = run_secs(t, 10, O5, 3000U);			/* 30000: >= 24883, < 248832 */
	CHECK(c.signal_on[0] && c.signal_on[1], "30000: SF kept, SD kept");
	t = run_secs(t, 10, O5, 2000U);			/* 20000 < 24883 */
	CHECK(!c.signal_on[0] && c.signal_on[1], "20000: SF cleared, SD kept");
	CHECK(c.signal_events[0] == 1U && c.signal_events[1] == 3U, "events counted per set");

	/* Leaving O5: both clear, and the window restarts. */
	t = run_secs(t, 1, ODI_GPON_STATE_O6, 5000U);
	CHECK(!c.signal_on[0] && !c.signal_on[1] && c.signal_ms == 0U, "outside O5: cleared");
	t = run_secs(t, 1, O5, 5000U);			/* entering O5: not counted */
	t = run_secs(t, 9, O5, 0U);
	CHECK(!c.signal_on[1] && c.signal_ms == 9000U, "the sample entering O5 starts the window");

	/* O5 left and entered again between two samples: the same. */
	t = run_secs(t, 1, O5, 30U);
	t = run_secs(t, 5, O5, 30U);
	CHECK(c.signal_on[1] && c.signal_ms == 5000U, "SD on, half a window counted");
	o5_ms = c.state_ms[O5];
	o6_ms = c.state_ms[ODI_GPON_STATE_O6];
	odi_gpon_ctr_note_transition(&c, O5, ODI_GPON_STATE_O6);
	odi_gpon_ctr_note_transition(&c, ODI_GPON_STATE_O6, O5);
	t = run_secs(t, 1, O5, 5000U);
	CHECK(!c.signal_on[1] && c.signal_ms == 0U && c.signal_bits == 0U,
	      "a short loss of O5: SD cleared, the window and its errors dropped");
	CHECK(c.state_ms[ODI_GPON_STATE_O6] == o6_ms && c.state_ms[O5] == o5_ms + 1000U,
	      "and its second is still the time of O5, not of O6");
	t = run_secs(t, 9, O5, 0U);

	/* The OLT's thresholds (cmd 11), G.988 ranges. */
	CHECK(odi_gpon_ctr_signal_threshold_set(&c, 0, 3) == 0 && c.signal_exp[0] == 3U, "SF 3 accepted");
	/* 10^-3 and 10^-4: 3.9 a frame sets, below 2.162 clears. */
	t = run_secs(t, 1, O5, 0U);			/* the window started above */
	CHECK(c.signal_ms == 0U, "a new window starts");
	for (unsigned int exp = 3U; exp <= 4U; exp++) {
		(void)odi_gpon_ctr_signal_threshold_set(&c, 0, exp);
		t = run_secs(t, 10, O5, 31199U);
		CHECK(!c.signal_on[0], "311990 errors: below 3.9 a frame, not SF");
		t = run_secs(t, 10, O5, 31200U);
		CHECK(c.signal_on[0], "312000 errors: SF at 10^-3 and 10^-4");
		t = run_secs(t, 10, O5, 17296U);
		CHECK(c.signal_on[0], "172960 errors: kept");
		t = run_secs(t, 10, O5, 17295U);
		CHECK(!c.signal_on[0], "172950 errors: cleared");
	}
	(void)odi_gpon_ctr_signal_threshold_set(&c, 0, 3);
	CHECK(odi_gpon_ctr_signal_threshold_set(&c, 0, 9) != 0 && c.signal_exp[0] == 3U, "SF 9 refused, kept");
	CHECK(odi_gpon_ctr_signal_threshold_set(&c, 1, 10) == 0, "SD 10 accepted");
	CHECK(odi_gpon_ctr_signal_threshold_set(&c, 1, 3) != 0, "SD 3 refused");
	CHECK(odi_gpon_ctr_signal_threshold_set(&c, 2, 5) != 0, "an unknown signal refused");
	(void)run_secs(t, 1, O5, 3U);			/* 3 errors >= 2.5 (10^-10) */
	CHECK(c.signal_on[1], "SD at 10^-10: 3 errors in 10 s raise it");
}

static void test_alarms(void)
{
	start();					/* t=1000, line clear */
	odi_gpon_ctr_sample(&c, 2000U, O5);
	alarm_state = ODI_GPON_DSF_ALARM_STATE_LOS_NOW | ODI_GPON_DSF_ALARM_STATE_LOF_NOW;
	odi_gpon_ctr_sample(&c, 3000U, O5);		/* seen set */
	CHECK(c.alarm_events[0] == 1 && c.alarm_events[1] == 1, "LOS and LOF rise once");
	CHECK(c.alarm_ms[0] == 0, "no time until the next sample");
	odi_gpon_ctr_sample(&c, 4500U, O5);
	odi_gpon_ctr_sample(&c, 5500U, O5);
	CHECK(c.alarm_events[0] == 1, "a held alarm is one event");
	CHECK(c.alarm_ms[0] == 2500U, "the time since it was first seen");
	alarm_state = ODI_GPON_DSF_ALARM_STATE_LOF_NOW;
	odi_gpon_ctr_sample(&c, 6500U, O5);		/* LOS cleared */
	CHECK(c.alarm_ms[0] == 3500U, "the interval it cleared in counts as set");
	odi_gpon_ctr_sample(&c, 7500U, O5);
	CHECK(c.alarm_ms[0] == 3500U, "a clear alarm stops adding");
	CHECK(c.alarm_ms[1] == 4500U, "LOF keeps its own time");
	alarm_state = ODI_GPON_DSF_ALARM_STATE_LOS_NOW;
	odi_gpon_ctr_sample(&c, 8500U, O5);
	CHECK(c.alarm_events[0] == 2, "LOS rising again is a second event");
	CHECK(c.alarm_events[2] == 0 && c.alarm_ms[2] == 0, "LOM never set");

	/* The millisecond clock wraps: only the difference counts. */
	model_reset();
	odi_gpon_ctr_reset(&c);
	alarm_state = ODI_GPON_DSF_ALARM_STATE_LOS_NOW;
	odi_gpon_ctr_sample(&c, 0xfffffc00U, O1);
	CHECK(c.alarm_events[0] == 1, "an alarm set at the first sample is an event");
	odi_gpon_ctr_sample(&c, 0x00000400U, O1);
	CHECK(c.alarm_ms[0] == 0x800U, "a wrapped clock gives the right interval");
}

/* The line check reads DSF_ALARM_STATE every 100 ms and hands each reading
 * to odi_gpon_ctr_note_alarms(); the 1 s sampler reads it too. */
static void test_alarms_from_the_line_poll(void)
{
	unsigned int t;

	start();					/* t=1000, a sampler reading */
	odi_gpon_ctr_note_alarms(&c, 0, 1100U);
	odi_gpon_ctr_note_alarms(&c, ODI_GPON_DSF_ALARM_STATE_LOS_NOW, 1200U);
	odi_gpon_ctr_note_alarms(&c, ODI_GPON_DSF_ALARM_STATE_LOS_NOW, 1300U);
	odi_gpon_ctr_note_alarms(&c, 0, 1400U);
	odi_gpon_ctr_sample(&c, 2000U, O5);		/* the sampler sees it clear */
	CHECK(c.alarm_events[0] == 1, "a 200 ms loss between two samples is one event");
	CHECK(c.alarm_ms[0] == 200U, "and lasts its 200 ms");

	/* Both feeds interleaved over a held loss, reading the same register:
	 * one event, and the time counted once. */
	alarm_state = ODI_GPON_DSF_ALARM_STATE_LOF_NOW;
	odi_gpon_ctr_note_alarms(&c, alarm_state, 2050U);
	for (t = 2150U; t <= 4050U; t += 100U) {
		odi_gpon_ctr_note_alarms(&c, alarm_state, t);
		if (t == 3050U || t == 4050U)
			odi_gpon_ctr_sample(&c, t + 10U, O5);
	}
	CHECK(c.alarm_events[1] == 1, "a held LOF is one event across both feeds");
	CHECK(c.alarm_ms[1] == 2010U, "and its time is counted once (2050 to 4060)");
	alarm_state = 0;

	/* Readings only from the sampler again (line poll stopped): to the
	 * second. */
	start();
	alarm_state = ODI_GPON_DSF_ALARM_STATE_LOM_NOW;
	odi_gpon_ctr_sample(&c, 2000U, O1);
	odi_gpon_ctr_sample(&c, 3000U, O1);
	CHECK(c.alarm_events[2] == 1 && c.alarm_ms[2] == 1000U, "the sampler alone still counts");
}

static void test_states(void)
{
	start();					/* t=1000 in O5 */
	odi_gpon_ctr_sample(&c, 3000U, O5);		/* 2 s of O5 */
	odi_gpon_ctr_note_transition(&c, O5, O1);
	odi_gpon_ctr_note_transition(&c, O1, O2);
	odi_gpon_ctr_sample(&c, 4000U, O2);		/* 1 s more, counted as O5 */
	odi_gpon_ctr_sample(&c, 9000U, O2);		/* 5 s of O2 */
	odi_gpon_ctr_note_transition(&c, O2, O3);
	odi_gpon_ctr_note_transition(&c, O3, O2);
	odi_gpon_ctr_note_transition(&c, O2, O3);
	CHECK(c.state_ms[O5] == 3000U, "time in O5, to the sample that saw it leave");
	CHECK(c.state_ms[O2] == 5000U, "time in O2");
	CHECK(c.transitions[O5][O1] == 1 && c.transitions[O1][O2] == 1, "one of each");
	CHECK(c.transitions[O2][O3] == 2 && c.transitions[O3][O2] == 1, "a flap counts each way");
	odi_gpon_ctr_note_transition(&c, 9, 1);
	odi_gpon_ctr_note_transition(&c, 1, ODI_GPON_CTR_STATES);
	CHECK(c.transitions[O2][O3] == 2 && c.transitions[O1][O2] == 1,
	      "an out-of-range state changes nothing");
}

/* ---- the /proc lines --------------------------------------------------- */

static char out[8192];
static size_t outn;

static void put(void *ctx, const char *line)
{
	size_t n = strlen(line);

	(void)ctx;
	if (outn + n >= sizeof(out)) {
		fprintf(stderr, "FAIL: /proc output overflow\n");
		failures++;
		return;
	}
	memcpy(out + outn, line, n);
	outn += n;
	out[outn] = 0;
}

static void test_show_before_first_sample(void)
{
	odi_gpon_ctr_reset(&c);
	outn = 0;
	out[0] = 0;
	odi_gpon_ctr_show_status(&c, put, NULL);
	CHECK(!strstr(out, "alarm_now ") && !strstr(out, "fec_now ") &&
	      !strstr(out, "ds_superframe "),
	      "no live bits before the first sample");
	CHECK(strstr(out, "alarm_events los 0\n") != NULL, "the alarm events are there, at 0");
	outn = 0;
	out[0] = 0;
	odi_gpon_ctr_show_counters(&c, put, NULL);
	CHECK(strncmp(out, "ctr_samples 0\n", 14) == 0, "the sample count leads");
	CHECK(strstr(out, "ctr ds_bip_err_blocks 0\n") != NULL, "the totals are there, at 0");
	CHECK(!strstr(out, "ctr_ds_superframe ") && !strstr(out, "ctr_fec_now "),
	      "no frame count or FEC bit in counters before the first sample");
}

/* Compares out with the golden file at path (UPDATE=1 rewrites it). */
static void compare_golden(const char *path)
{
	FILE *f;
	char want[8192];
	size_t n;

	if (getenv("UPDATE")) {
		f = fopen(path, "w");
		if (!f || fwrite(out, 1, outn, f) != outn) {
			fprintf(stderr, "FAIL: cannot write %s\n", path);
			failures++;
		}
		if (f)
			fclose(f);
		return;
	}
	f = fopen(path, "r");
	if (!f) {
		fprintf(stderr, "FAIL: cannot read %s\n", path);
		failures++;
		return;
	}
	n = fread(want, 1, sizeof(want) - 1, f);
	fclose(f);
	want[n] = 0;
	if (n != outn || memcmp(want, out, n) != 0) {
		fprintf(stderr, "FAIL: /proc lines differ from %s; got:\n%s", path, out);
		failures++;
	}
}

/* A scenario with a value in every kind of line, compared with the golden
 * files metricsd's own test takes as its input. dir holds both.
 */
static void test_show_golden(const char *dir)
{
	unsigned int i;
	char path[512];

	start();
	for (i = 0; i < 10; i++) {
		DSF(ODI_GPON_DSF_FEC_CORR_BITS_OFF) = 256000U;
		DSF(ODI_GPON_DSF_FEC_CORR_BYTES_OFF) = 250000U;
		DSF(ODI_GPON_DSF_FEC_CORR_CW_OFF) = 253000U;
		DSF(ODI_GPON_DSF_FEC_UNCORR_CW_OFF) = i == 3 ? 2U : 0U;
		DSF(ODI_GPON_DSF_BIP_ERR_BLOCKS_OFF) = i == 3 ? 4U : 0U;
		DSF(ODI_GPON_DSF_BIP_ERR_BITS_OFF) = i == 3 ? 9U : 0U;
		DSF(ODI_GPON_DSF_PLOAM_OK_OFF) = 8000U;
		DSF(ODI_GPON_DSF_BWMAP_OK_OFF) = 2070U;
		DSF(ODI_GPON_DSF_GEM_IDLE_OFF) = i == 0 ? 0xffffffffU : 61000000U;
		DSF(ODI_GPON_DSF_GEM_NON_IDLE_OFF) = 12000U;
		DSF(ODI_GPON_DSF_GEM_HEC_CORR_OFF) = i == 3 ? 1U : 0U;
		DSF(ODI_GPON_DSF_PLEND_CORR_OFF) = i == 3 ? 3U : 0U;
		ds_gem[0] = 10U;
		ds_gem[1] = 11000U;
		ds_gem[2] = 10U;
		ds_gem[6] = 2U;
		usf[0] = (2U << 16) | 7998U;
		usf[1] = (900U << 16) | 0U;
		usf[2] = (1U << 16) | 0U;
		usf[3] = (0U << 16) | 1U;
		usf[4] = 1100000U;
		alarm_state = ODI_GPON_DSF_ALARM_STATE_FEC_NOW |
			      (i == 4 || i == 5 ? ODI_GPON_DSF_ALARM_STATE_LOS_NOW : 0U);
		us_state = ODI_GPON_USF_STATE_FEC_ON;
		superframe = 0x12345678U + i * 8000U;
		odi_gpon_ctr_sample(&c, 2000U + i * 1000U, i < 2 ? O4 : O5);
		if (i == 1)
			odi_gpon_ctr_note_transition(&c, O4, O5);
	}
	odi_gpon_ctr_note_transition(&c, O1, O2);
	odi_gpon_ctr_note_transition(&c, O2, O3);
	odi_gpon_ctr_note_transition(&c, O3, O4);

	outn = 0;
	out[0] = 0;
	odi_gpon_ctr_show_status(&c, put, NULL);
	snprintf(path, sizeof(path), "%s/odi_gpon_ctr_status.txt", dir);
	compare_golden(path);

	outn = 0;
	out[0] = 0;
	odi_gpon_ctr_show_counters(&c, put, NULL);
	snprintf(path, sizeof(path), "%s/odi_gpon_ctr_counters.txt", dir);
	compare_golden(path);
}

/* ds_fec_total_cw: 153 code words for every frame the superframe counter
 * advanced between two samples that both saw FEC on and the line locked
 * (G.984.3 13.2.1). 1 s of frames is 8000, so 1 224 000 code words.
 */
static void test_fec_total_cw(void)
{
	const uint32_t fec = ODI_GPON_DSF_ALARM_STATE_FEC_NOW;

	start();	/* the baseline sample: superframe 0, no alarms */
	CHECK(c.ds_fec_total_cw == 0, "nothing before a second sample");

	/* FEC off: the frames are not counted. */
	alarm_state = 0;
	superframe = 8000U;
	odi_gpon_ctr_sample(&c, 2000U, O5);
	CHECK(c.ds_fec_total_cw == 0, "FEC off: not counted");

	/* FEC just came on: the step is not counted (it began with FEC off),
	 * the next whole second is. */
	alarm_state = fec;
	superframe = 16000U;
	odi_gpon_ctr_sample(&c, 3000U, O5);
	CHECK(c.ds_fec_total_cw == 0, "first sample with FEC on: not counted");
	superframe = 24000U;
	odi_gpon_ctr_sample(&c, 4000U, O5);
	CHECK(c.ds_fec_total_cw == 8000ULL * 153U, "one second of frames = 1224000 code words");

	/* LOS or LOF in the sample: nothing, and the one after is not counted
	 * either (its start was not locked). */
	alarm_state = fec | ODI_GPON_DSF_ALARM_STATE_LOS_NOW;
	superframe = 32000U;
	odi_gpon_ctr_sample(&c, 5000U, O5);
	alarm_state = fec;
	superframe = 40000U;
	odi_gpon_ctr_sample(&c, 6000U, O5);
	alarm_state = fec | ODI_GPON_DSF_ALARM_STATE_LOF_NOW;
	superframe = 48000U;
	odi_gpon_ctr_sample(&c, 7000U, O5);
	CHECK(c.ds_fec_total_cw == 8000ULL * 153U, "LOS/LOF: not counted");

	/* A re-lock: the counter jumps by more than the time allows. */
	alarm_state = fec;
	superframe = 48000U + 1000000U;
	odi_gpon_ctr_sample(&c, 8000U, O5);
	superframe += 8000U;
	odi_gpon_ctr_sample(&c, 9000U, O5);
	CHECK(c.ds_fec_total_cw == 2ULL * 8000U * 153U, "a jump beyond the interval is skipped");

	/* The 30-bit counter wrapping is a normal advance. */
	superframe = 0x3fffffffU - 3999U;
	odi_gpon_ctr_sample(&c, 10000U, O5);	/* a jump back: skipped */
	superframe = (superframe + 8000U) & 0x3fffffffU;
	odi_gpon_ctr_sample(&c, 11000U, O5);
	CHECK(c.ds_fec_total_cw == 3ULL * 8000U * 153U, "wrap of the 30-bit counter");

	/* A sample that is later than expected counts the frames it spans. */
	superframe = (superframe + 16000U) & 0x3fffffffU;
	odi_gpon_ctr_sample(&c, 13000U, O5);
	CHECK(c.ds_fec_total_cw == 5ULL * 8000U * 153U, "a 2 s sample counts 16000 frames");
}

/* A MAC that is not clocked answers every register with 0xca0eca0f:
 * the sample reads nothing and adds nothing.
 */
static void test_dark_mac_adds_nothing(void)
{
	unsigned int i;

	start();
	alarm_state = ODI_GPON_NO_RESPONSE;
	DSF(ODI_GPON_DSF_BIP_ERR_BLOCKS_OFF) = ODI_GPON_NO_RESPONSE;
	odi_gpon_ctr_sample(&c, 2000U, O5);
	for (i = 0; i < ODI_GPON_CTR_COUNT; i++)
		CHECK(c.total[i] == 0, "a dark MAC adds nothing to any total");
	CHECK(c.samples == 1, "a dark sample is not counted");
	CHECK(c.alarm_events[0] == 0 && c.alarm_events[1] == 0, "a dark MAC is not a LOS or LOF event");
}

/* ---- the O5 without grants -------------------------------------------- */

#define GRANTED		2000U	/* allocations accepted in a second */

static uint32_t gr_now;

static void gr_start(void)
{
	start();
	gr_now = 1000U;
}

/* One tick of the 1 s timer of odi_gpon.c: the sample, then the question. */
static int gr_tick(unsigned int state, uint32_t alarms, uint32_t grants)
{
	gr_now += 1000U;
	alarm_state = alarms;
	DSF(ODI_GPON_DSF_BWMAP_OK_OFF) = grants;
	odi_gpon_ctr_sample(&c, gr_now, state);
	return odi_gpon_ctr_grants_lost(&c);
}

/* Seconds in O5 without a grant until the ONU is given up, 0 for not within
 * max.
 */
static unsigned int gr_seconds_to_loss(unsigned int max)
{
	unsigned int s;

	for (s = 1; s <= max; s++)
		if (gr_tick(O5, 0U, 0U))
			return s;
	return 0;
}

/* Given up, ranged again, and the first sample of the new O5, which still
 * holds the grants of the ranging.
 */
static void gr_rerange(void)
{
	odi_gpon_ctr_note_transition(&c, O5, O2);
	(void)gr_tick(O2, 0U, 0U);
	odi_gpon_ctr_note_transition(&c, O4, O5);
	CHECK(gr_tick(O5, 0U, 3U) == 0, "the first sample in O5 does not give the ONU up");
}

static void test_no_grants_wait_doubles(void)
{
	static const unsigned int want[] = { 30, 60, 120, 240, 480, 960, 960, 960 };
	unsigned int i, s;
	char what[80];

	gr_start();
	for (i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
		s = gr_seconds_to_loss(2000U);
		snprintf(what, sizeof(what), "loss %u after %u s, not %u", i + 1U, want[i], s);
		CHECK(s == want[i], what);
		CHECK(gr_tick(O5, 0U, 0U) == 0, "one answer per wait");
		gr_rerange();
	}

	/* A few seconds of grants after each ranging leave the wait long. */
	for (i = 0; i < 20U; i++)
		(void)gr_tick(O5, 0U, GRANTED);
	CHECK(gr_seconds_to_loss(2000U) == 960U, "20 s of grants do not shorten the wait");
	gr_rerange();

	/* A line that is served again does. */
	for (i = 0; i < 29U; i++)
		(void)gr_tick(O5, 0U, GRANTED);
	CHECK(gr_seconds_to_loss(2000U) == 960U, "29 s of grants do not either");
	gr_rerange();
	for (i = 0; i < 30U; i++)
		(void)gr_tick(O5, 0U, GRANTED);
	CHECK(gr_seconds_to_loss(2000U) == 30U, "30 s of grants bring the first wait back");

	/* Not two half-served ones: the 30 s of grants are of one stay. */
	gr_rerange();
	for (i = 0; i < 20U; i++)
		(void)gr_tick(O5, 0U, GRANTED);
	CHECK(gr_seconds_to_loss(2000U) == 60U, "20 s of grants, first stay");
	gr_rerange();
	for (i = 0; i < 20U; i++)
		(void)gr_tick(O5, 0U, GRANTED);
	CHECK(gr_seconds_to_loss(2000U) == 120U, "20 s and 20 s in two stays are not 30 s in one");
}

static void test_one_grant_restarts_the_wait(void)
{
	unsigned int i;

	gr_start();
	for (i = 0; i < 600U; i++)
		CHECK(gr_tick(O5, 0U, i % 29U == 28U ? 1U : 0U) == 0,
		      "one allocation in 29 s keeps O5");

	/* Taken by the sample of the REI timer: the 1 s one then reads 0. */
	gr_start();
	for (i = 0; i < 600U; i++) {
		if (i % 10U == 9U) {
			DSF(ODI_GPON_DSF_BWMAP_OK_OFF) = GRANTED;
			odi_gpon_ctr_sample(&c, gr_now + 400U, O5);
		}
		CHECK(gr_tick(O5, 0U, 0U) == 0, "a grant read by the other sample counts");
	}

	/* A full counter is a grant, not a missing one. */
	gr_start();
	for (i = 0; i < 100U; i++)
		CHECK(gr_tick(O5, 0U, 0xffffffffU) == 0, "all ones is not zero");
}

static void test_no_grants_only_counts_a_working_o5(void)
{
	static const unsigned int other[] = { O1, O2, O3, O4, ODI_GPON_STATE_O6, ODI_GPON_STATE_O7 };
	unsigned int i, k;

	for (k = 0; k < sizeof(other) / sizeof(other[0]); k++) {
		gr_start();
		for (i = 0; i < 2000U; i++)
			CHECK(gr_tick(other[k], 0U, 0U) == 0, "outside O5 nothing is given up");
	}

	gr_start();
	for (i = 0; i < 100U; i++)
		CHECK(gr_tick(O5, ODI_GPON_DSF_ALARM_STATE_LOS_NOW, 0U) == 0, "not with LOS");
	for (i = 0; i < 100U; i++)
		CHECK(gr_tick(O5, ODI_GPON_DSF_ALARM_STATE_LOF_NOW, 0U) == 0, "not with LOF");
	CHECK(gr_seconds_to_loss(100U) == 30U, "the whole wait after the alarm");

	/* An hour of a MAC that does not answer adds one period at most. */
	gr_start();
	for (i = 0; i < 10U; i++)
		(void)gr_tick(O5, 0U, 0U);
	for (i = 0; i < 3600U; i++)
		CHECK(gr_tick(O5, ODI_GPON_NO_RESPONSE, 0U) == 0, "not while the MAC is silent");
	CHECK(gr_seconds_to_loss(100U) == 20U, "the silent time is not in the wait");

	/* O5 left and entered again between two samples. */
	gr_start();
	for (i = 0; i < 25U; i++)
		(void)gr_tick(O5, 0U, 0U);
	odi_gpon_ctr_note_transition(&c, O5, ODI_GPON_STATE_O6);
	odi_gpon_ctr_note_transition(&c, ODI_GPON_STATE_O6, O5);
	CHECK(gr_seconds_to_loss(100U) == 31U, "a new O5 gets the whole wait, its first sample not in it");

	/* The sample that finds O5 also covers the time before it. */
	gr_start();
	(void)gr_tick(O4, 0U, 0U);
	odi_gpon_ctr_note_transition(&c, O4, O5);
	CHECK(gr_seconds_to_loss(100U) == 31U, "the first sample in O5 adds no time");
}

/* The test hook: a served line looks like one without grants until the next
 * transition; the counter total keeps counting.
 */
static void test_no_grants_sim(void)
{
	unsigned int i;

	gr_start();
	for (i = 0; i < 40U; i++)
		(void)gr_tick(O5, 0U, GRANTED);
	c.no_grant_sim = 1;
	for (i = 1; i < 30U; i++)
		CHECK(gr_tick(O5, 0U, GRANTED) == 0, "sim: the wait runs");
	CHECK(gr_tick(O5, 0U, GRANTED) == 1, "sim: given up after 30 s");
	CHECK(c.total[ODI_GPON_CTR_DS_BWMAP_ACCEPTED] == 70ULL * GRANTED, "sim: the total is real");
	odi_gpon_ctr_note_transition(&c, O5, O2);
	CHECK(c.no_grant_sim == 0, "the transition ends the hook");
}

int main(int argc, char **argv)
{
	test_table();
	test_baseline_clears_only();
	test_accumulate_and_clear_on_read();
	test_past_32_bits();
	test_one_read_per_register();
	test_packed_fields();
	test_saturation();
	test_rei();
	test_signal();
	test_alarms();
	test_alarms_from_the_line_poll();
	test_states();
	test_fec_total_cw();
	test_dark_mac_adds_nothing();
	test_no_grants_wait_doubles();
	test_one_grant_restarts_the_wait();
	test_no_grants_only_counts_a_working_o5();
	test_no_grants_sim();
	test_show_before_first_sample();
	test_show_golden(argc > 1 ? argv[1] : "test/fixtures");

	if (failures) {
		fprintf(stderr, "odi_gpon_ctr_test: %d failure(s)\n", failures);
		return 1;
	}
	printf("odi_gpon_ctr_test: ok\n");
	return 0;
}

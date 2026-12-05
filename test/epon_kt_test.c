/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_kt_test.c -- the KT extended OAM of oamd (src/epon/oui/kt.c), on the
 * host.
 *
 * What it is held against first is what there is of real exchanges: every
 * request of the KT table of epon_pairs.c, the two entries of the
 * stock firmware and the ones from a KT line, is asked of kt.c, and the
 * answer must be the table's, a single zero byte at the end apart. The
 * table itself is pinned by checksums.
 *
 * Then what no table can say: every leaf as that ONT answers it, a read
 * back of what was set, the leaves it meets with silence, the status event
 * of a discovery, and the idle-reboot window through a day and more.
 */
#include "oui/kt.h"
#include "epon_pairs.h"
#include "epon_oui_fixture.h"

static const uint8_t OUI_TK[3] = { 0x00, 0x0d, 0xb6 }, OUI_KT[3] = { 0xaa, 0xaa, 0xaa };

static struct kt kt;

static uint32_t ask_kt(const uint8_t *req, uint32_t n)
{
	return ask(kt_pdu, &kt, OUI_KT, req, n);
}

#define KT(...) ask_kt((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

static void fresh(void)
{
	kt_init(&kt);
}

static void fresh_noted(void)
{
	fresh();
	util_note(&kt.u, note_fn, NULL);
	note_n = 0;
}

/* ---- against the table --------------------------------------------------- */

/* Three sets stand in the table without their value, which the line sends
 * and that ONT checks: asked with one it takes. */
static void prepare(const struct pair *e, uint8_t *req, unsigned *rn, const uint8_t *want)
{
	static const uint8_t alarm[] = { 0x01, 0x01 };
	static const uint8_t when[] = { 0x07, 0x14, 0x1a, 0x0c, 0x04, 0x12, 0x3a, 0x09 };
	static const uint8_t storm[] = { 0x04, 0xff, 0x00, 0x03, 0xcc };

	(void)e;
	(void)want;
	fresh();
	if (req[0] == 0x03 && *rn == 4 && req[1] == 0xa7) {
		const uint8_t *v = req[3] == 0x1a ? alarm : req[3] == 0x1c ? when :
				   req[3] == 0x24 ? storm : 0;
		unsigned vn = req[3] == 0x1a ? sizeof alarm : req[3] == 0x1c ? sizeof when :
			      sizeof storm;

		if (v) {
			memcpy(req + *rn, v, vn);
			*rn += vn;
		}
	}
}

static void test_table(void)
{
	struct table_result r;

	table_pins(&pairs_kt, 2, 16, 0x39d7f504u, 0x833186ffu, NULL, 0);
	CHECK(!memcmp(pairs_kt.oui, OUI_KT, 3), "its OUI");
	CHECK(pairs_kt.entry[9].patch == PAIR_OPTICS, "the entry whose answer is not the same for every ONU");

	r = table_ask(&pairs_kt, prepare, ask_kt);
	CHECK(r.asked == 16, "16 gets and sets in the table");
	CHECK(r.same == 14 && r.zero_more == 2 && r.zero_less == 0,
	      "the answers of the table, a zero at the end apart");
}

/* ---- what a table cannot do ------------------------------------------------ */

static int optics_rc;

static int optics_fn(void *ctx, uint8_t v[10])
{
	static const uint8_t ddm[10] = { 0x1e, 0x80, 0x7f, 0x00, 0x0c, 0x00, 0x40, 0x00, 0x01, 0x00 };

	(void)ctx;
	if (optics_rc)
		return optics_rc;
	memcpy(v, ddm, 10);
	return 0;
}

static void test_kt(void)
{
	uint32_t n;

	fresh();
	/* Several leaves in one get. */
	n = KT(0x01, 0xa7, 0x00, 0x15, 0xa7, 0x00, 0x16, 0xa7, 0x00, 0x02);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x15, 0x01, 0x00, 0xa7, 0x00, 0x16, 0x01, 0x01,
		     0xa7, 0x00, 0x02, 0x02, 0x01, 0x05), "three leaves in one get");
	/* A port named first. */
	n = KT(0x01, 0x36, 0x00, 0x01, 0x01, 0x02, 0xa7, 0x00, 0x16);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x16, 0x01, 0x01), "a get behind a port");
	n = KT(0x01, 0x36, 0x00, 0x02, 0x01, 0x02, 0xa7, 0x00, 0x16);
	CHECK(n == 0, "an object that is not a port: no answer");
	/* A leaf this end has no answer for takes the whole request with it. */
	n = KT(0x01, 0xa7, 0x00, 0x15, 0xa7, 0x00, 0x7f);
	CHECK(n == 0, "one unknown leaf and the get is not answered");
	n = KT(0x01, 0xa7, 0x00, 0x21);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x21, 0x01, 0x00), "a leaf the line only sets reads its start value");

	/* What was set is read back. */
	n = KT(0x03, 0xa7, 0x00, 0x02, 0x02, 0x01, 0x08);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x02, 0x80), "set 02");
	n = KT(0x01, 0xa7, 0x00, 0x02);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x02, 0x02, 0x01, 0x08), "get 02 reads it back");
	n = KT(0x03, 0xa7, 0x00, 0x21, 0x01, 0x01);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x21, 0x80), "set 21");
	n = KT(0x01, 0xa7, 0x00, 0x21);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x21, 0x01, 0x01), "get 21 reads it back");
	n = KT(0x03, 0xa7, 0x00, 0x02, 0x05, 1, 2, 3, 4, 5);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x02, 0x80), "a set of another width is acknowledged");
	n = KT(0x01, 0xa7, 0x00, 0x02);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x02, 0x02, 0x01, 0x02), "and its first two bytes taken, as that ONT takes them");
	n = KT(0x03, 0xa7, 0x00, 0x02, 0x02, 0x00, 0x08);
	n = KT(0x01, 0xa7, 0x00, 0x02);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x02, 0x02, 0x01, 0x40), "the limit switched off reads as a limit of 64");

	/* Leaf 24: three numbers a port, set one at a time and for all ports
	 * only, as the OLT of the line does. */
	n = KT(0x03, 0xa7, 0x00, 0x24, 0x04, 0xff, 0x01, 0x00, 0xb8);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x24, 0x80), "set the second number of every port");
	n = KT(0x03, 0xa7, 0x00, 0x24, 0x04, 0x03, 0x02, 0x12, 0x34);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x24, 0x86), "a set for one port is refused");
	n = KT(0x01, 0xa7, 0x00, 0x24, 0x01, 0xff);
	CHECK(n == 3 + 45 && !memcmp(out + 3 + 1, "\xa7\x00\x24\x07\x01\x03\xcc\x00\xb8\x00\xb6", 11) &&
	      !memcmp(out + 3 + 23, "\xa7\x00\x24\x07\x03\x03\xcc\x00\xb8\x00\xb6", 11) &&
	      !memcmp(out + 3 + 34, "\xa7\x00\x24\x07\x04\x03\xcc\x00\xb8\x00\xb6", 11),
	      "the four ports read them back");
	n = KT(0x01, 0xa7, 0x00, 0x24, 0x01, 0x03);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x24, 0x07, 0x03, 0x03, 0xcc, 0x00, 0xb8, 0x00, 0xb6),
	      "one port alone");
	n = KT(0x01, 0xa7, 0x00, 0x24, 0x01, 0x09);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x24, 0x86, 0x09, 0, 0, 0, 0, 0, 0),
	      "a port that is not there: refused, in the eleven bytes of an answer");
	n = KT(0x03, 0xa7, 0x00, 0x24, 0x04, 0xff, 0x07, 0x00, 0x01);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x24, 0x86), "a fourth number is refused");
	n = KT(0x03, 0xa7, 0x00, 0x24, 0x04, 0xff, 0x02, 0x00, 0x03);
	n = KT(0x01, 0xa7, 0x00, 0x24, 0x01, 0x02);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x24, 0x07, 0x02, 0x03, 0xcc, 0x00, 0xb8, 0x00, 0x08),
	      "a rate under 8 is 8");
	kt_reset(NULL, &kt);
	n = KT(0x01, 0xa7, 0x00, 0x24, 0x01, 0x01);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x24, 0x07, 0x01, 0x03, 0xcc, 0x00, 0xb6, 0x00, 0xb6),
	      "after a reset of the link, as it started");

	/* The transceiver values. */
	n = KT(0x01, 0xa7, 0x00, 0x1b);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x1b, 0x0a, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0), "1b with nobody to ask");
	kt_optics(&kt, optics_fn, NULL);
	optics_rc = 0;
	n = KT(0x01, 0xa7, 0x00, 0x1b);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x1b, 0x0a, 0x1e, 0x80, 0x7f, 0x00, 0x0c, 0x00, 0x40, 0x00,
		     0x01, 0x00), "1b: the values read");
	optics_rc = -1;
	n = KT(0x01, 0xa7, 0x00, 0x1b);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x1b, 0x0a, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0), "1b when the read fails");

	/* Sets: the leaves that ONT has a set for, one descriptor. */
	n = KT(0x03, 0xa9, 0x00, 0x02, 0x02, 0x01, 0x0a);
	CHECK(ANS_IS(n, 0x04, 0xa9, 0x00, 0x02, 0x80), "a set of branch a9 is acknowledged (and does nothing)");
	n = KT(0x03, 0xa7, 0x00, 0x16, 0x01, 0x00);
	CHECK(n == 0, "a leaf that has no set is not answered");
	n = KT(0x03, 0xa7, 0x00, 0x7f, 0x01, 0x00);
	CHECK(n == 0, "nor an unknown one");
}

/* What gets no answer: the opcodes that are TK's alone, and the leaves that
 * ONT meets with silence. */
static void test_unanswered(void)
{
	char line[256];
	uint32_t n;

	fresh();
	n = KT(0x00, 0, 0, 0);
	CHECK(n == 0 && kt.u.unanswered == 1, "KT has no information message");
	n = KT(0x06, 0x02, 0x7f, 0xff, 0x00, 0x22);
	CHECK(n == 0 && kt.u.unanswered == 2, "and no multicast request");
	kt.u.fresh = 0;
	n = KT(0x01, 0xa7, 0x00, 0x7f);
	CHECK(n == 0 && kt.u.unanswered == 3 && util_unanswered_line(&kt.u, line, sizeof line) &&
	      !strncmp(line, "kt request not answered: 01 a7 00 7f", 36), "a leaf that ONT does not have: counted, kept and named");
	CHECK(!util_unanswered_line(&kt.u, line, sizeof line), "once");

	/* A request that ONT answers with silence is not answered in part
	 * either: a leaf it has, then one it does not. */
	n = KT(0x01, 0xa7, 0x00, 0x02, 0xa7, 0x00, 0x7f);
	CHECK(n == 0, "a get with an unknown leaf behind a known one: nothing");
	n = KT(0x01, 0xa7, 0x00, 0x02, 0x36, 0x00, 0x02, 0x01, 0x01);
	CHECK(n == 0, "nor with a port selector that ONT does not take");

	/* The link that starts over keeps the record: it is of the line,
	 * not of a registration. */
	kt_reset(NULL, &kt);
	CHECK(kt.u.unanswered == 5 && kt.u.last_len, "a restart keeps what went unanswered");
}

/* ---- through a link: the status event ------------------------------------ */

/* Discovery with an OLT that announces oui, then ticks: how many frames of
 * the KT organisation this end sent of its own accord. */
static unsigned events_with(const uint8_t oui[3], struct oam_link *l, struct oam_org *o)
{
	struct oam_info local;
	unsigned before, own = 0;
	uint32_t t;

	kt_init(&kt);
	kt_org(o, &kt);
	local = link_start(l, o);
	CHECK(kt.cnt.events == 0, "no event before discovery");
	link_discover(l, oui, &local);
	for (t = 250; t < 1000; t += 50) {
		before = hw.sends;
		oam_link_tick(l, t);
		if (hw.sends != before && hw.frame[OAM_OFF_CODE] == OAM_CODE_ORG &&
		    !memcmp(hw.frame + OAM_HDR_LEN, OUI_KT, 3))
			own++;
	}
	return own;
}

static void test_link(void)
{
	static struct oam_link l;
	static struct oam_org o;
	uint8_t f[OAM_MAX_FRAME];
	uint32_t n, t;

	/* An OLT of the kind that ONT talks to: one event, once. */
	CHECK(events_with(OUI_TK, &l, &o) == 1, "one status event after discovery with a TK OLT");
	CHECK(kt.cnt.events == 1, "counted");

	/* What the OLT set goes when the link starts over, and the next
	 * discovery gets its event again. */
	n = olt_org(f, (const uint8_t[]){ 0xaa, 0xaa, 0xaa, 0x03, 0xa7, 0x00, 0x02, 0x02, 0x01, 0x08 }, 10);
	oam_link_rx(&l, f, n, 1300);
	CHECK(kt.limit == 8 && kt.set[0].used, "a set through the link is kept");
	oam_link_restart(&l, 1400);
	CHECK(!kt.event_sent && !kt.set[0].used && kt.limit == 5, "a restart of the link forgets the set and the event");
	{
		struct oam_info olt = { .revision = 1, .pdu_size = 1518, .version = 1,
					.config = OAM_CFG_ACTIVE | OAM_CFG_VARS, .oui = { 0x00, 0x0d, 0xb6 } };
		struct oam_info local = l.disc.local;

		oam_link_los(&l, 0, 1500);
		n = olt_info(f, OAM_F_LOCAL_EVAL, &olt, NULL);
		oam_link_rx(&l, f, n, 1600);
		n = olt_info(f, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, &olt, &local);
		oam_link_rx(&l, f, n, 1700);
		for (t = 1750; t < 2200; t += 50)
			oam_link_tick(&l, t);
		CHECK(kt.cnt.events == 2, "the second discovery gets its own event");
	}

	/* Any other OLT never sees a frame of an organisation it did not name. */
	CHECK(events_with((const uint8_t[]){ 0x11, 0x11, 0x11 }, &l, &o) == 0 &&
	      kt.cnt.events == 0, "no event to an OLT that is not a TK one");
}

static void test_org(void)
{
	struct oam_org o;

	kt_org(&o, &kt);
	CHECK(!memcmp(o.oui, OUI_KT, 3) && !strcmp(o.name, "kt") && o.pdu == kt_pdu &&
	      o.reset == kt_reset && o.tick == kt_tick && o.priv == &kt && !o.info, "the KT extension");
}

/* ---- every leaf, as that ONT answers it ------------------------------------ */

static void test_stats(void)
{
	uint32_t n;

	fresh();
	util_hw(&kt.u, stats_fn, link_fn, NULL);
	/* Leaf 1d: fifteen numbers of a port. */
	n = KT(0x01, 0xa7, 0x00, 0x1d, 0x01, 0x01);
	CHECK(n == 3 + 1 + 4 + 123 && out[3 + 4] == 0x7b && out[3 + 5] == 0x01 && out[3 + 6] == 0x7f &&
	      out[3 + 7] == 0xff && out[3 + 15] == 123 && out[3 + 31] == 100 && out[3 + 39] == 20 &&
	      out[3 + 47] == 3 && out[3 + 55] == 0 && out[3 + 127] == 9,
	      "1d: the port, 7f ff, and fifteen counters of eight bytes");
	n = KT(0x01, 0xa7, 0x00, 0x1d, 0x01, 0x07);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x1d, 0x86), "1d of a port there is none of: 86");
}

/* 300 days, 7 hours, 8 minutes and 9 seconds. */
static uint32_t uptime_fn(void *ctx)
{
	(void)ctx;
	return 300u * 86400u + 7u * 3600u + 8u * 60u + 9u;
}

static void test_spec(void)
{
	char line[UTIL_LINE_MAX];
	uint32_t n;

	fresh_noted();
	/* Gets of a fresh link. */
	n = KT(0x01, 0xa7, 0x00, 0x01);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x01, 0x01, 0x00), "01: no limit");
	n = KT(0x01, 0xa7, 0x00, 0x03, 0xa7, 0x00, 0x04, 0xa7, 0x00, 0x12, 0xa7, 0x00, 0x13);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x03, 0x01, 0x00, 0xa7, 0x00, 0x04, 0x06, 0, 0, 0, 0, 0, 0,
		     0xa7, 0x00, 0x12, 0x01, 0x00, 0xa7, 0x00, 0x13, 0x03, 0x01, 0x02, 0x58),
	      "03, 04, 12 and 13 as that ONT starts: loop detection on, 2 s, the low byte of 600");
	n = KT(0x01, 0xa7, 0x00, 0x05);
	CHECK(n == 3 + 1 + 4 + 130 && out[3 + 4] == 0x82, "05: a width of 82 and 130 bytes");
	n = KT(0x01, 0xa7, 0x00, 0x14);
	CHECK(n == 3 + 1 + 4 + 122 && out[3 + 4] == 0x2a, "14: a width of 2a in front of 122 bytes");
	n = KT(0x01, 0xa7, 0x00, 0x11);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x11, 0x86), "11 without a port in front: 86");
	n = KT(0x01, 0x36, 0x00, 0x01, 0x01, 0x02, 0xa7, 0x00, 0x11);
	CHECK(n == 3 + 1 + 5 + 4 + 122 && !memcmp(out + 3 + 1, "\x36\x00\x01\x01\x02\xa7\x00\x11\x5a", 9),
	      "11 behind a port: the port again, and the block");
	n = KT(0x01, 0x36, 0x00, 0x01, 0x01, 0xff, 0xa7, 0x00, 0x11);
	CHECK(n == 3 + 1 + 4 * 131 && out[3 + 1 + 3 * 131 + 4] == 0x04, "11 behind every port: four of them");
	n = KT(0x01, 0xa7, 0x00, 0x17, 0xa7, 0x00, 0x19, 0xa7, 0x00, 0x1a, 0xa7, 0x00, 0x26);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x17, 0x01, 0xff, 0xa7, 0x00, 0x19, 0x80, 0xa7, 0x00, 0x1a, 0x01, 0x02,
		     0xa7, 0x00, 0x26, 0x07, 0x01, 0, 0, 0, 0, 0, 0), "17, 19, 1a and 26 as that ONT starts");
	n = KT(0x01, 0xa7, 0x00, 0x22, 0x01, 0xff);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x22, 0x80), "22: no learned address is told");
	n = KT(0x01, 0xa7, 0x00, 0x22, 0x01, 0x08);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x22, 0x86), "22 of a port there is none of: 86");
	n = KT(0x01, 0xa7, 0x00, 0x23, 0x01, 0x01);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x1d, 0x86), "23 is answered under the number of 1d");
	n = KT(0x01, 0xa7, 0x00, 0x27, 0x01, 0xff);
	CHECK(n == 3 + 1 + 4 * 9 + 4 && !memcmp(out + 3 + 1, "\xa7\x00\x27\x05\x01\x00\x00\x00\x00", 9) &&
	      !memcmp(out + 3 + 37, "\xa7\x00\x27\x80", 4), "27 of every port: four, and 80 behind them");
	n = KT(0x01, 0xa7, 0x00, 0x29, 0x01, 0x03);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x29, 0x02, 0x03, 0x01), "29 of a port: counted");
	n = KT(0x01, 0xa7, 0x00, 0x28);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x28, 0x86), "28: 86");
	n = KT(0x01, 0xa7, 0x00, 0x2b);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x2b, 0x0e, 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
	      "2b of a fresh link: the window unset, mode ffff");

	/* Sets: kept for the get, told in a line, refused where that ONT refuses. */
	n = KT(0x03, 0xa7, 0x00, 0x01, 0x04, 0x01, 0x01, 0x86, 0xa0);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x01, 0x80) && noted("KT a7/0001 downstream rate limit of user port 1: kbit/s 100000"),
	      "01 set");
	n = KT(0x01, 0xa7, 0x00, 0x01);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x01, 0x04, 0x01, 0x01, 0x86, 0xa0), "and read");
	n = KT(0x03, 0xa7, 0x00, 0x01, 0x04, 0x01, 0x0f, 0x42, 0x41);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x01, 0x86), "a rate over a million: 86");
	n = KT(0x03, 0xa7, 0x00, 0x02, 0x02, 0x01, 0x08);
	CHECK(noted("KT a7/0002 address learning limit: addresses 8"), "02 in words");
	n = KT(0x03, 0xa7, 0x00, 0x13, 0x03, 0x01, 0x05, 0x1e);
	n = KT(0x01, 0xa7, 0x00, 0x13);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x13, 0x03, 0x01, 0x05, 0x1e) && noted("loop detection: on interval s 5 block time s 30"),
	      "13 set and read");
	n = KT(0x03, 0xa7, 0x00, 0x13, 0x03, 0x00, 0x05, 0x1e);
	n = KT(0x01, 0xa7, 0x00, 0x13);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x13, 0x01, 0x00), "13 off reads one byte");
	n = KT(0x03, 0xa7, 0x00, 0x15, 0x0d, 0x02, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x11, 0x22, 0x33, 0x44, 0x66);
	n = KT(0x01, 0xa7, 0x00, 0x15);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x15, 0x0d, 0x02, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x11, 0x22, 0x33, 0x44, 0x66) &&
	      noted("static addresses: count 2 00:11:22:33:44:55 00:11:22:33:44:66"), "15: two static addresses set and read");
	n = KT(0x03, 0xa7, 0x00, 0x15, 0x01, 0x00);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x15, 0x00) && noted("static addresses: all removed"),
	      "15 with one byte clears them, and that ONT writes no code");
	n = KT(0x03, 0xa7, 0x00, 0x18, 0x01, 0x02);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x18, 0x86), "18 takes 0 or 1");
	n = KT(0x03, 0xa7, 0x00, 0x18, 0x01, 0x00);
	n = KT(0x01, 0xa7, 0x00, 0x18);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x18, 0x01, 0x00) && noted("DHCP option handling: off"), "18 set and read");
	note_n = 0;
	n = KT(0x03, 0xa7, 0x00, 0x1a, 0x01, 0x01);
	n = KT(0x03, 0xa7, 0x00, 0x1a, 0x01, 0x01);
	CHECK(note_n == 2 && noted("optical power alarm of the OLT for this ONU: raised"), "1a is told every time it comes");
	n = KT(0x01, 0xa7, 0x00, 0x1a);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x1a, 0x01, 0x01), "and read");
	n = KT(0x03, 0xa7, 0x00, 0x1a, 0x01, 0x03);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x1a, 0x86), "1a takes 1 or 2");
	n = KT(0x03, 0xa7, 0x00, 0x1c, 0x07, 0x14, 0x1a, 0x0c, 0x04, 0x12, 0x3a, 0x09);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x1c, 0x80) && noted("KT a7/001c time: 2026-12-04 18:58:09"), "the time, in words");
	n = KT(0x03, 0xa7, 0x00, 0x1c, 0x07, 0x14, 0x1a, 0x0d, 0x04, 0x12, 0x3a, 0x09);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x1c, 0x86), "a thirteenth month: 86");
	n = KT(0x03, 0xa7, 0x00, 0x20, 0x00);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x20, 0x80) && noted("forget the learned addresses"), "20");
	n = KT(0x03, 0xa7, 0x00, 0x20, 0x01, 0x00);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x20, 0x86), "20 with a value: 86");
	n = KT(0x03, 0xa7, 0x00, 0x25, 0x01, 0x00);
	n = KT(0x03, 0xa7, 0x00, 0x24, 0x04, 0xff, 0x00, 0x00, 0x64);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x24, 0x86) && noted("storm limits: off"), "storm limits off: a rate is refused");
	n = KT(0x03, 0xa7, 0x00, 0x25, 0x01, 0x01);
	n = KT(0x03, 0xa7, 0x00, 0x24, 0x04, 0xff, 0x00, 0x00, 0x64);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x24, 0x80) && noted("storm limit, broadcast: kbit/s 100"), "on again: taken");
	n = KT(0x03, 0xa7, 0x00, 0x26, 0x07, 0x01, 0x70, 0x30, 0x5d, 0x0e, 0x74, 0x6a);
	n = KT(0x01, 0xa7, 0x00, 0x26);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x26, 0x07, 0x01, 0x70, 0x30, 0x5d, 0x0e, 0x74, 0x6a) &&
	      noted("address kept on the PON side: 70:30:5d:0e:74:6a on"), "26 set and read");
	n = KT(0x03, 0xa7, 0x00, 0x27, 0x02, 0x02, 0x00);
	n = KT(0x01, 0xa7, 0x00, 0x29, 0x01, 0x02);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x29, 0x02, 0x02, 0x00) && noted("link fault counting of user port 2: off"), "27 set, 29 reads it");
	n = KT(0x03, 0xa7, 0x00, 0x28, 0x01, 0x00);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x28, 0x86), "28: 86");
	/* The idle-reboot window: the upstream and the downstream threshold,
	 * then a start and an end, each number its high byte first. */
	n = KT(0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00, 0x00, 0x04, 0x00, 0x1e);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x2a, 0x80) &&
	      noted("reboot when idle: from 3:00 to 4:30 while under kbit/s up 100 down 50"),
	      "2a, its numbers the high byte first");
	n = KT(0x01, 0xa7, 0x00, 0x2b);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x2b, 0x0e, 0x00, 0x00, 0x00, 0x64, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00, 0x00, 0x04, 0x00, 0x1e),
	      "2b reads what 2a set, and the mode 0 that 2a stands for");
	n = KT(0x03, 0xa7, 0x00, 0x2b, 0x0e, 0x00, 0xc8, 0x01, 0x2c, 0x00, 0x03, 0x00, 0x01, 0x00, 0x05, 0x00, 0x17, 0x00, 0x3b);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x2b, 0x80) &&
	      noted("reboot when idle: from 1:05 to 23:59 while under kbit/s up 200 down 300 mode 3"),
	      "2b, the same with a mode in front of the start");
	n = KT(0x01, 0xa7, 0x00, 0x2b);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x2b, 0x0e, 0x00, 0x03, 0x00, 0xc8, 0x01, 0x2c, 0x00, 0x01, 0x00, 0x05, 0x00, 0x17, 0x00, 0x3b),
	      "2b read back: the mode, the two thresholds as they came, the window");
	n = KT(0x03, 0xa7, 0x00, 0x2b, 0x0e, 0x00, 0x64, 0x00, 0x32, 0x00, 0x04, 0x00, 0x03, 0x00, 0x00, 0x00, 0x04, 0x00, 0x1e);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x2b, 0x86), "2b with a mode over 3: 86");
	n = KT(0x03, 0xa7, 0x00, 0x2b, 0x0e, 0x00, 0x64, 0x00, 0x32, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x04, 0x00, 0x1e);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x2b, 0x86), "a window that ends before it starts: 86");
	n = KT(0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x04, 0x00, 0x1e, 0x00, 0x04, 0x00, 0x1e);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x2a, 0x86), "a window that ends when it starts: 86 too");
	n = KT(0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x18, 0x00, 0x00, 0x00, 0x04, 0x00, 0x1e);
	CHECK(ANS_IS(n, 0x04, 0xa7, 0x00, 0x2a, 0x86), "an hour 24: 86");
	n = KT(0x01, 0xa7, 0x00, 0x2b);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x2b, 0x0e, 0x00, 0x03, 0x00, 0xc8, 0x01, 0x2c, 0x00, 0x01, 0x00, 0x05, 0x00, 0x17, 0x00, 0x3b),
	      "a refused window leaves what was kept");
	/* The uptime: the clock of the request where nothing better is given. */
	n = KT(0x01, 0xa7, 0x00, 0x2c);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x2c, 0x06, 0, 0, 0, 0, 0, 0), "2c of a stick just up: zero uptime");
	{
		uint8_t d[42];

		memset(d, 0, sizeof d);
		memcpy(d, OUI_KT, 3);
		d[3] = 0x01; d[4] = 0xa7; d[5] = 0x00; d[6] = 0x2c;
		memset(out, 0xee, sizeof out);
		n = kt_pdu(NULL, &kt, d, sizeof d, out, 1496, (2 * 86400u + 3 * 3600u + 4 * 60u + 5) * 1000u);
		CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x2c, 0x06, 0x00, 0x00, 0x00, 0x02, 0x03, 0x04),
		      "2c: days in four bytes, then hours, then minutes");
	}
	/* And the seconds since the boot where they are: past the 49 days
	 * after which a clock of milliseconds starts over. */
	kt_uptime(&kt, uptime_fn, NULL);
	n = KT(0x01, 0xa7, 0x00, 0x2c);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x2c, 0x06, 0x00, 0x00, 0x01, 0x2c, 0x07, 0x08), "2c after 300 days");
	kt_uptime(&kt, NULL, NULL);
	/* 12 reads back the byte that was set, whatever it was. */
	n = KT(0x03, 0xa7, 0x00, 0x12, 0x01, 0x02);
	n = KT(0x01, 0xa7, 0x00, 0x12);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x12, 0x01, 0x02), "12 set to 2 reads 2");
	n = KT(0x03, 0xa7, 0x00, 0x12, 0x01, 0x00);
	n = KT(0x03, 0xa9, 0x00, 0x03, 0x02, 0x01, 0x1e);
	CHECK(ANS_IS(n, 0x04, 0xa9, 0x00, 0x03, 0x80) && noted("KT a9/0003 laser off: seconds 30"), "the laser off for a while: told, not done");
	n = KT(0x03, 0xa9, 0x00, 0x01, 0x00);
	CHECK(ANS_IS(n, 0x04, 0xa9, 0x00, 0x01, 0x80) && noted("KT a9/0001 clear the statistics"), "a9/01");
	CHECK(util_set_line(&kt.u, 0, line, sizeof line) && strstr(line, "KT a7/0001"), "the status has them");
	/* A place a kind of storm limit. */
	fresh_noted();
	n = KT(0x03, 0xa7, 0x00, 0x24, 0x04, 0xff, 0x00, 0x03, 0xcc);
	n = KT(0x03, 0xa7, 0x00, 0x24, 0x04, 0xff, 0x01, 0x00, 0xb8);
	n = KT(0x03, 0xa7, 0x00, 0x24, 0x04, 0xff, 0x00, 0x03, 0xcc);
	CHECK(note_n == 2 && util_set_line(&kt.u, 1, line, sizeof line) && strstr(line, "unknown multicast: kbit/s 184") &&
	      !util_set_line(&kt.u, 2, line, sizeof line), "two kinds of storm limit: two lines, two places");
	(void)n;
}

/* ---- the idle-reboot window: a clock, rounds, and the event at its end --- */

/* The link kept alive and ticked a second at a time from *t to until: how
 * many frames `aa aa aa 0f 0b 01 00` it sent, and when the first. */
static unsigned window_events(struct oam_link *l, uint32_t *t, uint32_t until, uint32_t *first)
{
	struct oam_info olt = { .revision = 1, .pdu_size = 1518, .version = 1,
				.config = OAM_CFG_ACTIVE | OAM_CFG_VARS, .oui = { 0x00, 0x0d, 0xb6 } };
	struct oam_info local = l->disc.local;
	uint8_t f[OAM_MAX_FRAME];
	unsigned before, n_ev = 0;
	uint32_t n;

	for (; *t < until; *t += 1000) {
		n = olt_info(f, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, &olt, &local);
		oam_link_rx(l, f, n, *t);
		before = hw.sends;
		oam_link_tick(l, *t + 200);
		if (hw.sends != before && hw.frame[OAM_OFF_CODE] == OAM_CODE_ORG &&
		    !memcmp(hw.frame + OAM_HDR_LEN, "\xaa\xaa\xaa\x0f\x0b\x01\x00", 7)) {
			if (!n_ev++ && first)
				*first = *t + 200;
		}
	}
	return n_ev;
}

static void kt_through(struct oam_link *l, uint32_t t, const uint8_t *req, uint32_t n)
{
	uint8_t f[OAM_MAX_FRAME], d[64];

	memcpy(d, OUI_KT, 3);
	memcpy(d + 3, req, n);
	oam_link_rx(l, f, olt_org(f, d, 3 + n), t);
}
#define KT_THROUGH(l, t, ...) kt_through(l, t, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))
#define SENT_IS(...) (!memcmp(hw.frame + OAM_HDR_LEN + 3, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ })))

static void test_window(void)
{
	static struct oam_link l;
	static struct oam_org o;
	uint32_t t, first = 0, n;
	uint8_t d[42];

	CHECK(events_with(OUI_TK, &l, &o) == 1, "a link with a TK OLT");
	util_note(&kt.u, note_fn, NULL);
	note_n = 0;

	/* A window and no time: nothing to hold it against. */
	KT_THROUGH(&l, 1000, 0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00, 0x00, 0x03, 0x00, 0x0b);
	CHECK(SENT_IS(0x04, 0xa7, 0x00, 0x2a, 0x80) && kt.rb_on, "a window from 3:00 to 3:11 is taken");
	t = 2000;
	CHECK(window_events(&l, &t, 2000 + 3600u * 1000u, NULL) == 0, "a window and no time set: no event");

	/* 02:58:30 by the OLT, then the window again. The rounds are at
	 * 3:00, 3:05 and 3:10, and the one at 3:10 is within a minute of
	 * the end: the event, 690 s after the time was set. */
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x1c, 0x07, 0x14, 0x1a, 0x0c, 0x05, 0x02, 0x3a, 0x1e);
	CHECK(SENT_IS(0x04, 0xa7, 0x00, 0x1c, 0x80) && kt.clock_set, "the time is taken");
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00, 0x00, 0x03, 0x00, 0x0b);
	n = t;
	CHECK(window_events(&l, &t, n + 26u * 3600u * 1000u, &first) == 2, "26 hours: the window is over twice, an event each");
	CHECK(first == n + 690u * 1000u + 200u, "the first in the first tick of 3:10");
	CHECK(hw.len == 60, "a frame of 60 bytes");
	CHECK(kt.cnt.window_events == 2 && kt.cnt.events == 1 && noted("KT event sent: the idle-reboot window is over"),
	      "counted, apart from the status event, and told in a line");

	/* As with that ONT, a round that sets the next one past midnight is
	 * the end of the window until it is set again: 23:50 to 23:59 has
	 * rounds at 23:50 and 23:55 and no event; 23:48 to 23:59 has its
	 * last round at 23:58, and the event. */
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x1c, 0x07, 0x14, 0x1a, 0x0c, 0x05, 0x17, 0x2f, 0x1e);
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x17, 0x00, 0x32, 0x00, 0x17, 0x00, 0x3b);
	n = t;
	CHECK(window_events(&l, &t, n + 49u * 3600u * 1000u, NULL) == 0, "23:50 to 23:59: no event, that day or the next");
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x1c, 0x07, 0x14, 0x1a, 0x0c, 0x05, 0x17, 0x2f, 0x1e);
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x17, 0x00, 0x30, 0x00, 0x17, 0x00, 0x3b);
	n = t;
	CHECK(window_events(&l, &t, n + 3600u * 1000u, &first) == 1 && first == n + 630u * 1000u + 200u,
	      "23:48 to 23:59: the event at 23:58");

	/* A window that is set when it has started waits for the next day,
	 * and one that ends as it starts is refused and switches it off. */
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x1c, 0x07, 0x14, 0x1a, 0x0c, 0x05, 0x03, 0x04, 0x00);
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00, 0x00, 0x03, 0x00, 0x0b);
	n = t;
	CHECK(window_events(&l, &t, n + 3600u * 1000u, NULL) == 0, "set at 3:04, a window from 3:00: not today");
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x05, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00);
	CHECK(SENT_IS(0x04, 0xa7, 0x00, 0x2a, 0x86) && !kt.rb_on, "5:00 to 5:00: 86, and the window is off");
	n = t;
	CHECK(window_events(&l, &t, n + 25u * 3600u * 1000u, NULL) == 0, "no event of a window that is off");

	/* The link starts over: the window and the time are forgotten. */
	KT_THROUGH(&l, t, 0x03, 0xa7, 0x00, 0x2a, 0x0c, 0x00, 0x64, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00, 0x00, 0x03, 0x00, 0x0b);
	CHECK(kt.rb_on, "on again");
	oam_link_restart(&l, t);
	CHECK(!kt.rb_on && !kt.clock_set && kt.rb_mode == 0xffff, "a restart of the link forgets the window and the time");

	/* Without a link: the time runs on across the end of the daemon's
	 * clock, and a window set in the minute it starts in is kept as
	 * starting a minute later, as that ONT keeps it. */
	fresh();
	memset(d, 0, sizeof d);
	memcpy(d, OUI_KT, 3);
	memcpy(d + 3, "\x03\xa7\x00\x1c\x07\x14\x1a\x0c\x05\x02\x3b\x3a", 12);       /* 02:59:58 */
	(void)kt_pdu(NULL, &kt, d, sizeof d, out, 1496, 0xfffffc00u);
	memset(d + 3, 0, sizeof d - 3);
	memcpy(d + 3, "\x03\xa7\x00\x2a\x0c\x00\x64\x00\x32\x00\x03\x00\x00\x00\x04\x00\x1e", 17);
	(void)kt_pdu(NULL, &kt, d, sizeof d, out, 1496, 0x00000800u);                           /* 3 s on */
	n = KT(0x01, 0xa7, 0x00, 0x2b);
	CHECK(ANS_IS(n, 0x02, 0xa7, 0x00, 0x2b, 0x0e, 0x00, 0x00, 0x00, 0x64, 0x00, 0x32, 0x00, 0x03, 0x00, 0x01, 0x00, 0x04, 0x00, 0x1e),
	      "set at 3:00:01, a window from 3:00 reads back as from 3:01");
	/* Modes 2 and 3 put the start off; 0 and 1 do not. */
	memset(d + 3, 0, sizeof d - 3);
	memcpy(d + 3, "\x03\xa7\x00\x2b\x0e\x00\x64\x00\x32\x00\x02\x00\x05\x00\x00\x00\x06\x00\x00", 19);
	(void)kt_pdu(NULL, &kt, d, sizeof d, out, 1496, 0x00000800u + 47u);
	CHECK(kt.rb_delay == (0x800u + 47u) % 30u && kt.rb_delay < 30, "mode 2: the start is put off by under half an hour");
	d[13] = 0x01;           /* the low byte of the mode */
	(void)kt_pdu(NULL, &kt, d, sizeof d, out, 1496, 0x00000800u + 47u);
	CHECK(kt.rb_delay == 0 && kt.rb_mode == 1, "mode 1: not");
}

int main(void)
{
	test_table();
	test_kt();
	test_stats();
	test_spec();
	test_unanswered();
	test_link();
	test_window();
	test_org();
	if (failures) {
		fprintf(stderr, "epon_kt_test: %d FAILED\n", failures);
		return 1;
	}
	printf("epon_kt_test: ok\n");
	return 0;
}

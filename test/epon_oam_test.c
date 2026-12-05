/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_oam_test.c -- the OAM sublayer of oamd against IEEE 802.3 clause 57:
 * the OAMPDU header and Information TLVs (src/epon/pdu.c), and the passive
 * discovery state machine with its timers (src/epon/disc.c).
 *
 * The discovery scenarios follow Figure 57-5 from the passive end: nothing
 * is sent before the OLT is heard, the first answer carries both TLVs,
 * discovery completes when both ends report stable, five seconds of silence
 * start it over, and a link that drops forgets the peer.
 */
#include <stdio.h>
#include <string.h>

#include "oam.h"
#include "disc.h"

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

static const uint8_t onu_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 };

static const struct oam_info onu_info = {
	.version = 1, .revision = 7, .state = 0,
	.config = OAM_CFG_VARS | OAM_CFG_EVENTS | OAM_CFG_LOOPBACK,
	.pdu_size = OAM_MAX_PDU_SIZE, .oui = { 0x00, 0x11, 0x22 },
	.vendor = { 1, 2, 3, 4 },
};
static const struct oam_info olt_info = {
	.version = 1, .revision = 3, .state = 0,
	.config = OAM_CFG_ACTIVE | OAM_CFG_VARS,
	.pdu_size = 1518, .oui = { 0xaa, 0xbb, 0xcc }, .vendor = { 9, 8, 7, 6 },
};

static void test_header(void)
{
	uint8_t f[128];
	struct oam_pdu p;
	uint32_t n;

	memset(f, 0xee, sizeof f);
	n = oam_put_hdr(f, onu_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, OAM_CODE_INFO);
	CHECK(n == 18, "the header is 18 bytes");
	CHECK(f[0] == 0x01 && f[1] == 0x80 && f[2] == 0xc2 && f[5] == 0x02,
	      "destination is the slow-protocols address");
	CHECK(f[12] == 0x88 && f[13] == 0x09 && f[14] == 0x03, "type 0x8809, subtype 3");
	CHECK(f[15] == 0x00 && f[16] == 0x50 && f[17] == 0x00, "flags 0x0050, code 0");
	n = oam_pad(f, n, sizeof f);
	CHECK(n == 60, "padded to 60 bytes");
	CHECK(f[18] == 0 && f[59] == 0 && f[60] == 0xee, "the pad is zero and stops at 60");
	CHECK(oam_pad(f, 100, sizeof f) == 100, "a long frame is not padded");

	CHECK(oam_parse(f, 60, &p) == 0, "our own header parses");
	CHECK(p.flags == 0x0050 && p.code == OAM_CODE_INFO && p.len == 42, "flags, code, length");
	CHECK(memcmp(p.sa, onu_mac, 6) == 0, "source address");
	CHECK(oam_parse(f, 17, &p) == -1, "17 bytes is no OAMPDU");
	f[14] = 0x01;
	CHECK(oam_parse(f, 60, &p) == -1, "subtype 1 (LACP) is not OAM");
	f[14] = 0x03;
	f[5] = 0x03;
	CHECK(oam_parse(f, 60, &p) == -1, "another group address is not OAM");
}

static void test_info_tlv(void)
{
	uint8_t b[64];
	struct oam_info got;
	uint32_t off = 0, blen;
	const uint8_t *body;
	uint8_t type;

	memset(b, 0, sizeof b);
	oam_put_info(b, OAM_TLV_LOCAL, &onu_info);
	CHECK(b[0] == 1 && b[1] == 16 && b[2] == 1, "type 1, length 16, version 1");
	CHECK(b[3] == 0 && b[4] == 7, "revision big-endian");
	CHECK(b[6] == (OAM_CFG_VARS | OAM_CFG_EVENTS | OAM_CFG_LOOPBACK), "configuration");
	CHECK(b[7] == 0x05 && b[8] == 0xee, "OAMPDU size 1518");
	CHECK(b[9] == 0x00 && b[11] == 0x22 && b[12] == 1 && b[15] == 4, "OUI and vendor bytes");
	oam_get_info(b, &got);
	CHECK(memcmp(&got, &onu_info, sizeof got) == 0, "the TLV reads back as written");

	oam_put_info(b + 16, OAM_TLV_REMOTE, &olt_info);
	b[32] = OAM_TLV_ORG; b[33] = 7; b[34] = 0x11; b[35] = 0x11; b[36] = 0x11; b[37] = 1; b[38] = 0x21;
	/* b[39] is the end marker */
	CHECK(oam_tlv_next(b, 42, &off, &type, &body, &blen) == 1 && type == OAM_TLV_LOCAL && blen == 14,
	      "first TLV: local");
	CHECK(oam_tlv_next(b, 42, &off, &type, &body, &blen) == 1 && type == OAM_TLV_REMOTE && off == 32,
	      "second TLV: remote");
	CHECK(oam_tlv_next(b, 42, &off, &type, &body, &blen) == 1 && type == OAM_TLV_ORG && blen == 5 &&
	      body[0] == 0x11 && body[4] == 0x21, "third TLV: organisation specific, 5 bytes");
	CHECK(oam_tlv_next(b, 42, &off, &type, &body, &blen) == 0, "then the end marker");

	off = 0;
	b[1] = 60;
	CHECK(oam_tlv_next(b, 42, &off, &type, &body, &blen) == -1, "a TLV past the data is an error");
	b[1] = 1;
	CHECK(oam_tlv_next(b, 42, &off, &type, &body, &blen) == -1, "a TLV shorter than its header is an error");
	off = 41;
	b[41] = OAM_TLV_LOCAL;
	CHECK(oam_tlv_next(b, 42, &off, &type, &body, &blen) == -1, "a type with no length byte is an error");
	off = 42;
	CHECK(oam_tlv_next(b, 42, &off, &type, &body, &blen) == 0, "the end of the data ends the walk");
}

#define OLT_EVAL	OAM_F_LOCAL_EVAL
#define OLT_STABLE	OAM_F_LOCAL_STABLE

static void test_discovery(void)
{
	struct oam_disc d;
	uint32_t t = 1000;

	oam_disc_init(&d, &onu_info);
	CHECK(d.state == OAM_DISC_FAULT && d.local_pdu == OAM_PDU_LF_INFO, "starts in FAULT, link down");
	CHECK(d.local.revision == 0, "the revision starts at 0");
	CHECK(oam_disc_flags(&d) & OAM_F_LINK_FAULT, "link fault while the link is down");
	CHECK(oam_disc_rx(&d, OLT_EVAL, &olt_info, 1, t) == 0 && d.state == OAM_DISC_FAULT,
	      "an OAMPDU on a link that is down changes nothing");

	oam_disc_link(&d, 1, t);
	CHECK(d.state == OAM_DISC_PASSIVE_WAIT && d.local_pdu == OAM_PDU_RX_INFO, "link up: PASSIVE_WAIT");
	CHECK(!oam_disc_tick(&d, t + 1500), "passive: nothing is sent before the OLT is heard");
	CHECK(!oam_disc_may_send(&d, OAM_CODE_INFO), "not even an Information OAMPDU");
	CHECK(!oam_disc_tick(&d, t + 9000) && d.lost_links == 0,
	      "the lost-link timer does not run while waiting");

	/* The OLT, active, sends its Local Information TLV, still evaluating. */
	t += 10000;
	CHECK(oam_disc_rx(&d, OLT_EVAL, &olt_info, 1, t) == 1, "the first Information moves the state");
	CHECK(d.state == OAM_DISC_SEND_LOCAL_REMOTE_OK, "satisfied at once: SEND_LOCAL_REMOTE_OK");
	CHECK(d.local_pdu == OAM_PDU_INFO, "only Information may be sent");
	CHECK(oam_disc_flags(&d) == (OAM_F_LOCAL_STABLE | OAM_F_REMOTE_EVAL),
	      "flags: local stable, the OLT evaluating bit echoed");
	CHECK(oam_disc_tick(&d, t), "an Information OAMPDU is due at once");
	CHECK(!oam_disc_may_send(&d, OAM_CODE_VAR_RESP), "no other code before discovery completes");
	oam_disc_sent(&d, OAM_CODE_INFO, t);
	CHECK(!oam_disc_tick(&d, t + 10), "and only one");
	CHECK(memcmp(&d.remote, &olt_info, sizeof olt_info) == 0, "the OLT TLV is kept for the echo");

	/* The OLT reports itself stable: discovery completes. */
	t += 200;
	CHECK(oam_disc_rx(&d, OLT_STABLE | OAM_F_REMOTE_STABLE, &olt_info, 1, t) == 1, "stable OLT moves the state");
	CHECK(d.state == OAM_DISC_SEND_ANY && oam_disc_done(&d) && d.completions == 1, "SEND_ANY");
	CHECK(oam_disc_flags(&d) == (OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE), "flags: both stable");
	CHECK(oam_disc_may_send(&d, OAM_CODE_ORG), "any OAMPDU may be sent now");
	CHECK(oam_disc_tick(&d, t), "the transition is announced");
	oam_disc_sent(&d, OAM_CODE_INFO, t);

	/* Keep-alive (57.3.2.2): a period of one second in which nothing was
	 * sent owes the peer one Information OAMPDU at its end; a period in
	 * which something was sent owes nothing. Two went out in the period
	 * that started at t - 200. */
	CHECK(!oam_disc_tick(&d, t + 500), "nothing half a period later");
	t += 800;			/* the end of that period */
	oam_disc_rx(&d, OLT_STABLE | OAM_F_REMOTE_STABLE, NULL, 1, t);
	CHECK(!oam_disc_tick(&d, t), "a period that sent two owes nothing");
	CHECK(!oam_disc_tick(&d, t + 999), "nor does the next one before it ends");
	t += 1000;
	oam_disc_rx(&d, OLT_STABLE | OAM_F_REMOTE_STABLE, NULL, 1, t);
	CHECK(oam_disc_tick(&d, t), "a period that sent nothing: one is due at its end");
	oam_disc_sent(&d, OAM_CODE_INFO, t);
	CHECK(!oam_disc_tick(&d, t + 999), "not again inside the new period");
	oam_disc_sent(&d, OAM_CODE_VAR_RESP, t + 100);
	CHECK(d.sent_in_period == 2, "two in this period");

	/* An OLT provisions with more than ten requests a second, and every
	 * one is answered: the count of a period is not a limit. */
	{
		unsigned i;

		for (i = 0; i < 30; i++)
			oam_disc_sent(&d, OAM_CODE_ORG, t + 200);
		CHECK(oam_disc_may_send(&d, OAM_CODE_ORG), "the thirty-third answer of a period still goes out");
	}
	t += 1000;
	oam_disc_rx(&d, OLT_STABLE | OAM_F_REMOTE_STABLE, NULL, 1, t);
	CHECK(!oam_disc_tick(&d, t), "a new period, nothing owed for the full one");

	/* The local state changes (a loopback, say): revision and an Information. */
	oam_disc_sent(&d, OAM_CODE_INFO, t);
	d.local.state = OAM_PARSER_LB | OAM_MUX_DISCARD;
	oam_disc_local_changed(&d);
	CHECK(d.local.revision == 1 && oam_disc_tick(&d, t + 1), "a local change bumps the revision and is sent");
	oam_disc_sent(&d, OAM_CODE_INFO, t + 1);

	/* The OLT changes its TLV: the echo changes, so an Information is due. */
	{
		struct oam_info olt2 = olt_info;

		olt2.revision = 4;
		oam_disc_rx(&d, OLT_STABLE | OAM_F_REMOTE_STABLE, &olt2, 1, t + 2);
		CHECK(d.remote.revision == 4 && oam_disc_tick(&d, t + 2), "a new OLT TLV is echoed at once");
		oam_disc_sent(&d, OAM_CODE_INFO, t + 2);
		oam_disc_rx(&d, OLT_STABLE | OAM_F_REMOTE_STABLE, &olt2, 1, t + 3);
		CHECK(!oam_disc_tick(&d, t + 3), "the same TLV again is not");
	}

	/* The OLT stops being stable about us: back one state, Information only. */
	oam_disc_rx(&d, OLT_EVAL, NULL, 1, t + 4);
	CHECK(d.state == OAM_DISC_SEND_LOCAL_REMOTE_OK && !oam_disc_may_send(&d, OAM_CODE_ORG),
	      "the OLT evaluating again: SEND_LOCAL_REMOTE_OK");
	oam_disc_rx(&d, OLT_STABLE, NULL, 1, t + 5);
	CHECK(d.state == OAM_DISC_SEND_ANY && d.completions == 2, "and stable again: SEND_ANY");

	/* An OLT TLV this end does not accept. */
	oam_disc_rx(&d, OLT_STABLE, &olt_info, 0, t + 6);
	CHECK(d.state == OAM_DISC_SEND_LOCAL_REMOTE && !d.local_stable, "not satisfied: SEND_LOCAL_REMOTE");
	CHECK((oam_disc_flags(&d) & (OAM_F_LOCAL_STABLE | OAM_F_LOCAL_EVAL)) == 0,
	      "flags: unsatisfied is neither stable nor evaluating");
	oam_disc_rx(&d, OLT_STABLE, &olt_info, 1, t + 7);
	CHECK(d.state == OAM_DISC_SEND_ANY, "satisfied again");

	/* Five seconds without an OAMPDU: start over, forget the peer. */
	t += 7;
	CHECK(d.lost_links == 0, "no lost link so far");
	oam_disc_tick(&d, t + 4999);
	CHECK(d.state == OAM_DISC_SEND_ANY, "4999 ms of silence is not lost");
	oam_disc_tick(&d, t + 5000);
	CHECK(d.state == OAM_DISC_PASSIVE_WAIT && d.lost_links == 1 && !d.remote_valid,
	      "5000 ms is: PASSIVE_WAIT, the peer forgotten");
	CHECK(!oam_disc_tick(&d, t + 7000), "and silent again");
	t += 8000;
	oam_disc_rx(&d, OLT_STABLE, &olt_info, 1, t);
	CHECK(d.state == OAM_DISC_SEND_ANY && d.completions == 4, "the OLT comes back: straight to SEND_ANY");

	/* The logical link drops (deregistered, or loss of signal). */
	oam_disc_link(&d, 0, t + 1);
	CHECK(d.state == OAM_DISC_FAULT && d.local_pdu == OAM_PDU_LF_INFO && !d.remote_valid,
	      "link down: FAULT, the peer forgotten");
	oam_disc_link(&d, 1, t + 2);
	CHECK(d.state == OAM_DISC_PASSIVE_WAIT && !oam_disc_tick(&d, t + 3), "link up again: waiting, silent");
}

/* The millisecond clock wraps after 49 days; the timers must not care. */
static void test_wrap(void)
{
	struct oam_disc d;
	uint32_t t = 0xfffffc00u;

	oam_disc_init(&d, &onu_info);
	oam_disc_link(&d, 1, t);
	oam_disc_rx(&d, OLT_STABLE, &olt_info, 1, t);
	CHECK(d.state == OAM_DISC_SEND_ANY, "discovery near the wrap");
	oam_disc_tick(&d, t);
	oam_disc_sent(&d, OAM_CODE_INFO, t);
	CHECK(!oam_disc_tick(&d, t + 900), "inside the period, before the wrap");
	CHECK(!oam_disc_tick(&d, t + 1100), "the period that sent one ends after the wrap");
	CHECK(!oam_disc_tick(&d, t + 2000), "the next one is still running");
	CHECK(oam_disc_tick(&d, t + 2100), "and owes one when it ends");
	oam_disc_sent(&d, OAM_CODE_INFO, t + 2100);
	oam_disc_tick(&d, t + 4000);
	CHECK(d.state == OAM_DISC_SEND_ANY, "4 s across the wrap is not a lost link");
	oam_disc_tick(&d, t + 5000);
	CHECK(d.state == OAM_DISC_PASSIVE_WAIT, "5 s across the wrap is");
}

int main(void)
{
	test_header();
	test_info_tlv();
	test_discovery();
	test_wrap();
	if (failures) {
		fprintf(stderr, "epon_oam_test: %d failure(s)\n", failures);
		return 1;
	}
	printf("epon_oam_test: ok\n");
	return 0;
}

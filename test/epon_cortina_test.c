/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_cortina_test.c -- Cortina OAM, the organisation extension 00:A1:02
 * of oamd (src/epon/oui/cortina.c): a get and a set of storm control and the MAC
 * table of the port in the CTC descriptor grammar. The expected bytes are
 * what the stock firmware answers; where this image does something else
 * with a request (storm control is kept, not applied), the test says so.
 */
#include "oui/cortina.h"
#include "epon_oui_fixture.h"

static struct cortina a;

static uint32_t cortina_room(uint8_t op, const uint8_t *body, uint32_t n, uint32_t room)
{
	uint8_t req[512] = { 0x00, 0xa1, 0x02, op };

	memcpy(req + 4, body, n);
	memset(out, 0xee, sizeof out);
	return cortina_pdu(NULL, &a, req, 4 + n, out, room, 0);
}

#define CORTINA(op, ...) cortina_room(op, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }), 1496)

static void test_get_set(void)
{
	static struct oam_org o;
	uint32_t n;

	cortina_init(&a);
	util_note(&a.u, note_fn, NULL);
	cortina_org(&o, &a);
	CHECK(!memcmp(o.oui, "\x00\xa1\x02", 3) && o.pdu == cortina_pdu && !o.info,
	      "registered under its OUI, with no Information TLV");

	/* Storm control of port 1: off, five zero bytes. */
	n = CORTINA(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13);
	CHECK(OUT_IS(n, 0x00, 0xa1, 0x02, 0x02, 0x36, 0x00, 0x01, 0x01, 0x01,
		     0xc7, 0x00, 0x13, 0x05, 0, 0, 0, 0, 0), "storm control reads off");

	/* Set: enabled, two classes, a rate. Acknowledged and kept. */
	n = CORTINA(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13, 0x05, 0x40, 0x03, 0x00, 0x27, 0x10);
	CHECK(OUT_IS(n, 0x00, 0xa1, 0x02, 0x04, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13, 0x80),
	      "the set is acknowledged");
	CHECK(a.storm_types == 0x03 && a.storm_rate == 0x002710, "and kept");
	CHECK(note_n == 1 && noted("OLT set, not applied: Cortina c7/0013 storm control of the port: classes 0x"),
	      "with a line that says what was asked, and that it is not applied");
	n = CORTINA(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13);
	CHECK(OUT_IS(n, 0x00, 0xa1, 0x02, 0x02, 0x36, 0x00, 0x01, 0x01, 0x01,
		     0xc7, 0x00, 0x13, 0x05, 0x40, 0x03, 0x00, 0x27, 0x10), "it reads back as set");

	/* The new instance form, the same port. */
	n = CORTINA(0x01, 0x37, 0x00, 0x01, 0x04, 0x01, 0x00, 0x00, 0x01, 0xc7, 0x00, 0x13);
	CHECK(OUT_IS(n, 0x00, 0xa1, 0x02, 0x02, 0x37, 0x00, 0x01, 0x04, 0x01, 0x00, 0x00, 0x01,
		     0xc7, 0x00, 0x13, 0x05, 0x40, 0x03, 0x00, 0x27, 0x10), "the four-byte instance");

	/* Without the enable flag the classes are off, the rate still kept. */
	n = CORTINA(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13, 0x05, 0x00, 0x07, 0x00, 0x00, 0x64);
	CHECK(n == 13 && out[12] == 0x80 && a.storm_types == 0 && a.storm_rate == 0x64, "set off");
	n = CORTINA(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13);
	CHECK(n == 18 && !memcmp(out + 13, "\0\0\0\0\0", 5), "and reads off again");

	/* The MAC table: no more, none. */
	n = CORTINA(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x01, 0x03);
	CHECK(OUT_IS(n, 0x00, 0xa1, 0x02, 0x02, 0x36, 0x00, 0x01, 0x01, 0x01,
		     0xc7, 0x01, 0x03, 0x02, 0x00, 0x00), "the MAC table reads empty");
	/* Both in one request, and the end marker ends it. */
	n = CORTINA(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x01, 0x03, 0xc7, 0x00, 0x13,
	       0x00, 0x00, 0x00, 0xc7, 0x00, 0x13);
	CHECK(n == 4 + 5 + 6 + 9, "two variables, and nothing after the end marker");

	/* Nothing to say, nothing sent. */
	CHECK(CORTINA(0x01, 0xc7, 0x00, 0x13) == 0, "storm control without a port: no answer");
	CHECK(CORTINA(0x01, 0xc7, 0x01, 0x03) == 0, "the MAC table without a port: no answer");
	CHECK(CORTINA(0x01, 0xc7, 0x00, 0x01) == 0, "a variable this end does not have: no answer");
	CHECK(CORTINA(0x03, 0xc7, 0x00, 0x01, 0x02, 0x11, 0x22) == 0, "nor a 'set OK' for one, unlike CTC");
	CHECK(a.skipped == 2, "both counted");
	/* A port this stick does not have: the instance comes back alone. */
	n = CORTINA(0x01, 0x36, 0x00, 0x01, 0x01, 0x02, 0xc7, 0x00, 0x13);
	CHECK(OUT_IS(n, 0x00, 0xa1, 0x02, 0x02, 0x36, 0x00, 0x01, 0x01, 0x02), "port 2: its instance alone");
	/* Every port: not echoed on a get, and nothing is answered for it. */
	CHECK(CORTINA(0x01, 0x36, 0x00, 0x01, 0x01, 0xff, 0xc7, 0x00, 0x13) == 0, "every port: no answer to a get");
	/* On a set the instance is echoed whatever it is, and no port is set. */
	n = CORTINA(0x03, 0x36, 0x00, 0x01, 0x01, 0xff, 0xc7, 0x00, 0x13, 0x05, 0x40, 0x01, 0, 0, 1);
	CHECK(OUT_IS(n, 0x00, 0xa1, 0x02, 0x04, 0x36, 0x00, 0x01, 0x01, 0xff) && a.storm_types == 0,
	      "every port on a set: the instance alone, nothing set");
	/* A value of another width is not answered, and the walk goes on. */
	n = CORTINA(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13, 0x03, 0x40, 0x01, 0x02,
	       0xc7, 0x00, 0x13, 0x05, 0x40, 0x04, 0x00, 0x00, 0x09);
	CHECK(n == 13 && out[12] == 0x80 && a.storm_types == 0x04 && a.storm_rate == 9,
	      "a wrong width is passed over, the next one is set");
	/* A value cut short ends the walk with what was answered. */
	n = CORTINA(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13, 0x05, 0x40, 0x01);
	CHECK(n == 9 && a.storm_types == 0x04, "a value cut short sets nothing");

	/* Other opcodes, a reply that does not fit, a payload too short. */
	CHECK(CORTINA(0x02, 0xc7, 0x00, 0x13) == 0 && CORTINA(0x04, 0xc7, 0x00, 0x13) == 0 && CORTINA(0x09, 0x00) == 0,
	      "only get and set requests are answered");
	n = cortina_room(0x01, (const uint8_t[]){ 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13 }, 8, 12);
	CHECK(n == 9, "a value that does not fit is left out, the instance stays");
	CHECK(cortina_pdu(NULL, &a, (const uint8_t[]){ 0x00, 0xa1, 0x02 }, 3, out, 100, 0) == 0,
	      "no opcode, no answer");
}

static void test_through_link(void)
{
	static const uint8_t oui[3] = { 0x00, 0xa1, 0x02 };
	static struct oam_link l;
	static struct oam_org o;
	struct oam_info local;
	uint8_t f[OAM_MAX_FRAME];
	unsigned before;
	uint32_t n;

	cortina_init(&a);
	util_note(&a.u, note_fn, NULL);
	cortina_org(&o, &a);
	local = link_start(&l, &o);
	link_discover(&l, oui, &local);

	before = hw.sends;
	n = oam_put_hdr(f, olt_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, OAM_CODE_ORG);
	memcpy(f + n, (const uint8_t[]){ 0x00, 0xa1, 0x02, 0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13 }, 12);
	n = oam_pad(f, n + 12, OAM_MAX_FRAME);
	oam_link_rx(&l, f, n, 400);
	CHECK(hw.sends == before + 1 &&
	      !memcmp(hw.frame + OAM_HDR_LEN, "\x00\xa1\x02\x02\x36\x00\x01\x01\x01\xc7\x00\x13\x05", 13),
	      "answered through the link too");
	CHECK(!l.unknown_fresh && l.cnt.unknown_org == 0, "and it is no unknown organisation");
}

int main(void)
{
	test_get_set();
	test_through_link();
	if (failures) {
		fprintf(stderr, "epon_cortina_test: %d FAILED\n", failures);
		return 1;
	}
	printf("epon_cortina_test: ok\n");
	return 0;
}

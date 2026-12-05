/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_gcom_test.c -- GCOM OAM, the organisation extension 00:0F:E9
 * (src/epon/oui/gcom.c), which answers everything with 24 bytes made of
 * the request's own. The expected bytes are what the stock firmware
 * answers.
 */
#include "oui/gcom.h"
#include "epon_oui_fixture.h"

static void test_reply(void)
{
	static struct gcom e;
	static struct oam_org o;
	uint8_t req[42];
	uint32_t n;
	unsigned i;

	gcom_org(&o, &e);
	CHECK(!memcmp(o.oui, "\x00\x0f\xe9", 3) && o.pdu == gcom_pdu && !o.info,
	      "registered under its OUI, with no Information TLV");

	for (i = 0; i < sizeof req; i++)
		req[i] = (uint8_t)(0xa0 + i);
	req[0] = 0x00; req[1] = 0x0f; req[2] = 0xe9;
	memset(out, 0xee, sizeof out);
	n = gcom_pdu(NULL, &e, req, sizeof req, out, 1496, 0);
	CHECK(OUT_IS(n, 0x00, 0x0f, 0xe9, 0x02, 0xa4, 0xa5, 0xa6, 0xa7, 0x02, 0x00, 0xaa, 0xab,
		     0x02, 0x00, 0xae, 0xaf, 0xb0, 0xb1, 0xb2, 0xb3, 0xb4, 0xb5, 0x02, 0x01),
	      "24 bytes: the request's own at 4..7, 10..11 and 14..21, fixed ones between");
	CHECK(out[24] == 0xee, "and not a byte more");

	/* Whatever the request says: another one, the same shape. */
	memset(req + 3, 0, sizeof req - 3);
	n = gcom_pdu(NULL, &e, req, sizeof req, out, 1496, 0);
	CHECK(OUT_IS(n, 0x00, 0x0f, 0xe9, 0x02, 0, 0, 0, 0, 0x02, 0x00, 0, 0, 0x02, 0x00,
		     0, 0, 0, 0, 0, 0, 0, 0, 0x02, 0x01), "an all-zero request gets the fixed bytes");

	/* A request shorter than what the answer takes from it: zeros there,
	 * never bytes from past its end. */
	memset(out, 0xee, sizeof out);
	n = gcom_pdu(NULL, &e, (const uint8_t[]){ 0x00, 0x0f, 0xe9, 0x01, 0x11, 0x22 }, 6, out, 1496, 0);
	CHECK(OUT_IS(n, 0x00, 0x0f, 0xe9, 0x02, 0x11, 0x22, 0, 0, 0x02, 0x00, 0, 0, 0x02, 0x00,
		     0, 0, 0, 0, 0, 0, 0, 0, 0x02, 0x01), "a short request is not read past its end");
	CHECK(e.answered == 3, "three answered");

	CHECK(gcom_pdu(NULL, &e, req, sizeof req, out, 23, 0) == 0, "an answer that does not fit is not sent");
	CHECK(gcom_pdu(NULL, &e, req, sizeof req, out, 24, 0) == 24, "one that just fits is");
	CHECK(gcom_pdu(NULL, &e, req, 2, out, 100, 0) == 0, "a payload shorter than an OUI");
}

static void test_through_link(void)
{
	static const uint8_t oui[3] = { 0x00, 0x0f, 0xe9 };
	static struct oam_link l;
	static struct oam_org org[OAM_ORG_MAX + 1], o;
	static struct gcom e;
	struct oam_info local;
	uint8_t f[OAM_MAX_FRAME];
	unsigned i, before;
	uint32_t n;

	gcom_org(&o, &e);
	local = link_start(&l, &o);
	/* A link holds the seven extensions oamd has, and one more. */
	for (i = 1; i < OAM_ORG_MAX; i++) {
		org[i].oui[0] = 0x55;
		org[i].oui[1] = (uint8_t)i;
		CHECK(oam_link_org_add(&l, &org[i]) == 0, "room for another extension");
	}
	CHECK(OAM_ORG_MAX >= 7 && oam_link_org_add(&l, &org[OAM_ORG_MAX]) == -1, "and no more than its table");
	link_discover(&l, oui, &local);

	before = hw.sends;
	/* An OAMPDU as it comes off the wire: padded to 60 bytes. */
	n = oam_put_hdr(f, olt_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, OAM_CODE_ORG);
	memcpy(f + n, (const uint8_t[]){ 0x00, 0x0f, 0xe9, 0x01, 0xde, 0xad, 0xbe, 0xef }, 8);
	n = oam_pad(f, n + 8, OAM_MAX_FRAME);
	oam_link_rx(&l, f, n, 300);
	CHECK(hw.sends == before + 1 && hw.frame[OAM_OFF_CODE] == OAM_CODE_ORG && hw.len == 60 &&
	      !memcmp(hw.frame + OAM_HDR_LEN, "\x00\x0f\xe9\x02\xde\xad\xbe\xef\x02\x00", 10) &&
	      hw.frame[OAM_HDR_LEN + 22] == 0x02 && hw.frame[OAM_HDR_LEN + 23] == 0x01,
	      "answered through the link with its 24 bytes");
	CHECK(!l.unknown_fresh && l.cnt.unknown_org == 0, "and it is no unknown organisation");
}

int main(void)
{
	test_reply();
	test_through_link();
	if (failures) {
		fprintf(stderr, "epon_gcom_test: %d FAILED\n", failures);
		return 1;
	}
	printf("epon_gcom_test: ok\n");
	return 0;
}

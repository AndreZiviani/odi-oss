/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_pmc_test.c -- PMC OAM, the organisation extension 00:0C:D5
 * (src/epon/oui/pmc.c), on the host: the fixed exchange in front, every
 * opcode the ONT of a KT line has under it, what a set leaves in the log
 * and the status, and the frame that goes out beside an answer, through a
 * link.
 */
#include "oui/pmc.h"
#include "epon_oui_fixture.h"

static const uint8_t OUI_PMC[3] = { 0x00, 0x0c, 0xd5 };
static struct pmc pmc;

static uint32_t ask_pmc(const uint8_t *req, uint32_t n)
{
	return ask(pmc_pdu, &pmc, OUI_PMC, req, n);
}

#define PMC(...) ask_pmc((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))
/* A request: five bytes of its own, the two zeros, the opcode the low byte
 * first. */
#define OP(b0, b1, b2, b3) 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x00, 0x00, b0, b1, b2, b3

static void fresh(void)
{
	pmc_init(&pmc);
	util_note(&pmc.u, note_fn, NULL);
	note_n = 0;
	link_state = 0;
}

static void test_sense(void)
{
	uint32_t n;
	unsigned i;

	fresh();
	n = PMC(0x70, 0x11, 0x22);
	CHECK(n == 5 && STARTS(0x70, 0x00), "70: its byte and a zero");
	n = PMC(0x71);
	CHECK(n == 5 && STARTS(0x71, 0x00), "71 the same");
	n = PMC(0x73);
	CHECK(n == 20 && STARTS(0x74, 0x01, 0x62, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00, 0x03, 0x00,
				0x01, 0x00, 0x05, 0x00), "73 is answered 74 and fifteen fixed bytes");
	n = PMC(0x84);
	CHECK(n == 27 && STARTS(0x85, 0x98, 0x1b) && out[3 + 22] == 0x38 && out[3 + 23] == 0x00,
	      "84 is answered 85 and twenty-two fixed bytes");
	/* The capability request: five answers in turn, whatever it says. */
	n = PMC(0x75, 0x01, 0x02);
	CHECK(n == 22 && STARTS(0x75, 0x03, 0x02, 0x08, 0x00, 0x08, 0x04, 0x00, 0x00, 0x01, 0x00, 0x06, 0x5a,
				0x01, 0x00, 0x0c, 0x5a, 0x10, 0x00), "75, the first: 17 bytes");
	n = PMC(0x75);
	CHECK(n == 33 && STARTS(0x75, 0x03, 0x02, 0x01, 0x00, 0x1e, 0x20, 0x07, 0x00, 0x50, 0x1a, 0x01, 0x02) &&
	      out[3 + 22] == 0x00 && out[3 + 23] == 0x0c && out[3 + 24] == 0xd5, "the second: 28 bytes with the OUI in them");
	n = PMC(0x75);
	CHECK(n == 33 && out[3 + 11] == 0xe9 && out[3 + 12] == 0x79, "the third");
	n = PMC(0x75);
	CHECK(n == 33 && out[3 + 2] == 0x04 && out[3 + 9] == 0x00, "the fourth");
	n = PMC(0x75);
	CHECK(n == 33 && STARTS(0x75, 0x02, 0x04, 0x02, 0x00, 0x15), "the fifth");
	n = PMC(0x75);
	CHECK(n == 22 && out[3 + 3] == 0x08, "and the first again");
	CHECK(pmc.sensed == 10, "counted");
	/* One capability request makes that ONT restart: told, not done, and
	 * not answered. */
	n = PMC(0x75, 0x03, 0x03, 0x01, 0x00, 0x12, 0x04, 0x00, 0x00, 0xab, 0xab);
	CHECK(n == 0 && note_n == 1 && noted("OLT set, not applied: PMC reset the ONU (in the capability exchange)"),
	      "the request that restarts that ONT: a line, no answer, no restart");
	n = PMC(0x75);
	CHECK(n == 33, "and the turn goes on where it was");
	/* A link that starts over starts the turn over. */
	for (i = 0; i < 2; i++)
		n = PMC(0x75);
	pmc_init(&pmc);
	util_note(&pmc.u, note_fn, NULL);
	n = PMC(0x75);
	CHECK(n == 22, "a new link: the first again");
}

static void test_opcodes(void)
{
	char line[UTIL_LINE_MAX];
	uint32_t n;

	fresh();
	/* A get: the request with 01 00 in it, and the value behind the opcode. */
	n = PMC(OP(0x02, 0x03, 0x00, 0x00));
	CHECK(n == 42 && STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x02, 0x03, 0x00, 0x00,
				0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0), "0302: twelve bytes, both paths on");
	/* The set of it, its two numbers the low byte first. */
	n = PMC(OP(0x01, 0x03, 0x00, 0x00), 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00);
	CHECK(n == 42 && STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x01, 0x03, 0x00, 0x00,
				0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00), "0301: its arguments again");
	CHECK(note_n == 1 && noted("PMC opcode 0301 user port: to the CPU off, data path on"), "in words");
	n = PMC(OP(0x02, 0x03, 0x00, 0x00));
	CHECK(STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x02, 0x03, 0x00, 0x00,
		     0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1), "0302 reads it back, each the other way round");
	n = PMC(OP(0x01, 0x03, 0x00, 0x00), 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00);
	CHECK(noted("(values the ONT does not take)"), "a number that is neither 0 nor 1: told as refused");
	n = PMC(OP(0x02, 0x03, 0x00, 0x00));
	CHECK(out[3 + 22] == 1 && out[3 + 18] == 0, "and what was there stays");
	n = PMC(OP(0x01, 0x03, 0x00, 0x00), 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00);
	CHECK(note_n == 2, "the same set again: no line");

	/* Rules: kept as far as the gets read them. */
	n = PMC(OP(0x08, 0x01, 0x00, 0x00), 0, 0, 0, 1, 0, 0, 0, 2, 0x11, 0x22, 0x33, 0x44, 0, 0, 0, 7);
	CHECK(n == 42 && out[3 + 11 + 15] == 7 && noted("opcode 0108 add a rule: direction 1 qualifier 2 value 0x11223344 action 7"),
	      "0108: sixteen bytes again, in words");
	n = PMC(OP(0x09, 0x01, 0x00, 0x00));
	CHECK(STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x09, 0x01, 0x00, 0x00, 0, 0, 0, 7), "0109 reads the action of the last rule");
	n = PMC(OP(0x11, 0x01, 0x00, 0x00), 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4, 0, 0, 0, 5);
	n = PMC(OP(0x12, 0x01, 0x00, 0x00));
	CHECK(STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x12, 0x01, 0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 5),
	      "0112 reads the last two numbers of the last priority rule");
	n = PMC(OP(0x0a, 0x01, 0x00, 0x00), 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 3);
	CHECK(noted("opcode 010a delete a rule: direction 1 qualifier 2 value 0x00000003"), "010a");
	n = PMC(OP(0x13, 0x01, 0x00, 0x00), 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 3);
	CHECK(noted("opcode 0113 delete a priority rule"), "0113");
	n = PMC(OP(0x39, 0x01, 0x00, 0x00), 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 3, 10, 0, 0, 1, 0, 0, 0, 80, 0, 0, 0, 6);
	CHECK(n == 14 + 24 + 4 && noted("opcode 0139 address rule: direction 1 traffic 2 address kind 3 10.0.0.1 port 80 action 6"),
	      "0139: twenty-four bytes");
	n = PMC(OP(0x3a, 0x01, 0x00, 0x00), 0, 0, 0, 1);
	CHECK(n == 42 && noted("opcode 013a address rule"), "013a the same");
	/* The gets that ONT has nothing behind. */
	n = PMC(OP(0x3b, 0x01, 0x00, 0x00));
	CHECK(STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x3b, 0x01, 0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0), "013b: eight zeros");
	n = PMC(OP(0x0b, 0x07, 0x00, 0x00));
	CHECK(STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x0b, 0x07, 0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0), "070b: no counter");
	n = PMC(OP(0x02, 0x00, 0x06, 0x00));
	CHECK(STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x02, 0x00, 0x06, 0x00, 0, 0, 0, 0), "60002: no loopback");
	/* Orders: a line every time, nothing done. */
	note_n = 0;
	n = PMC(OP(0x07, 0x04, 0x00, 0x00));
	n = PMC(OP(0x0e, 0x05, 0x00, 0x00), 0, 0, 0, 0);
	n = PMC(OP(0x0e, 0x05, 0x00, 0x00), 0, 0, 0, 0);
	CHECK(note_n == 3 && noted("opcode 0407 clear the statistics") && noted("opcode 050e reset the ONU") &&
	      STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x0e, 0x05, 0x00, 0x00, 0, 0, 0, 0),
	      "a reset asked twice is told twice, answered, and not done");
	/* The two that touch address learning, their number the low byte first. */
	n = PMC(OP(0x0a, 0x02, 0x00, 0x00), 0x08, 0x00, 0x00, 0x00);
	CHECK(noted("opcode 020a address learning limit: addresses 8"), "020a");
	n = PMC(OP(0x02, 0x02, 0x00, 0x00), 0x01, 0x00, 0x00, 0x00);
	CHECK(noted("opcode 0202 address learning mode: mode 1 (the ONT sets its learning limit to 64 instead)"), "0202");
	n = PMC(OP(0x01, 0x00, 0x06, 0x00), 0, 0, 0, 1, 0, 0, 0, 2);
	CHECK(STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x01, 0x00, 0x06, 0x00, 0, 0, 0, 1, 0, 0, 0, 2) &&
	      noted("opcode 60001 loopback: port 1 mode 2 (on)"), "60001: answered, told, not done");
	/* An opcode that ONT does not have: the request with the mark, no value. */
	n = PMC(OP(0xad, 0xde, 0x00, 0x00), 0x55, 0x66);
	CHECK(n == 42 && STARTS(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0xad, 0xde, 0x00, 0x00, 0x55, 0x66, 0x00) &&
	      pmc.unknown == 1, "an unknown opcode: answered, with the bytes of the request behind it");
	/* The two bytes that must be 0 in a request. */
	n = PMC(0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x01, 0x00, 0x02, 0x03, 0x00, 0x00);
	CHECK(n == 0 && pmc.dropped == 1, "a request with the mark of an answer: none");
	CHECK(util_set_line(&pmc.u, 0, line, sizeof line) && strstr(line, "PMC opcode 0301") &&
	      !util_set_line(&pmc.u, 30, line, sizeof line), "the status lists what was set");
	/* Short of its arguments, a frame is still answered: zeros for what is missing. */
	{
		static const uint8_t oui[3] = { 0x00, 0x0c, 0xd5 };
		uint8_t data[32];

		memset(data, 0, sizeof data);
		memcpy(data, oui, 3);
		data[3 + 7] = 0x01;
		data[3 + 8] = 0x03;
		CHECK(pmc_pdu(NULL, &pmc, data, 14, out, sizeof out, 0) == 0, "a frame that ends at its opcode: none");
		CHECK(pmc_pdu(NULL, &pmc, data, 15, out, sizeof out, 0) == 42, "one byte more: answered");
	}
}

static void test_through_link(void)
{
	static struct oam_link l;
	static struct oam_org o;
	uint8_t f[OAM_MAX_FRAME];
	uint32_t n;

	fresh();
	link_state = 1;
	pmc_org(&o, &pmc);
	link_up(&l, &o, OUI_PMC);

	/* The loopback: a frame of its own first, then the answer. */
	hw.sends = 0;
	n = oam_put_hdr(f, olt_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, OAM_CODE_ORG);
	memcpy(f + n, (const uint8_t[]){ 0x00, 0x0c, 0xd5, OP(0x01, 0x00, 0x06, 0x00), 0, 0, 0, 1, 0, 0, 0, 2 }, 22);
	n = oam_pad(f, n + 22, OAM_MAX_FRAME);
	oam_link_rx(&l, f, n, 300);
	CHECK(hw.sends == 2 &&
	      !memcmp(hw.burst[0] + OAM_HDR_LEN, "\x00\x0c\xd5\xff\x00\x00\x00\x00\x00\x02\x00\x00\x08\x01\x00\x00\x80\x08\x01\x00\x00\x00", 22) &&
	      !memcmp(hw.burst[1] + OAM_HDR_LEN, "\x00\x0c\xd5\xa1\xa2\xa3\xa4\xa5\x01\x00\x01\x00\x06\x00\x00\x00\x00\x01\x00\x00\x00\x02", 22),
	      "the loopback: its event, then its answer");
	CHECK(!l.unknown_fresh && l.cnt.unknown_org == 0, "and it is no unknown organisation");
}

int main(void)
{
	test_sense();
	test_opcodes();
	test_through_link();
	if (failures) {
		fprintf(stderr, "epon_pmc_test: %d FAILED\n", failures);
		return 1;
	}
	printf("epon_pmc_test: ok\n");
	return 0;
}

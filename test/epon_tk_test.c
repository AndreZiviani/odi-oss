/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_tk_test.c -- the TK extended OAM of oamd (src/epon/oui/tk.c), on the
 * host.
 *
 * What it is held against first is what there is of real exchanges: every
 * request of the TK table of epon_pairs.c, the stock firmware's
 * entries and the ones from a KT line, is asked of tk.c, and the answer
 * must be the table's. The one difference let through is a single zero
 * byte at the end, either way: the stock table ends most answers with one
 * the ONT of the line does not send, and cuts one off the end of a few.
 * The table itself is pinned by checksums, so that what tk.c is held
 * against cannot change by accident.
 *
 * Then what no table can say: other attributes in one request, other
 * values, a read back of what was set, the places where the walk ends, and
 * what is left of a request that gets no answer.
 */
#include "oui/tk.h"
#include "epon_pairs.h"
#include "epon_oui_fixture.h"

static const uint8_t OUI_TK[3] = { 0x00, 0x0d, 0xb6 };

static struct tk tk;

static uint32_t ask_tk(const uint8_t *req, uint32_t n)
{
	return ask(tk_pdu, &tk, OUI_TK, req, n);
}

#define TK(...) ask_tk((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

static void fresh(void)
{
	tk_init(&tk, NULL, NULL, NULL);
}

static void fresh_noted(void)
{
	fresh();
	util_note(&tk.u, note_fn, NULL);
	note_n = 0;
}

/* ---- against the table --------------------------------------------------- */

/* The information answer has the address of the link in it (the table's is
 * 00:13:25:11:22:33), and the answer to the multicast request four bytes of
 * the request. */
static void prepare(const struct pair *e, uint8_t *req, unsigned *rn, const uint8_t *want)
{
	fresh();
	if (e->patch == PAIR_MAC) {
		tk_init(&tk, want + 74, NULL, NULL);
	} else if (e->patch == PAIR_ECHO) {
		req[(*rn)++] = 0x02;
		memcpy(req + *rn, want + 2, 4);
		*rn += 4;
	}
}

static void test_table(void)
{
	static const uint8_t zeros[16];
	struct table_result r;

	/* The first entry is filed in the stock firmware under sixteen zero
	 * bytes and here under the opcode alone (epon_pairs.c says
	 * why): with the sixteen zeros in its place the checksum is the
	 * stock table's. */
	table_pins(&pairs_tk, 60, 70, 0x1bd1bf85u, 0x8358b562u, zeros, 16);
	CHECK(!memcmp(pairs_tk.oui, OUI_TK, 3), "its OUI");
	CHECK(pairs_tk.entry[0].patch == PAIR_MAC && pair_hex_len(pairs_tk.entry[0].rsp) == 100 &&
	      pairs_tk.entry[1].patch == PAIR_ECHO,
	      "the two entries whose answer is not the same for every ONU");

	r = table_ask(&pairs_tk, prepare, ask_tk);
	CHECK(r.asked == 70, "70 requests in the table: 68 gets and sets, the information message, the multicast request");
	/* A zero short: the last value of entries 8, 10, 12 and 14
	 * (attribute d1) and of 22, 24, 26, 28 and 30 (bd), two bytes wide
	 * on the line and one in the stock table. */
	CHECK(r.same == 18 && r.zero_more == 43 && r.zero_less == 9,
	      "the answers of the table, a zero at the end apart");
}

/* ---- what a table cannot do ------------------------------------------------ */

static int traffic_calls, traffic_last;

static void traffic_fn(void *ctx, int on)
{
	(void)ctx;
	traffic_calls++;
	traffic_last = on;
}

static void test_tk(void)
{
	static const uint8_t fw[2] = { 0x12, 0x34 };
	uint32_t n;

	/* The get of the line the stock table is too short for: the seven
	 * attributes of a port and three more. Whatever the three are, that
	 * ONT answers 55 bytes, which is seven values and three times "no
	 * such attribute". */
	fresh();
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x02, 0x07, 0x00, 0x20, 0x07, 0x00, 0x5d,
	       0x07, 0x00, 0x5a, 0x07, 0x00, 0x4f, 0x07, 0x00, 0xa3, 0x07, 0x00, 0x1a,
	       0x07, 0x00, 0x47, 0x07, 0x00, 0xe0, 0x07, 0x00, 0xe1, 0x07, 0x00, 0xe2);
	CHECK(n == 3 + 55, "ten attributes of a port: 55 bytes, as on the line");
	CHECK(!memcmp(out + 3, "\x02\x06\x00\x03\x02\x00\x02\x07\x00\x20\x01\x24\x07\x00\x5d\x02\x00\x00", 18),
	      "it starts as the answer of the line does");
	CHECK(!memcmp(out + 3 + 43, "\x07\x00\xe0\x80\x07\x00\xe1\x80\x07\x00\xe2\x80", 12),
	      "an attribute it does not have reads 80, and the walk goes on");
	CHECK(tk.cnt.gets == 1 && tk.cnt.attrs == 7 && tk.cnt.unknown == 3, "counted");

	/* One attribute alone, and attributes in another order. */
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x04, 0x07, 0x00, 0x47);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x04, 0x07, 0x00, 0x47, 0x01, 0x01),
	      "one attribute of a port");
	n = TK(0x01, 0x07, 0x00, 0xd0, 0x07, 0x00, 0x83);
	CHECK(ANS_IS(n, 0x02, 0x07, 0x00, 0xd0, 0x01, 0x01, 0x07, 0x00, 0x83, 0x02, 0x7f, 0xbc),
	      "two attributes without an object");

	/* A counter is eight bytes; the two error counters say unsupported. */
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x84, 0x07, 0x00, 0x23);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x84, 0x08,
		     0, 0, 0, 0, 0, 0, 0, 0, 0x07, 0x00, 0x23, 0xa1), "a counter and an unsupported one");

	/* The firmware number and the name. */
	n = TK(0x01, 0x07, 0x00, 0x80);
	CHECK(ANS_IS(n, 0x02, 0x07, 0x00, 0x80, 0x02, 0x1a, 0x3c),
	      "the firmware number of the stock table, its four digits as one decimal number: 6716");
	tk_init(&tk, NULL, fw, "ONT-TEST");
	n = TK(0x01, 0x07, 0x00, 0x80, 0x07, 0x00, 0x81);
	CHECK(n == 3 + 1 + 6 + 68 && out[3 + 5] == 0x04 && out[3 + 6] == 0xd2 &&
	      out[3 + 10] == 0x40 && out[3 + 11] == 0x32 && out[3 + 12] == 0x80 &&
	      out[3 + 13] == 0 && out[3 + 74] == 0,
	      "the firmware number told (1234), and attribute 0081: the number of that chip, not the name");

	/* What was set is read back, an object at a time; a link that starts
	 * over forgets it. */
	fresh();
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x82, 0x02, 0x00, 0x08,
	       0x07, 0x00, 0xd0, 0x01, 0x00);
	CHECK(ANS_IS(n, 0x04, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x82, 0x80,
		     0x07, 0x00, 0xd0, 0x80), "a set of two attributes of port 1");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x82, 0x07, 0x00, 0xd0);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x82, 0x02, 0x00, 0x08,
		     0x07, 0x00, 0xd0, 0x01, 0x00), "port 1 reads them back");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x02, 0x07, 0x00, 0x82, 0x07, 0x00, 0xd0);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x02, 0x07, 0x00, 0x82, 0x02, 0x00, 0x00,
		     0x07, 0x00, 0xd0, 0x01, 0x00),
	      "port 2 has a limit of its own, and the learning mode is one for the ONU");
	tk_reset(NULL, &tk);
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x82);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x82, 0x02, 0x00, 0x00),
	      "after a reset of the link, as it started");
	/* A value of another width is answered 00, not 80, and not kept:
	 * without an object the limit is the one of the whole ONU, 67. */
	n = TK(0x03, 0x07, 0x00, 0x82, 0x03, 0x01, 0x02, 0x03);
	CHECK(ANS_IS(n, 0x04, 0x07, 0x00, 0x82, 0x00), "a set of another width is answered 00");
	n = TK(0x01, 0x07, 0x00, 0x82);
	CHECK(ANS_IS(n, 0x02, 0x07, 0x00, 0x82, 0x02, 0x00, 0x43), "and not kept");

	/* The multicast settings: set through action 0096, read through
	 * action 0097 of a set. */
	fresh();
	n = TK(0x03, 0x06, 0x00, 0x01, 0x04, 0, 0, 0, 0, 0x09, 0x00, 0x96, 0x0e, 0x02, 0x02, 0x04,
	       0x40, 0x01, 0x40, 0x01, 0x40, 0x01, 0x40, 0x01, 0x00, 0x01, 0x00);
	CHECK(ANS_IS(n, 0x04, 0x06, 0x00, 0x01, 0x04, 0, 0, 0, 0, 0x09, 0x00, 0x96, 0x80), "action 96");
	n = TK(0x03, 0x06, 0x00, 0x01, 0x04, 0, 0, 0, 0, 0x09, 0x00, 0x97, 0x80);
	CHECK(n == 3 + 27 && !memcmp(out + 3 + 12, "\x0e\x02\x02\x04\x40\x01\x40\x01\x40\x01\x40\x01\x00\x01\x00", 15),
	      "action 97 reads what action 96 set");

	/* The one set that does something, for who asked: user traffic on
	 * and off, and off when the link starts over. */
	fresh();
	n = TK(0x03, 0x06, 0x00, 0x01, 0x04, 0, 0, 0, 0, 0x09, 0x00, 0xa2, 0x80);
	CHECK(ANS_IS(n, 0x04, 0x06, 0x00, 0x01, 0x04, 0, 0, 0, 0, 0x09, 0x00, 0xa2, 0x80) &&
	      traffic_calls == 0, "enable traffic with nobody to tell: acknowledged");
	tk_traffic(&tk, traffic_fn, NULL);
	n = TK(0x03, 0x06, 0x00, 0x01, 0x04, 0, 0, 0, 0, 0x09, 0x00, 0xa2, 0x80);
	CHECK(ANS_IS(n, 0x04, 0x06, 0x00, 0x01, 0x04, 0, 0, 0, 0, 0x09, 0x00, 0xa2, 0x80) &&
	      traffic_calls == 1 && traffic_last == 1, "enable traffic: acknowledged and told");
	n = TK(0x03, 0x09, 0x00, 0xa3, 0x80);
	CHECK(ANS_IS(n, 0x04, 0x09, 0x00, 0xa3, 0x80) && traffic_calls == 2 && traffic_last == 0,
	      "disable traffic: told");
	n = TK(0x03, 0x07, 0x00, 0xa2, 0x02, 0x00, 0x01);
	CHECK(traffic_calls == 2, "the attribute of the same leaf is not the action");
	tk_reset(NULL, &tk);
	CHECK(traffic_calls == 3 && traffic_last == 0, "a link that starts over closes it");

	/* Where the walk ends. */
	fresh();
	n = TK(0x01, 0x00, 0x00, 0x00);
	CHECK(n == 0, "a get that starts with nothing is not answered");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x00);
	CHECK(n == 0, "nor an object with nothing behind it");
	n = TK(0x01, 0x06, 0x00, 0x77, 0x02, 0x00, 0x01, 0x07, 0x00, 0x47);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x77, 0x80), "an object it does not have ends the walk");
	n = TK(0x01, 0x07, 0x00, 0x47, 0x55, 0x12, 0x34, 0x07, 0x00, 0x47);
	CHECK(ANS_IS(n, 0x02, 0x07, 0x00, 0x47, 0x01, 0x01, 0x55, 0x34, 0x12, 0x80),
	      "a branch it does not have ends it too, its leaf the other way round");
	n = TK(0x03, 0x07, 0x00, 0x53, 0x80);
	CHECK(ANS_IS(n, 0x04, 0x07, 0x00, 0x53, 0x80, 0x04, 0x00, 0x00, 0x80),
	      "a set of an attribute without a value: what the line gets");
	n = TK(0x03, 0x09, 0x00, 0xa2, 0x80, 0x07, 0x00, 0x82, 0x02, 0x00, 0x01);
	CHECK(ANS_IS(n, 0x04, 0x09, 0x00, 0xa2, 0x80), "an action without a value ends the walk, nothing behind it");
	n = TK(0x03, 0x07, 0x00, 0x82, 0x40, 0x00);
	CHECK(ANS_IS(n, 0x04, 0x07, 0x00, 0x82, 0x00), "a value longer than the frame: a width it does not take, and the walk ends");

	/* An opcode that ONT does not take: nothing. */
	{
		uint32_t before = tk.u.unanswered;

		n = TK(0x09, 0x01, 0x02);
		CHECK(n == 0 && tk.u.unanswered == before + 1, "an opcode above 06 gets no answer");
		n = TK(0x02, 0x07, 0x00, 0x47);
		CHECK(n == 0 && tk.u.unanswered == before + 2, "nor does what is an answer itself");
	}

	/* The longest answer there is room for, and no more. */
	{
		uint8_t req[1200];
		unsigned k;

		req[0] = 0x01;
		for (k = 0; k < 399; k++) {
			req[1 + 3 * k] = 0x07;
			req[2 + 3 * k] = 0x00;
			req[3 + 3 * k] = 0x81;
		}
		n = ask_tk(req, sizeof req - 2);
		CHECK(n > 1000 && n <= 1496, "a request for more than fits is answered as far as it fits");
		CHECK((n - 4) % 68 == 0, "in whole descriptors");
	}
}

/* With the tables behind: what this file passes on is answered there, or
 * counted there as unanswered. */
/* What is neither a get nor a set: the information message, the multicast
 * request, and the record of what got no answer. */
static void test_others(void)
{
	static const uint8_t fw[2] = { 0x12, 0x34 };
	static const char long_name[] =
		"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdefXYZ";
	char line[256];
	uint8_t d[1500];
	uint32_t n;

	tk_init(&tk, mac, NULL, NULL);

	/* The information message of an OLT: answered with this ONU's own. */
	n = TK(0x00, 0x01, 0x02, 0x00, 0x0d, 0xb6, 0x37, 0x12, 0x00, 0x01);
	CHECK(n == 103 && !memcmp(out, "\x00\x0d\xb6\x00\x67\x16\x00\x13\x25\x80\x32\x80\x32" "4GEONU\0", 20),
	      "the information answer: the OUI and 100 bytes, the number and the name of the stock firmware");
	CHECK(!memcmp(out + 3 + 74, mac, 6), "bytes 74 to 79 are the MAC address of the link");
	CHECK(!memcmp(out + 3 + 80, "\x01\x05\x08\x08\x00\x08\x08\0\0\0\0\0\x02\x03\xd8\x04\x00\x00\x80\x32", 20),
	      "one link, four ports and one, the queues, the chip");
	n = TK(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
	CHECK(n == 103, "sixteen zeros, which the stock table files it under, are an information message too");
	/* What the ONU calls itself in it. */
	tk_init(&tk, mac, fw, NULL);
	n = TK(0x00, 0, 0, 0);
	CHECK(n == 103 && out[3 + 1] == 0x12 && out[3 + 2] == 0x34 && !memcmp(out + 3 + 10, "4GEONU\0", 7),
	      "a firmware number alone leaves the name");
	tk_init(&tk, mac, NULL, "ONT-TEST");
	n = TK(0x00, 0, 0, 0);
	CHECK(n == 103 && out[3 + 2] == 0x16 && !memcmp(out + 3 + 10, "ONT-TEST\0\0\0\0", 12) && out[3 + 73] == 0 &&
	      !memcmp(out + 3 + 74, mac, 6) && out[3 + 80] == 0x01,
	      "the name told, NUL filled to its 64 bytes, the MAC behind it untouched");
	tk_init(&tk, mac, NULL, long_name);
	n = TK(0x00, 0, 0, 0);
	CHECK(n == 103 && !memcmp(out + 3 + 10, long_name, 63) && out[3 + 73] == 0 && !memcmp(out + 3 + 74, mac, 6),
	      "a name too long is cut at 63, the MAC still in place");
	tk_init(&tk, mac, NULL, "");
	n = TK(0x00, 0, 0, 0);
	CHECK(n == 103 && out[3 + 10] == 0 && out[3 + 11] == 0, "an empty name is an empty name");
	/* An answer is never longer than the room. */
	memset(d, 0, sizeof d);
	memcpy(d, OUI_TK, 3);
	tk_init(&tk, mac, NULL, NULL);
	CHECK(tk_pdu(NULL, &tk, d, 42, out, 102, 0) == 0 && tk.u.unanswered == 1, "an answer that does not fit is not sent");
	CHECK(tk_pdu(NULL, &tk, d, 42, out, 103, 0) == 103 && tk.cnt.others == 1, "one that just fits is");
	CHECK(tk_pdu(NULL, &tk, d, 2, out, 1496, 0) == 0 && tk.u.unanswered == 1, "a payload shorter than an OUI is nothing at all");

	/* The multicast request, under either of its opcodes: four of its
	 * own bytes come back. */
	tk_init(&tk, mac, NULL, NULL);
	n = TK(0x06, 0x02, 0x7f, 0xff, 0x00, 0x22);
	CHECK(ANS_IS(n, 0x07, 0x01, 0x7f, 0xff, 0x00, 0x22), "opcode 06, as the trace has it");
	n = TK(0x05, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66);
	CHECK(ANS_IS(n, 0x07, 0x01, 0x22, 0x33, 0x44, 0x55), "opcode 05 the same");
	d[3] = 0x06;
	d[4] = 0x11;
	d[5] = 0x22;
	n = tk_pdu(NULL, &tk, d, 6, out, 1496, 0);
	CHECK(n == 9 && !memcmp(out + 3, "\x07\x01\x22\0\0\0", 6), "a request cut short: zeros for what it does not have");
	CHECK(tk.cnt.others == 3 && tk.u.unanswered == 0, "three answered, none left");

	/* A get is not theirs. */
	n = TK(0x01, 0x07, 0x00, 0x47);
	CHECK(ANS_IS(n, 0x02, 0x07, 0x00, 0x47, 0x01, 0x01) && tk.cnt.others == 3, "a get: counted as a get");

	/* What gets no answer is counted, kept, and told in a line, once. */
	CHECK(!util_unanswered_line(&tk.u, line, sizeof line), "nothing to report");
	n = TK(0x08, 0x01, 0x02, 0x03);
	CHECK(n == 0 && tk.u.unanswered == 1 && tk.u.last_len == 39 && tk.u.last[0] == 0x08 && !tk.u.last_cut,
	      "an opcode nobody answers is counted and kept, the padding of its frame with it");
	CHECK(util_unanswered_line(&tk.u, line, sizeof line) && !strncmp(line, "tk request not answered: 08 01 02 03 00", 39),
	      "and named in a line");
	CHECK(!util_unanswered_line(&tk.u, line, sizeof line), "once");
	memset(d + 3, 0x5a, 100);
	d[3] = 0x09;
	n = tk_pdu(NULL, &tk, d, 103, out, 1496, 0);
	CHECK(n == 0 && tk.u.last_len == UTIL_KEEP && tk.u.last_cut, "a long request is kept cut");
	CHECK(util_unanswered_line(&tk.u, line, sizeof line) &&
	      strlen(line) == strlen("tk request not answered:") + 3 * UTIL_KEEP + 3 &&
	      !strcmp(line + strlen(line) - 3, " .."), "and the line says it is");
	CHECK(util_unanswered_line(&tk.u, line, 8) == 0, "nothing new: nothing, whatever the buffer");

	/* The link that starts over keeps the record: it is of the line,
	 * not of a registration. */
	tk_reset(NULL, &tk);
	CHECK(tk.u.unanswered == 2 && tk.u.last_len, "a restart keeps what went unanswered");
}

/* ---- through a link -------------------------------------------------------- */

static void test_link(void)
{
	static struct oam_link l;
	static struct oam_org o;
	struct oam_info local;
	uint8_t f[OAM_MAX_FRAME];
	unsigned before;
	uint32_t n;

	tk_init(&tk, mac, NULL, NULL);
	tk_org(&o, &tk);
	local = link_start(&l, &o);
	link_discover(&l, OUI_TK, &local);

	/* A get of the session of a KT line. */
	n = olt_org(f, (const uint8_t[]){ 0x00, 0x0d, 0xb6, 0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01,
					  0x07, 0x00, 0x47, 0x07, 0x00, 0xe0 }, 16);
	before = hw.sends;
	oam_link_rx(&l, f, n, 1100);
	CHECK(hw.sends == before + 1 && hw.frame[OAM_OFF_CODE] == OAM_CODE_ORG &&
	      !memcmp(hw.frame + OAM_HDR_LEN, "\x00\x0d\xb6\x02\x06\x00\x03\x02\x00\x01\x07\x00\x47\x01\x01\x07\x00\xe0\x80", 19),
	      "a get through the link, an unknown attribute in it");
	n = olt_org(f, (const uint8_t[]){ 0x00, 0x0d, 0xb6, 0x00, 0x00, 0x00 }, 6);
	oam_link_rx(&l, f, n, 1200);
	CHECK(hw.len == OAM_HDR_LEN + 103 && !memcmp(hw.frame + OAM_HDR_LEN + 3 + 74, mac, 6),
	      "the information message through the link");

	/* What the OLT set goes when the link starts over. */
	n = olt_org(f, (const uint8_t[]){ 0x00, 0x0d, 0xb6, 0x03, 0x07, 0x00, 0xd0, 0x01, 0x00 }, 9);
	oam_link_rx(&l, f, n, 1300);
	CHECK(tk.learn_mode == 0 && tk.set[0].used, "a set through the link is kept");
	oam_link_restart(&l, 1400);
	CHECK(tk.learn_mode == 1 && !tk.set[0].used, "a restart of the link forgets it");
}

static void test_org(void)
{
	struct oam_org o;

	tk_org(&o, &tk);
	CHECK(!memcmp(o.oui, OUI_TK, 3) && !strcmp(o.name, "tk") && o.pdu == tk_pdu &&
	      o.reset == tk_reset && o.priv == &tk && !o.info && !o.tick, "the TK extension");
}

/* ---- what the OLT set: kept as that ONT keeps it, and told in a line ---- */

static void test_readback(void)
{
	char line[UTIL_LINE_MAX];
	uint32_t n;

	/* The downstream limit: the first shaper of a set is what a get
	 * reads, a place a port, the whole ONU (port 16) in one of its own. */
	fresh_noted();
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x10, 0x07, 0x00, 0xb8, 0x10, 0x1f, 0x00, 0x01,
	       0x00, 0x00, 0x0f, 0x42, 0x40, 0x40, 0x00, 0x00, 0x04, 0x08, 0x04, 0x02, 0x01);
	CHECK(ANS_IS(n, 0x04, 0x06, 0x00, 0x03, 0x02, 0x00, 0x10, 0x07, 0x00, 0xb8, 0x80), "set the shaper of the ONU");
	CHECK(note_n == 1 && noted("OLT set, not applied: TK 07/00b8 whole ONU downstream rate limit: kbit/s 1000000") &&
	      noted("burst 16384") && noted("traffic type 0x1f"), "and a line says what it asked for");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x10, 0x07, 0x00, 0xb8);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x10, 0x07, 0x00, 0xb8, 0x0d, 0x1f, 0x00, 0x01,
		     0x00, 0x00, 0x0f, 0x42, 0x40, 0x40, 0x00, 0x01, 0x04, 0x08, 0x07, 0x00, 0xb8, 0x80),
	      "a get reads it: the units 0, one shaper, one algorithm, whatever was sent");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xb8);
	CHECK(n == 3 + 28 && out[3 + 11] == 0x00 && out[3 + 13] == 0x01 && out[3 + 21] == 0x01 &&
	      out[3 + 27] == 0x80, "port 1 still reads what it started with");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x09, 0x07, 0x00, 0xb8);
	CHECK(n == 3 + 28 && out[3 + 10] == 0x0d && out[3 + 27] == 0xa0, "a port there is none of: zeros, and a0");
	/* The same set again says nothing; another value does. */
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x10, 0x07, 0x00, 0xb8, 0x10, 0x1f, 0x00, 0x01,
	       0x00, 0x00, 0x0f, 0x42, 0x40, 0x40, 0x00, 0x00, 0x04, 0x08, 0x04, 0x02, 0x01);
	CHECK(note_n == 1, "the same value set again: no second line");
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x10, 0x07, 0x00, 0xb8, 0x10, 0x1f, 0x00, 0x01,
	       0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x04, 0x08, 0x04, 0x02, 0x01);
	CHECK(note_n == 2 && noted("downstream rate limit: none (rate 0)"), "another value: a line");
	CHECK(util_set_line(&tk.u, 0, line, sizeof line) && strstr(line, "TK 07/00b8 whole ONU downstream rate limit: none") &&
	      !util_set_line(&tk.u, 1, line, sizeof line), "the status lists it once, with its last value");
	CHECK(tk.u.noted == 2 && tk.u.unseen == 0, "counted");

	/* The upstream limit is written for port 1 when the whole ONU is
	 * named, as that ONT does it. */
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x10, 0x07, 0x00, 0xb9, 0x07, 0x00, 0x01, 0x1f,
	       0x00, 0x01, 0x86, 0xa0);
	CHECK(noted("TK 07/00b9 whole ONU upstream rate limit: kbit/s 100000"), "the policer in words");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xb9);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xb9, 0x07, 0x00, 0x01, 0x1f,
		     0x00, 0x01, 0x86, 0xa0, 0x07, 0x00, 0xb9, 0x80), "read from port 1");
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x02, 0x07, 0x00, 0xb9, 0x03, 0x00, 0x01, 0x1f);
	CHECK(noted("port 2 upstream rate limit: no rate given"), "a policer without its rate, as the line sends it");

	/* VLANs: the default VLAN, and members that make the policy read 3. */
	fresh_noted();
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xbc, 0x06, 0x00, 0x00, 0x03, 0x03,
	       0x00, 0x64, 0x07, 0x00, 0xbd, 0x09, 0x00, 0x01, 0x00, 0x64, 0x00, 0x64, 0x00, 0x02, 0x00,
	       0x07, 0x00, 0xbd, 0x09, 0x00, 0x01, 0x00, 0xc8, 0x00, 0xc8, 0x00, 0x01, 0x00);
	CHECK(n == 3 + 19 && out[3 + 10] == 0x80 && out[3 + 14] == 0x80 && out[3 + 18] == 0x80, "a policy and two members set");
	CHECK(noted("TK 07/00bc port 1 VLAN policy: default VLAN 100 ingress policy 3 egress policy 3") &&
	      noted("TK 07/00bd port 1 VLAN members: VLAN 100 tagged") &&
	      noted("TK 07/00bd port 1 #2 VLAN members: VLAN 200 untagged"), "in words, a line a member");
	CHECK(note_n == 3 && util_set_line(&tk.u, 2, line, sizeof line) && strstr(line, "#2 VLAN members: VLAN 200") &&
	      !util_set_line(&tk.u, 3, line, sizeof line), "and a place a member in the status");
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xbc, 0x06, 0x00, 0x00, 0x03, 0x03,
	       0x00, 0x64, 0x07, 0x00, 0xbd, 0x09, 0x00, 0x01, 0x00, 0x64, 0x00, 0x64, 0x00, 0x02, 0x00,
	       0x07, 0x00, 0xbd, 0x09, 0x00, 0x01, 0x00, 0xc8, 0x00, 0xc8, 0x00, 0x01, 0x00);
	CHECK(note_n == 3, "the same request again: no line");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xbc, 0x07, 0x00, 0xbd);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xbc, 0x06, 0x00, 0x00, 0x03, 0x00,
		     0x00, 0x64, 0x07, 0x00, 0xbd, 0x09, 0x00, 0x01, 0x00, 0x64, 0x00, 0x64, 0x00, 0x02, 0x00,
		     0x07, 0x00, 0xbd, 0x09, 0x00, 0x01, 0x00, 0xc8, 0x00, 0xc8, 0x00, 0x01, 0x00),
	      "read back: policy 3, the default VLAN, a descriptor a member");
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xbd, 0x02, 0x00, 0x00);
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xbc, 0x07, 0x00, 0xbd);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0xbc, 0x06, 0x00, 0x00, 0x00, 0x00,
		     0x00, 0x64, 0x07, 0x00, 0xbd, 0x02, 0x00, 0x00), "a count of none removes them all");
	n = TK(0x03, 0x07, 0x00, 0xbc, 0x05, 1, 2, 3, 4, 5);
	CHECK(ANS_IS(n, 0x04, 0x07, 0x00, 0xbc, 0x00), "a policy of another width: 00");
	n = TK(0x03, 0x07, 0x00, 0xbd, 0x04, 1, 2, 3, 4);
	CHECK(ANS_IS(n, 0x04, 0x07, 0x00, 0xbd, 0x00), "members of another width: 00");

	/* The bridge mode, the report threshold, the age, the OAM rate. */
	fresh_noted();
	n = TK(0x03, 0x07, 0x00, 0xc3, 0x01, 0x02, 0x07, 0x00, 0xa8, 0x04, 0x07, 0xac, 0x00, 0x00,
	       0x07, 0x00, 0x83, 0x02, 0x01, 0x2c, 0x09, 0x00, 0xa6, 0x02, 0x03, 0x0a);
	CHECK(n == 3 + 17, "four sets");
	CHECK(noted("bridge mode: mode 2 (loop detection off, spanning tree on)") &&
	      noted("report threshold: threshold 1964") && noted("address age time: value 300") &&
	      noted("TK 09/00a6 OAM rate: min 3 max 10"), "each in words");
	n = TK(0x01, 0x07, 0x00, 0xc3, 0x07, 0x00, 0xa8, 0x07, 0x00, 0x83);
	CHECK(ANS_IS(n, 0x02, 0x07, 0x00, 0xc3, 0x01, 0x02, 0x07, 0x00, 0xa8, 0x04, 0x00, 0x00, 0x1f, 0x80,
		     0x07, 0x00, 0xa8, 0x80, 0x07, 0x00, 0x83, 0x02, 0x01, 0x2c),
	      "read back; a threshold that small reads as 8064");
	n = TK(0x03, 0x07, 0x00, 0xc3, 0x01, 0x00);
	n = TK(0x01, 0x07, 0x00, 0xc3);
	CHECK(ANS_IS(n, 0x02, 0x07, 0x00, 0xc3, 0x01, 0x03), "mode 0 is mode 3");
	n = TK(0x03, 0x07, 0x00, 0xa8, 0x02, 0x07, 0xac, 0x09, 0x00, 0xa6, 0x01, 0x03, 0x07, 0x00, 0x83, 0x01, 0x05);
	CHECK(ANS_IS(n, 0x04, 0x07, 0x00, 0xa8, 0x00, 0x09, 0x00, 0xa6, 0x00, 0x07, 0x00, 0x83, 0x00),
	      "each of another width: 00");
	n = TK(0x03, 0x07, 0x00, 0xa2, 0x02, 0x00, 0x05);
	n = TK(0x01, 0x07, 0x00, 0xa2);
	CHECK(ANS_IS(n, 0x02, 0x07, 0x00, 0xa2, 0x02, 0x00, 0x00) && noted("encryption key expiry: value 5"),
	      "the key expiry is told and reads 0 all the same");

	/* A port: autonegotiation, flow control, and the link. */
	fresh_noted();
	util_hw(&tk.u, stats_fn, link_fn, NULL);
	link_state = 1;
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x09, 0x00, 0x0c, 0x01, 0x01,
	       0x07, 0x00, 0x53, 0x02, 0x01, 0x38, 0x07, 0x00, 0x1a, 0x01, 0x00);
	CHECK(noted("port 1 autonegotiation: off") && noted("advertised technology: PAUSE (flow control on)") &&
	      noted("port 1 port enable: down"), "three sets of a port in words");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x4f, 0x07, 0x00, 0x5d, 0x07, 0x00, 0x1a,
	       0x07, 0x00, 0x47);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x4f, 0x01, 0x01, 0x07, 0x00, 0x5d,
		     0x02, 0x01, 0x38, 0x07, 0x00, 0x1a, 0x01, 0x00, 0x07, 0x00, 0x47, 0x01, 0x03),
	      "read back, and the first port has the link of the user port");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x02, 0x07, 0x00, 0x4f, 0x07, 0x00, 0x47);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x02, 0x07, 0x00, 0x4f, 0x01, 0x02, 0x07, 0x00, 0x47, 0x01, 0x01),
	      "the second port is as it started and has no link");
	link_state = 0;
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x47);
	CHECK(out[3 + 11] == 0x01, "no link on the user port: 1");
	n = TK(0x03, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x53, 0x02, 0x00, 0x19);
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x53, 0x07, 0x00, 0x5d);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x53, 0x02, 0x00, 0x19,
		     0x07, 0x00, 0x53, 0x80, 0x07, 0x00, 0x5d, 0x02, 0x00, 0x00),
	      "a forced speed is read back, and takes the flow control with it");

	/* The actions that answer more than 80. */
	fresh_noted();
	n = TK(0x03, 0x09, 0x00, 0x96, 0x0e, 0x03, 0x02, 0x04, 0x40, 0x01, 0x40, 0x02, 0x40, 0x03, 0x40, 0x04,
	       0x00, 0x01, 0x00, 0x09, 0x00, 0x97, 0x80);
	CHECK(ANS_IS(n, 0x04, 0x09, 0x00, 0x96, 0x80, 0x09, 0x00, 0x97, 0x0e, 0x03, 0x02, 0x04, 0x40, 0x01,
		     0x40, 0x02, 0x40, 0x03, 0x40, 0x04, 0x00, 0x01, 0x00),
	      "the multicast settings set and read: the groups of the first port for all four");
	CHECK(noted("multicast settings: robustness 3 last member queries 2 ports 4, groups/queue a port 64/1 64/2"),
	      "in words");
	n = TK(0x03, 0x09, 0x00, 0x98, 0x80);
	CHECK(ANS_IS(n, 0x04, 0x09, 0x00, 0x98, 0x01, 0x00), "the multicast groups: none");
	n = TK(0x03, 0x09, 0x00, 0xa1, 0x0a, 0x01, 1, 2, 3, 4, 5, 6, 0x07, 0x02, 0x00);
	CHECK(ANS_IS(n, 0x04, 0x09, 0x00, 0xa1, 0x80, 0x09, 0xa1, 0x00, 0x80),
	      "a rule: done, and the descriptor again with its leaf the other way round");
	CHECK(noted("TK 09/00a1 add a rule: direction 1 precedence 7 action 2 clauses 0"), "in words");
	/* An order has its line every time. */
	note_n = 0;
	n = TK(0x03, 0x09, 0x00, 0x87, 0x00);
	n = TK(0x03, 0x09, 0x00, 0x87, 0x00);
	n = TK(0x03, 0x09, 0x00, 0x88, 0x00, 0x09, 0x00, 0x8c, 0x08, 0, 0, 0, 0x04, 0, 0, 0, 0);
	CHECK(note_n == 4 && noted("reset the ONU") && noted("clear the statistics") &&
	      noted("set output pins: mask 0x00000004 value 0x00000000 (laser off)"),
	      "a reset asked twice is told twice, and nothing is done about either");
	/* A leaf that ONT has no setting behind is told as it came. */
	n = TK(0x03, 0x07, 0x00, 0xd7, 0x01, 0x02);
	CHECK(noted("TK 07/00d7 (no setting of the ONT): value 02"), "a set of a leaf it does not have");
	n = TK(0x03, 0x06, 0x00, 0x82, 0x02, 0x00, 0x00, 0x07, 0x00, 0x0f, 0x02, 0xea, 0x60,
	       0x06, 0x00, 0x01, 0x04, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0xa3, 0x00);
	CHECK(noted("TK 07/000f bridge (no setting of the ONT): value ea 60") && noted("TK 09/00a3 ONU disable user traffic"),
	      "the object in words");
	n = TK(0x03, 0x07, 0x00, 0xbb, 0x15, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20);
	CHECK(noted("value 00 01 02 03 04 05 06 07 08 09 0a 0b 0c 0d 0e 0f ... (21 bytes)"), "a long value: its first sixteen bytes");

	/* The record is forgotten with the link. */
	tk_reset(NULL, &tk);
	CHECK(!util_set_line(&tk.u, 0, line, sizeof line), "a link that starts over forgets what was set");
}

static void test_stats(void)
{
	uint32_t n;

	fresh();
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x00, 0x07, 0x00, 0x02, 0x07, 0x00, 0x95);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x00, 0x07, 0x00, 0x02, 0x08, 0, 0, 0, 0, 0, 0, 0, 0,
		     0x07, 0x00, 0x95, 0xa1), "nothing to read them from: zeros; a counter it does not have: a1");
	util_hw(&tk.u, stats_fn, link_fn, NULL);
	stats_calls = 0;
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x00, 0x07, 0x00, 0x02, 0x07, 0x00, 0x05, 0x07, 0x00, 0x08,
	       0x07, 0x00, 0x03, 0x07, 0x00, 0x8d, 0x07, 0x00, 0x89, 0x07, 0x00, 0x10);
	CHECK(n == 3 + 7 + 7 * 12 && stats_calls == 1 && stats_pon == 1, "the PON port: read once for the request");
	CHECK(out[3 + 10] == 0x08 && out[3 + 18] == 123, "frames sent: unicast, multicast and broadcast together");
	CHECK(out[3 + 29] == (1230 >> 8) && out[3 + 30] == (1230 & 0xff), "frames received the same");
	CHECK(!memcmp(out + 3 + 35, "\x00\x00\x00\x12\x34\x56\x78\x9a", 8), "octets: eight bytes");
	CHECK(out[3 + 54] == 0, "no collisions on the PON side");
	CHECK(out[3 + 66] == 0, "nor frames longer than 1518");
	CHECK(out[3 + 78] == 52, "a size class");
	CHECK(out[3 + 90] == 0, "a number of the range that is no counter reads 0");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x03, 0x07, 0x00, 0x8d, 0x07, 0x00, 0x94);
	CHECK(stats_pon == 0 && out[3 + 18] == 11 && out[3 + 30] == 56 && out[3 + 42] == 46,
	      "the user port: its collisions and its long frames");
	stats_calls = 0;
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x03, 0x07, 0x00, 0x02);
	CHECK(stats_calls == 0 && out[3 + 10] == 0x08 && out[3 + 18] == 0, "a port this stick does not have counts nothing");
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x09, 0x07, 0x00, 0x02);
	CHECK(ANS_IS(n, 0x02, 0x06, 0x00, 0x03, 0x02, 0x00, 0x09, 0x07, 0x00, 0x02, 0xa0), "a port that ONT does not have: a0");
	/* The counters of the first port asked for serve the whole request. */
	stats_calls = 0;
	n = TK(0x01, 0x06, 0x00, 0x03, 0x02, 0x00, 0x00, 0x07, 0x00, 0x02,
	       0x06, 0x00, 0x03, 0x02, 0x00, 0x01, 0x07, 0x00, 0x03);
	CHECK(stats_calls == 1 && stats_pon == 1, "one read a request, as that ONT reads");
}

int main(void)
{
	test_table();
	test_tk();
	test_readback();
	test_stats();
	test_others();
	test_link();
	test_org();
	if (failures) {
		fprintf(stderr, "epon_tk_test: %d FAILED\n", failures);
		return 1;
	}
	printf("epon_tk_test: ok\n");
	return 0;
}

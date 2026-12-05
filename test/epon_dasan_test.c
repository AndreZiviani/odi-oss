/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_dasan_test.c -- Dasan OAM, the organisation extension 00:D0:CB
 * (src/epon/oui/dasan.c), on the host: every flag the ONT of a KT line has
 * under it, what a set leaves in the log and the status, the firmware
 * image that is counted and dropped, and the frames that go out beside an
 * answer, through a link.
 */
#include "oui/dasan.h"
#include "epon_oui_fixture.h"

/* The counters of the user port, and the LLID of the link. */
static int dasan_stats_fn(void *ctx, int pon, struct port_stats *s)
{
	(void)ctx;
	if (pon)
		return -1;
	s->rx_octets = 0x0000000122334455ULL;
	s->rx_uc = 10;
	s->rx_bc = 11;
	s->rx_mc = 12;
	s->tx_octets = 0x66;
	s->tx_uc = 20;
	s->tx_bc = 21;
	s->tx_mc = 22;
	s->rx_undersize = 30;
	s->rx_oversize = 31;
	s->rx_fcs = 32;
	return 0;
}

static int llid_now;
static int llid_fn(void *ctx) { (void)ctx; return llid_now; }

static const uint8_t OUI_DASAN[3] = { 0x00, 0xd0, 0xcb };
static struct dasan dasan;

static uint32_t ask_dasan(const uint8_t *req, uint32_t n)
{
	return ask(dasan_pdu, &dasan, OUI_DASAN, req, n);
}

#define DASAN(...) ask_dasan((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

/* The extension afresh, with what the rest of the daemon gives it. */
static void start(const char *name, int image_refuse)
{
	dasan_init(&dasan, NULL, name, image_refuse);
	util_note(&dasan.u, note_fn, NULL);
	util_hw(&dasan.u, dasan_stats_fn, link_fn, NULL);
	dasan_llid(&dasan, llid_fn, NULL);
}

static void fresh(void)
{
	start("ONT-MODEL-TEST", 0);
	note_n = 0;
	link_state = 0;
	llid_now = 0;
}

static void test_flags(void)
{
	char line[UTIL_LINE_MAX];
	uint32_t n;

	fresh();
	/* The gets. */
	n = DASAN(0x09, 0x0f);
	CHECK(n == 5 && STARTS(0x09, 0x0f), "090f: the flag again");
	n = DASAN(0x09, 0x0a);
	CHECK(n == 12 && STARTS(0x09, 0x0a, 0, 0, 0, 0, 0, 0, 0), "090a: seven zeros");
	n = DASAN(0x09, 0x07);
	CHECK(n == 41 && STARTS(0x09, 0x07, 0x00, 0x00, 0x01, 0x00, '6', '.', '7', ' ', '#', '1', '6', 0, 0, 0, 0, 0, 0, 0, 0, 0,
				'0', '.', '0', ' ', '#', '0', '0', 0), "0907: the version of two slots, the second none");
	n = DASAN(0x09, 0x00);
	CHECK(n == 63 + 14 && STARTS(0x09, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00, 0x00, 0x20, 'O', 'N', 'T', '-') &&
	      !memcmp(out + 13, "ONT-MODEL-TEST version 6.7 #16", 30) && out[43] == 0 && out[76] == 0,
	      "0900: the name, the version in words, and 34 zeros");
	llid_now = 0x21;
	link_state = 1;
	n = DASAN(0x02, 0x01);
	CHECK(n == 41 && STARTS(0x03, 0x00, 0x00, 0x21, 0xf0, 0x00, 0x00, 0x00, 0x02, 0x06, 0x00, 0x1a, 0x05,
				0x00, 0x01, 0x03, 0xe8, 0x01, 0x01, 0x00, 0x00, 0x0a, 0x01, 0x02, 0x00, 0x00, 0x0a, 0x01,
				0x03, 0x00, 0x00, 0x0a, 0x01, 0x04, 0x0a, 0x00, 0x00, 0x01),
	      "0201: answered under 0300, the LLID, and five ports: the first has the link of the host port");
	n = DASAN(0x09, 0x01);
	CHECK(n == 92 && STARTS(0x09, 0x01, 0x00, 0x21, 0xf0, 0x00, 0x00, 0x00, 0x03, 0, 0, 0, 30, 0, 0, 0, 31, 0, 0, 0, 0,
				0, 0, 0, 0, 0, 0, 0, 32), "0901 without a link to send on: the third frame, the errors of the first port");
	n = DASAN(0x09, 0x55);
	CHECK(n == 0 && dasan.unknown == 1, "a flag that ONT does not have: nothing");
	llid_now = 0;

	/* The sets: silence, and a line. */
	n = DASAN(0x09, 0x0d, 0x00, 0x01, 0x00, 0x01, 0x86, 0xa0);
	CHECK(n == 0 && note_n == 1 && noted("OLT set, not applied: Dasan flag 090d rate limit of the user port: on bandwidth 100000"),
	      "090d: no answer, told");
	n = DASAN(0x09, 0x0d, 0x00, 0x01, 0x00, 0x01, 0x86, 0xa0);
	CHECK(note_n == 1, "the same again: no line");
	n = DASAN(0x00, 0x13, 0, 0, 0, 0, 0, 0, 0, 0, 0x01, 0x01, 0x01, 0x00, 0, 0, 0, 5, 0, 0, 0, 60);
	CHECK(noted("flag 0013 loop detection: on block 1 send 1 OLT address 0 send period s 5 block time s 60"), "0013");
	n = DASAN(0x00, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
	       0x00, 0x01, 0x01, 0x00, 0x00, 0x64, 0x00, 0x01, 0x00, 0x00);
	CHECK(noted("flag 0001 port settings: ports 2: port 0 up autonegotiation hosts 8; port 1 down 100 full hosts 0"), "0001");
	n = DASAN(0x00, 0x02, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x01, 0x00, 0x64, 0x00, 0x00, 0x00, 0xc8, 0x00, 0x64);
	CHECK(noted("flag 0002 port VLANs: ports 1: port 0 VLAN 100 flag 0x0001 VLAN 200 flag 0x0000 default VLAN 100"), "0002");
	n = DASAN(0x00, 0x11, 0x00, 0x01, 0x00, 0x14, 0x00, 0x0f, 0x00, 0x02);
	CHECK(noted("flag 0011 spanning tree: on max age 20 forward delay 15 hello time 2"), "0011");
	n = DASAN(0x09, 0x03, 0x01, 0x10);
	CHECK(noted("flag 0903 multicast channels: on at most 16"), "0903");
	n = DASAN(0x09, 0x04, 0x0f);
	CHECK(noted("flag 0904 multicast filter: ports 0x0f"), "0904");
	n = DASAN(0x00, 0x15, 0x00, 0x21, 0x00, 0x0f);
	CHECK(noted("flag 0015 port isolation: on ports 0x000f"), "0015");
	n = DASAN(0x08, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0x02, 0, 0, 0, 1, 0, 0, 0, 3, 0, 0, 0, 4, 10, 1, 2, 3, 0x00, 0x50, 0x05);
	CHECK(noted("flag 0802 address rule: action 2 direction 1 qualifier 3 address kind 4 10.1.2.3 port 80 priority 5"), "0802");
	n = DASAN(0x08, 0x00, 0x00, 0x01, 0xaa);
	CHECK(noted("flag 0800 (no setting of the ONT): value 00 01 aa"), "0800: as it came");
	/* Orders. */
	note_n = 0;
	n = DASAN(0x09, 0x02);
	n = DASAN(0x09, 0x02);
	n = DASAN(0x00, 0x12, 0x00, 0x05);
	n = DASAN(0x00, 0x14, 0, 0, 0, 0, 0, 0, 0, 0);
	CHECK(note_n == 4 && noted("flag 0902 clear the statistics") && noted("flag 0012 laser off: seconds 10") &&
	      noted("flag 0014 release the ports a loop blocked") && dasan.silent == 15, "orders are told every time, and not done");
	CHECK(util_set_line(&dasan.u, 0, line, sizeof line) && strstr(line, "Dasan flag 090d rate limit"), "the status lists what was set");
}

static void test_image(void)
{
	uint32_t n;

	fresh();
	/* A block before any start: nothing. */
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x20, 0x00, 0x05, 0x78);
	CHECK(n == 0 && dasan.image_blocks == 0, "a block without a start: dropped");
	/* The start with its size, three blocks, the end. */
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x00, 0x0b, 0xb8);
	CHECK(n == 0 && noted("Dasan firmware download: bytes announced 3000, will be received and dropped"),
	      "the start: silence, and a line");
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x20, 0x00, 0x05, 0x78, 'x', 'y');
	CHECK(n == 0, "a block of 1400: silence");
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x20, 0x00, 0x10, 0x00);
	CHECK(n == 15 && STARTS(0x00, 0x34, 0x00, 0x00, 0x20, 0, 0, 0, 0, 0, 0, 0), "a block of more than 1400: code 2, not counted");
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x20, 0x00, 0x0a, 0xf0);
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x20, 0x00, 0x05, 0x00);
	CHECK(n == 15 && out[3 + 4] == 0x20, "a count that goes back: code 2");
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x20, 0x00, 0x0b, 0xb8);
	CHECK(n == 0 && dasan.image_blocks == 3 && dasan.image_got == 3000, "three blocks counted");
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x00, 0x00, 0x00, 0x00);
	CHECK(n == 15 && STARTS(0x00, 0x34, 0x00, 0x00, 0x50, 0, 0, 0, 0, 0, 0, 0) && dasan.images == 1 &&
	      noted("firmware download ended: bytes received 3000 of 3000, dropped: nothing was kept or written"),
	      "the end: code 5 as that ONT says after a good one, and the image is gone");
	/* Too large, and refused by the key. */
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10, 0x00, 0x01);
	CHECK(n == 15 && out[3 + 4] == 0x10, "more than a megabyte: code 1");
	start(NULL, 1);
	note_n = 0;
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x00, 0x0b, 0xb8);
	CHECK(n == 15 && out[3 + 4] == 0x10 && noted("refused (OLT_SW_DOWNLOAD=reject)"), "with the key: refused at the start");
	n = DASAN(0x00, 0x34, 0, 0, 0, 0, 0, 0, 0, 0, 0x20, 0x00, 0x05, 0x78);
	CHECK(n == 0 && dasan.image_blocks == 0, "and its blocks dropped");
	/* The flag with a list of LLIDs: only for those of the list. */
	fresh();
	llid_now = 0x21;
	n = DASAN(0x00, 0x04, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x00, 0x0b, 0xb8);
	CHECK(n == 0 && !dasan.image_open, "0004 without this LLID in its list: not for this ONU");
	n = DASAN(0x00, 0x04, 0, 0, 0, 0, 0x80, 0, 0, 0, 0x10, 0x00, 0x0b, 0xb8);
	CHECK(n == 0 && dasan.image_open, "with it (LLID 33 is the first bit of the second word): started");
	n = DASAN(0x00, 0x04, 0, 0, 0, 0, 0x80, 0, 0, 0, 0x00, 0x00, 0x00, 0x00);
	CHECK(n == 15 && STARTS(0x00, 0x04, 0x00, 0x21, 0x50), "its end is answered with the LLID in it");
	llid_now = 3;
	n = DASAN(0x00, 0x04, 0x20, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x00, 0x00, 0x10);
	CHECK(dasan.image_open, "LLID 3 is the third bit of the first word");
}

static void test_through_link(void)
{
	static struct oam_link l;
	static struct oam_org o;
	uint8_t f[OAM_MAX_FRAME];
	uint32_t n;

	fresh();
	link_state = 1;
	dasan_org(&o, &dasan);
	link_up(&l, &o, OUI_DASAN);

	/* The version: two frames. */
	hw.sends = 0;
	n = oam_put_hdr(f, olt_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, OAM_CODE_ORG);
	memcpy(f + n, (const uint8_t[]){ 0x00, 0xd0, 0xcb, 0x09, 0x00 }, 5);
	n = oam_pad(f, n + 5, OAM_MAX_FRAME);
	oam_link_rx(&l, f, n, 400);
	CHECK(hw.sends == 2 && !memcmp(hw.burst[0] + OAM_HDR_LEN, "\x00\xd0\xcb\x09\x00", 5) &&
	      hw.burst_len[0] == OAM_HDR_LEN + 63 + 14 && !memcmp(hw.burst[1] + OAM_HDR_LEN, "\x00\xd0\xcb\x09\x07", 5),
	      "the version, and the firmware of the slots behind it");

	/* The counters: three frames, the first with the user port in it. */
	hw.sends = 0;
	n = oam_put_hdr(f, olt_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, OAM_CODE_ORG);
	memcpy(f + n, (const uint8_t[]){ 0x00, 0xd0, 0xcb, 0x09, 0x01 }, 5);
	n = oam_pad(f, n + 5, OAM_MAX_FRAME);
	oam_link_rx(&l, f, n, 500);
	CHECK(hw.sends == 3 && hw.burst[0][OAM_HDR_LEN + 11] == 1 && hw.burst[1][OAM_HDR_LEN + 11] == 2 &&
	      hw.burst[2][OAM_HDR_LEN + 11] == 3 && hw.burst_len[0] == OAM_HDR_LEN + 92,
	      "the counters: three frames of 92 bytes, numbered");
	CHECK(!memcmp(hw.burst[0] + OAM_HDR_LEN + 12, "\x00\x00\x00\x01\x22\x33\x44\x55\x00\x00\x00\x0a\x00\x00\x00\x0b\x00\x00\x00\x0c"
		      "\x00\x00\x00\x00\x00\x00\x00\x66\x00\x00\x00\x14\x00\x00\x00\x15\x00\x00\x00\x16\x00\x00\x00\x00", 44),
	      "the first port: bytes in two words, unicast, broadcast, multicast, each way; the second port nothing");

	/* Loop detection switched off: that ONT says so in a frame of its own. */
	hw.sends = 0;
	n = oam_put_hdr(f, olt_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, OAM_CODE_ORG);
	memcpy(f + n, (const uint8_t[]){ 0x00, 0xd0, 0xcb, 0x00, 0x13, 0, 0, 0, 0, 0, 0, 0, 0, 0x00 }, 14);
	n = oam_pad(f, n + 14, OAM_MAX_FRAME);
	oam_link_rx(&l, f, n, 600);
	CHECK(hw.sends == 1 && !memcmp(hw.burst[0] + OAM_HDR_LEN, "\x00\xd0\xcb\x09\x0c\x00\x00\x00\x06", 9),
	      "loop detection off: no answer, and the report of it");
	oam_link_rx(&l, f, n, 700);
	CHECK(hw.sends == 1, "off already: nothing more");
	CHECK(!l.unknown_fresh && l.cnt.unknown_org == 0, "and it is no unknown organisation");
}

int main(void)
{
	test_flags();
	test_image();
	test_through_link();
	if (failures) {
		fprintf(stderr, "epon_dasan_test: %d FAILED\n", failures);
		return 1;
	}
	printf("epon_dasan_test: ok\n");
	return 0;
}

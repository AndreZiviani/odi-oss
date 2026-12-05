/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_link_test.c -- one logical link of oamd (src/epon/link.c), driven
 * through a whole life: light, registration tries, OAM discovery with an
 * OLT, the answers to its requests, and each of the ways the registration
 * ends (the OLT silent, the light gone, a deregistration, a refusal).
 *
 * The hardware is a stand-in that records what the link asks of it; the OLT
 * is the frames built here.
 */
#include <stdio.h>
#include <string.h>

#include "link.h"

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

/* ---- the stand-in hardware ------------------------------------------ */

static struct {
	unsigned sends, reg_starts, reg_drops, lb_calls, up_calls;
	int lb_last, up_last, send_rc;
	uint8_t reg_mac[6];
	uint8_t frame[OAM_MAX_FRAME];
	uint32_t len;
} hw;

static int hw_send(void *ctx, unsigned idx, const uint8_t *frame, uint32_t len)
{
	(void)ctx;
	CHECK(idx == 0, "frames go out on link 0");
	if (hw.send_rc)
		return hw.send_rc;
	hw.sends++;
	hw.len = len;
	memcpy(hw.frame, frame, len);
	return 0;
}

static int hw_reg_start(void *ctx, unsigned idx, const uint8_t mac[6])
{
	(void)ctx; (void)idx;
	hw.reg_starts++;
	memcpy(hw.reg_mac, mac, 6);
	return 0;
}

static int hw_reg_drop(void *ctx, unsigned idx)
{
	(void)ctx; (void)idx;
	hw.reg_drops++;
	return 0;
}

static int hw_loopback(void *ctx, unsigned idx, int on)
{
	(void)ctx; (void)idx;
	hw.lb_calls++;
	hw.lb_last = on;
	return 0;
}

static int hw_oam_up(void *ctx, unsigned idx, int up)
{
	(void)ctx; (void)idx;
	hw.up_calls++;
	hw.up_last = up;
	return 0;
}

static const struct oam_hw hw_ops = {
	.send = hw_send, .reg_start = hw_reg_start, .reg_drop = hw_reg_drop,
	.loopback = hw_loopback, .oam_up = hw_oam_up,
};

/* ---- an extension, to see the dispatch ------------------------------- */

static struct {
	unsigned infos, pdus, resets, ticks;
	uint8_t last_ext;
} ext;

static uint32_t ext_info(struct oam_link *l, void *priv, const uint8_t *body,
			 uint32_t blen, uint8_t *out, uint32_t room)
{
	(void)l; (void)priv;
	ext.infos++;
	if (blen < 4 || room < 7)
		return 0;
	out[0] = OAM_TLV_ORG; out[1] = 7;
	out[2] = body[0]; out[3] = body[1]; out[4] = body[2];
	out[5] = 0x01;                  /* "supported" */
	out[6] = body[3];               /* echoes what it was asked */
	return 7;
}

static uint32_t ext_pdu(struct oam_link *l, void *priv, const uint8_t *data,
			uint32_t len, uint8_t *out, uint32_t room, uint32_t now_ms)
{
	(void)l; (void)priv; (void)room; (void)now_ms;
	ext.pdus++;
	if (len < 4)
		return 0;
	ext.last_ext = data[3];
	if (data[3] == 0x77)            /* a request this extension lets pass */
		return 0;
	memcpy(out, data, 3);
	out[3] = (uint8_t)(data[3] + 1);
	return 4;
}

static void ext_reset(struct oam_link *l, void *priv)
{
	(void)l; (void)priv;
	ext.resets++;
}

static void ext_tick(struct oam_link *l, void *priv, uint32_t now_ms)
{
	(void)l; (void)priv; (void)now_ms;
	ext.ticks++;
}

static const struct oam_org ext_org = {
	.oui = { 0x11, 0x11, 0x11 }, .name = "test",
	.info = ext_info, .pdu = ext_pdu, .reset = ext_reset, .tick = ext_tick,
};

/* ---- the OLT ---------------------------------------------------------- */

static const uint8_t onu_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 };
static const uint8_t olt_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };

static const struct oam_info onu_info = {
	.version = 1, .config = OAM_CFG_LOOPBACK | OAM_CFG_VARS, .pdu_size = 1518,
	.oui = { 0x02, 0x00, 0x00 }, .vendor = { 0x00, 0x00, 0x00, 0x02 },
};
static const struct oam_info olt_info = {
	.version = 1, .revision = 9, .config = OAM_CFG_ACTIVE | OAM_CFG_VARS,
	.pdu_size = 1518, .oui = { 0xaa, 0xbb, 0xcc }, .vendor = { 1, 2, 3, 4 },
};

static uint8_t olt_frame[OAM_MAX_FRAME];

/* An Information OAMPDU of the OLT: its TLV, optionally its copy of ours
 * (echo), optionally an organisation specific TLV with one byte ask. */
static uint32_t olt_info_pdu(uint16_t flags, const struct oam_info *echo, int org, uint8_t ask)
{
	uint32_t n = oam_put_hdr(olt_frame, olt_mac, flags, OAM_CODE_INFO);

	oam_put_info(olt_frame + n, OAM_TLV_LOCAL, &olt_info);
	n += 16;
	if (echo) {
		oam_put_info(olt_frame + n, OAM_TLV_REMOTE, echo);
		n += 16;
	}
	if (org) {
		olt_frame[n++] = OAM_TLV_ORG; olt_frame[n++] = 6;
		olt_frame[n++] = 0x11; olt_frame[n++] = 0x11; olt_frame[n++] = 0x11;
		olt_frame[n++] = ask;
	}
	olt_frame[n++] = OAM_TLV_END;
	return oam_pad(olt_frame, n, sizeof olt_frame);
}

static uint32_t olt_pdu(uint8_t code, const uint8_t *data, uint32_t len)
{
	uint32_t n = oam_put_hdr(olt_frame, olt_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, code);

	memcpy(olt_frame + n, data, len);
	return oam_pad(olt_frame, n + len, sizeof olt_frame);
}

static struct oam_link L;

/* Runs the clock from *t to *t + ms in 100 ms steps. */
static void run(uint32_t *t, uint32_t ms)
{
	uint32_t end = *t + ms;

	while (*t != end) {
		*t += 100;
		oam_link_tick(&L, *t);
	}
}

/* Brings the link from light to completed discovery. */
static void bring_up(uint32_t *t)
{
	uint32_t n;

	oam_link_los(&L, 0, *t);
	run(t, 1000);
	n = olt_info_pdu(OAM_F_LOCAL_EVAL, 0, 0, 0);
	oam_link_rx(&L, olt_frame, n, *t);
	n = olt_info_pdu(OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, &L.disc.local, 0, 0);
	oam_link_rx(&L, olt_frame, n, *t + 10);
	*t += 100;
	oam_link_tick(&L, *t);
}

static void fresh(void)
{
	memset(&hw, 0, sizeof hw);
	memset(&ext, 0, sizeof ext);
	oam_link_init(&L, 0, onu_mac, &onu_info, &hw_ops);
	oam_link_org_add(&L, &ext_org);
}

static void test_registration_tries(void)
{
	uint32_t t = 5000;

	fresh();
	run(&t, 10000);
	CHECK(hw.reg_starts == 0 && hw.sends == 0, "no light: no try, nothing sent");

	oam_link_los(&L, 0, t);
	run(&t, 900);
	CHECK(hw.reg_starts == 0, "0.9 s of light: not yet");
	run(&t, 100);
	CHECK(hw.reg_starts == 1, "1 s of light: the first try");
	CHECK(memcmp(hw.reg_mac, onu_mac, 6) == 0, "with the MAC of the link");
	run(&t, 2900);
	CHECK(hw.reg_starts == 1, "2.9 s later: no second try yet");
	run(&t, 100);
	CHECK(hw.reg_starts == 2, "3 s later: the second try");
	run(&t, 9000);
	CHECK(hw.reg_starts == 5 && L.cnt.reg_tries == 5, "then one every 3 s");
	CHECK(hw.sends == 0, "and still nothing sent: the OLT has not spoken");

	/* The OLT refuses: a minute without a try. */
	oam_link_refused(&L, t);
	run(&t, 59900);
	CHECK(hw.reg_starts == 5 && L.silent, "refused: no try for 59.9 s");
	run(&t, 3100);
	CHECK(hw.reg_starts >= 6 && !L.silent, "after a minute the tries resume");
}

static void test_discovery_and_answers(void)
{
	uint32_t t = 1000, n, sends;
	struct oam_pdu p;
	struct oam_info got;

	fresh();
	oam_link_los(&L, 0, t);
	run(&t, 1000);
	CHECK(hw.reg_starts == 1, "one try");

	/* The first Information of the OLT, with an extension TLV. */
	n = olt_info_pdu(OAM_F_LOCAL_EVAL, 0, 1, 0x21);
	oam_link_rx(&L, olt_frame, n, t);
	CHECK(hw.sends == 1, "answered at once");
	CHECK(hw.len == 60, "a 60-byte frame");
	CHECK(oam_parse(hw.frame, hw.len, &p) == 0 && p.code == OAM_CODE_INFO, "an Information OAMPDU");
	CHECK(memcmp(p.sa, onu_mac, 6) == 0, "from the MAC of the link");
	CHECK(p.flags == (OAM_F_LOCAL_STABLE | OAM_F_REMOTE_EVAL), "flags: stable, the OLT evaluating");
	CHECK(p.data[0] == OAM_TLV_LOCAL && p.data[1] == 16, "first our TLV");
	oam_get_info(p.data, &got);
	CHECK(got.config == (OAM_CFG_LOOPBACK | OAM_CFG_VARS) && got.pdu_size == 1518 &&
	      memcmp(got.oui, onu_info.oui, 3) == 0 && memcmp(got.vendor, onu_info.vendor, 4) == 0,
	      "with what this end announces");
	CHECK(p.data[16] == OAM_TLV_REMOTE && p.data[17] == 16, "then the OLT TLV, echoed");
	oam_get_info(p.data + 16, &got);
	CHECK(memcmp(&got, &olt_info, sizeof got) == 0, "byte for byte");
	CHECK(p.data[32] == OAM_TLV_ORG && p.data[33] == 7 && p.data[34] == 0x11 &&
	      p.data[37] == 0x01 && p.data[38] == 0x21, "then the answer of the extension");
	CHECK(p.data[39] == OAM_TLV_END, "then the end marker");
	CHECK(ext.infos == 1, "the extension saw its TLV once");
	CHECK(hw.up_calls == 0, "discovery is not complete yet");

	/* An organisation specific OAMPDU before discovery completes. */
	{
		static const uint8_t req[] = { 0x11, 0x11, 0x11, 0x01 };

		n = olt_pdu(OAM_CODE_ORG, req, sizeof req);
		olt_frame[16] = OAM_F_LOCAL_EVAL;       /* the OLT is not stable yet */
		sends = hw.sends;
		oam_link_rx(&L, olt_frame, n, t + 1);
		CHECK(hw.sends == sends && ext.pdus == 0 && L.cnt.unanswered == 1,
		      "an extension OAMPDU before discovery completes is not handled");
	}

	/* The OLT stable, echoing our TLV: discovery completes. */
	n = olt_info_pdu(OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, &L.disc.local, 0, 0);
	oam_link_rx(&L, olt_frame, n, t + 10);
	CHECK(oam_disc_done(&L.disc) && L.up && hw.up_calls == 1 && hw.up_last == 1,
	      "discovery complete, told to the hardware once");
	CHECK(hw.sends == 2 && oam_parse(hw.frame, hw.len, &p) == 0 &&
	      p.flags == (OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE), "answered, both stable");
	run(&t, 3000);
	CHECK(hw.reg_starts == 1, "no more registration tries");

	/* Every Information is answered, more than one a second too. */
	sends = hw.sends;
	for (n = 0; n < 5; n++) {
		uint32_t k = olt_info_pdu(OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, &L.disc.local, 0, 0);

		oam_link_rx(&L, olt_frame, k, t + n);
	}
	CHECK(hw.sends == sends + 5, "five Information in 5 ms, five answers");

	/* The extension OAMPDU now. */
	{
		static const uint8_t req[] = { 0x11, 0x11, 0x11, 0x41, 0xde, 0xad };
		static const uint8_t quiet[] = { 0x11, 0x11, 0x11, 0x77 };
		static const uint8_t other[] = { 0x00, 0x0d, 0xb6, 0x01 };

		n = olt_pdu(OAM_CODE_ORG, req, sizeof req);
		sends = hw.sends;
		oam_link_rx(&L, olt_frame, n, t + 20);
		CHECK(ext.pdus == 1 && ext.last_ext == 0x41 && hw.sends == sends + 1, "dispatched by OUI and answered");
		CHECK(oam_parse(hw.frame, hw.len, &p) == 0 && p.code == OAM_CODE_ORG &&
		      p.data[0] == 0x11 && p.data[3] == 0x42 && hw.len == 60,
		      "the answer is an organisation specific OAMPDU, padded");
		n = olt_pdu(OAM_CODE_ORG, quiet, sizeof quiet);
		oam_link_rx(&L, olt_frame, n, t + 21);
		CHECK(ext.pdus == 2 && hw.sends == sends + 1, "an extension may answer nothing");
		n = olt_pdu(OAM_CODE_ORG, other, sizeof other);
		oam_link_rx(&L, olt_frame, n, t + 22);
		CHECK(ext.pdus == 2 && hw.sends == sends + 1, "an OUI nobody registered is not answered");
	}

	/* Variable Request: every attribute asked is "not supported". */
	{
		static const uint8_t req[] = { 0x07, 0x00, 0x02, 0x07, 0x00, 0x05, 0x00 };

		n = olt_pdu(OAM_CODE_VAR_REQ, req, sizeof req);
		sends = hw.sends;
		oam_link_rx(&L, olt_frame, n, t + 30);
		CHECK(hw.sends == sends + 1 && oam_parse(hw.frame, hw.len, &p) == 0 &&
		      p.code == OAM_CODE_VAR_RESP, "a Variable Response");
		CHECK(p.data[0] == 0x07 && p.data[1] == 0x00 && p.data[2] == 0x02 && p.data[3] == 0xa1 &&
		      p.data[4] == 0x07 && p.data[6] == 0x05 && p.data[7] == 0xa1 && p.data[8] == 0x00,
		      "each descriptor back with the indication 0xa1");
	}

	/* Loopback Control. */
	{
		static const uint8_t on[] = { OAM_LB_ENABLE }, off[] = { OAM_LB_DISABLE }, bad[] = { 9 };

		n = olt_pdu(OAM_CODE_LOOPBACK, on, 1);
		sends = hw.sends;
		oam_link_rx(&L, olt_frame, n, t + 40);
		CHECK(hw.lb_calls == 1 && hw.lb_last == 1 && L.loopback, "loopback on, once");
		CHECK(hw.sends == sends + 1 && oam_parse(hw.frame, hw.len, &p) == 0 && p.code == OAM_CODE_INFO,
		      "acknowledged with an Information");
		oam_get_info(p.data, &got);
		CHECK(got.state == (OAM_PARSER_LB | OAM_MUX_DISCARD) && got.revision == 1,
		      "whose state says loopback, revision bumped");
		oam_link_rx(&L, olt_frame, n, t + 41);
		CHECK(hw.lb_calls == 1 && L.disc.local.revision == 1, "a second enable changes nothing");
		n = olt_pdu(OAM_CODE_LOOPBACK, bad, 1);
		oam_link_rx(&L, olt_frame, n, t + 42);
		CHECK(hw.lb_calls == 1 && L.loopback, "an unknown command is ignored");
		n = olt_pdu(OAM_CODE_LOOPBACK, off, 1);
		oam_link_rx(&L, olt_frame, n, t + 43);
		CHECK(hw.lb_calls == 2 && hw.lb_last == 0 && !L.loopback && L.disc.local.state == 0 &&
		      L.disc.local.revision == 2, "loopback off");
	}

	/* What is not an OAMPDU is counted and dropped. */
	memset(olt_frame, 0, 60);
	oam_link_rx(&L, olt_frame, 60, t + 50);
	CHECK(L.cnt.dropped == 1, "a frame that is not an OAMPDU is dropped");

	/* Keep-alive without the OLT asking: one a second. */
	sends = hw.sends;
	run(&t, 2000);
	CHECK(hw.sends >= sends + 1 && hw.sends <= sends + 2, "the keep-alive goes out by itself");
	CHECK(ext.ticks > 0, "the extension is ticked");
}

static void test_endings(void)
{
	uint32_t t = 1000, n;

	/* The OLT falls silent. */
	fresh();
	bring_up(&t);
	CHECK(L.up && hw.reg_starts == 1 && hw.reg_drops == 0, "up");
	run(&t, 4800);
	CHECK(L.up, "4.9 s of silence: still up");
	run(&t, 300);
	CHECK(!L.up && hw.up_last == 0 && hw.reg_drops == 1 && L.cnt.lost_links == 1 && ext.resets == 1,
	      "5 s: the registration dropped, the extension reset");
	CHECK(L.disc.state == OAM_DISC_PASSIVE_WAIT, "waiting for the OLT again");
	run(&t, 1000);
	CHECK(hw.reg_starts == 2, "and a new try a second later");

	/* Loopback does not survive it. */
	fresh();
	t = 1000;
	bring_up(&t);
	{
		static const uint8_t on[] = { OAM_LB_ENABLE };

		n = olt_pdu(OAM_CODE_LOOPBACK, on, 1);
		oam_link_rx(&L, olt_frame, n, t);
		CHECK(L.loopback, "loopback on");
	}
	run(&t, 5200);
	CHECK(!L.loopback && hw.lb_last == 0 && L.disc.local.state == 0, "a lost link ends the loopback");

	/* The light goes. */
	fresh();
	t = 1000;
	bring_up(&t);
	oam_link_los(&L, 1, t);
	CHECK(!L.up && hw.up_last == 0 && ext.resets == 1 && L.cnt.los == 1, "no light: down, the extension reset");
	CHECK(hw.reg_drops == 0, "the kernel dropped the registration itself");
	n = olt_info_pdu(OAM_F_LOCAL_STABLE, 0, 0, 0);
	hw.sends = 0;
	oam_link_rx(&L, olt_frame, n, t + 1);
	run(&t, 5000);
	CHECK(hw.sends == 0 && hw.reg_starts == 1, "dark: nothing answered, nothing sent, no try");
	oam_link_los(&L, 0, t);
	run(&t, 1000);
	CHECK(hw.reg_starts == 2, "light again: a try after a second");

	/* The OLT deregisters the link. */
	fresh();
	t = 1000;
	bring_up(&t);
	oam_link_deregistered(&L, t);
	CHECK(!L.up && ext.resets == 1 && L.cnt.deregistered == 1 && L.disc.state == OAM_DISC_PASSIVE_WAIT,
	      "deregistered: down and waiting");
	run(&t, 1000);
	CHECK(hw.reg_starts == 2, "a try after a second");

	/* The OLT echoes the TLV of another ONU of the same make. */
	fresh();
	t = 1000;
	bring_up(&t);
	{
		struct oam_info wrong = L.disc.local;

		wrong.vendor[3] ^= 0xff;
		n = olt_info_pdu(OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, &wrong, 0, 0);
		hw.sends = 0;
		oam_link_rx(&L, olt_frame, n, t);
		CHECK(!L.up && hw.reg_drops == 1 && hw.sends == 0, "an echo that names another ONU drops the registration");
		wrong = L.disc.local;
		wrong.oui[0] ^= 0xff;           /* another make: not ours to judge */
		oam_link_los(&L, 1, t);
		oam_link_los(&L, 0, t);
		n = olt_info_pdu(OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, &wrong, 0, 0);
		oam_link_rx(&L, olt_frame, n, t + 1);
		CHECK(hw.reg_drops == 1 && hw.sends == 1, "an echo with another OUI does not");
	}

	/* A send that fails is counted, and the next one is tried. */
	fresh();
	t = 1000;
	oam_link_los(&L, 0, t);
	hw.send_rc = -5;
	n = olt_info_pdu(OAM_F_LOCAL_EVAL, 0, 0, 0);
	oam_link_rx(&L, olt_frame, n, t);
	CHECK(hw.sends == 0 && L.cnt.hw_errors == 1 && L.cnt.tx == 0, "a failed send is counted");
	hw.send_rc = 0;
	oam_link_rx(&L, olt_frame, n, t + 1);
	CHECK(hw.sends == 1 && L.cnt.tx == 1, "the next one goes out");
}

static void test_sizes(void)
{
	uint8_t dg[64];
	struct oam_pdu p;
	uint32_t t = 1000;

	fresh();
	CHECK(oam_link_max_data(&L) == 1496, "1518 announced: 1496 bytes of data");
	bring_up(&t);
	L.disc.remote.pdu_size = 512;
	CHECK(oam_link_max_data(&L) == 512 - 22, "the smaller of the two ends counts");
	L.disc.remote.pdu_size = 10;
	CHECK(oam_link_max_data(&L) == 1496, "a size below the Ethernet minimum is not believed");

	memset(dg, 0xee, sizeof dg);
	CHECK(oam_link_dying_gasp(&L, dg) == 60 && dg[60] == 0xee, "the dying gasp frame is 60 bytes");
	CHECK(oam_parse(dg, 60, &p) == 0 && p.code == OAM_CODE_INFO && (p.flags & OAM_F_DYING_GASP) &&
	      (p.flags & OAM_F_LOCAL_STABLE), "an Information OAMPDU with the Dying Gasp flag");
	CHECK(p.data[0] == OAM_TLV_LOCAL && p.data[16] == OAM_TLV_REMOTE && p.data[32] == OAM_TLV_END,
	      "both TLVs and the end marker");

	{
		uint8_t big[1500];

		memset(big, 0x11, sizeof big);
		CHECK(oam_link_send_org(&L, big, 1497, t) == -1, "an OAMPDU past the size of the link is refused");
		hw.sends = 0;
		CHECK(oam_link_send_org(&L, big, 1496, t) == 0 && hw.sends == 1 && hw.len == 1514,
		      "the largest one is a 1514-byte frame");
	}
}

int main(void)
{
	test_registration_tries();
	test_discovery_and_answers();
	test_endings();
	test_sizes();
	if (failures) {
		fprintf(stderr, "epon_link_test: %d failure(s)\n", failures);
		return 1;
	}
	printf("epon_link_test: ok\n");
	return 0;
}

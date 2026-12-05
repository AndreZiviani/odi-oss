/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_ctc_test.c -- the CTC extended OAM of oamd (src/epon/oui/ctc.c): the
 * extended discovery, the get and set walks, each family of variables, the
 * authentication, the software download that keeps nothing, churning, the
 * DBA thresholds and the alarm settings, against a recording stand-in for
 * the hardware. The requests are the bytes an OLT sends; the expected
 * answers are the bytes the stock firmware gives where this image answers
 * the same, and say so where it does not.
 */
#include <stdio.h>
#include <string.h>

#include "oui/ctc.h"

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

/* ---- the stand-in environment ---------------------------------------- */

static struct {
	int fec, fec_rc, fec_sets;
	unsigned key_calls, key_idx;
	uint8_t key[3];
	unsigned tx_calls;
	uint32_t tx_seconds;
	int optics_rc, link;
	uint32_t rnd;
	unsigned reboots, notes;
	char last_note[128];
} env;

static int e_fec_get(void *ctx, unsigned idx) { (void)ctx; (void)idx; return env.fec; }
static int e_fec_set(void *ctx, unsigned idx, int on)
{
	(void)ctx; (void)idx;
	if (env.fec_rc)
		return env.fec_rc;
	env.fec = on;
	env.fec_sets++;
	return 0;
}
static int e_churn(void *ctx, unsigned idx, unsigned key_idx, const uint8_t key[3])
{
	(void)ctx; (void)idx;
	env.key_calls++;
	env.key_idx = key_idx;
	memcpy(env.key, key, 3);
	return 0;
}
static int e_tx_power(void *ctx, uint32_t seconds)
{
	(void)ctx;
	env.tx_calls++;
	env.tx_seconds = seconds;
	return 0;
}
static int e_optics(void *ctx, uint8_t out[10])
{
	static const uint8_t v[10] = { 0x1f, 0x00, 0x80, 0xe8, 0x13, 0x88, 0x4e, 0x20, 0x03, 0xe8 };

	(void)ctx;
	if (env.optics_rc)
		return env.optics_rc;
	memcpy(out, v, 10);
	return 0;
}
static int e_link(void *ctx) { (void)ctx; return env.link; }
static uint32_t e_random(void *ctx) { (void)ctx; return env.rnd += 0x010203; }
static void e_reboot(void *ctx) { (void)ctx; env.reboots++; }
static void e_note(void *ctx, const char *what)
{
	(void)ctx;
	env.notes++;
	snprintf(env.last_note, sizeof env.last_note, "%s", what);
}

static const struct ctc_env env_ops = {
	.fec_get = e_fec_get, .fec_set = e_fec_set, .churn_key = e_churn,
	.tx_power = e_tx_power, .optics = e_optics, .uni_link = e_link,
	.random = e_random, .reboot = e_reboot, .note = e_note,
};

static struct ctc_cfg cfg;
static struct ctc c;
static const uint8_t mac[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };

static void fresh(void)
{
	memset(&env, 0, sizeof env);
	env.link = 1;
	env.rnd = 0xa0b0c0;
	memset(&cfg, 0, sizeof cfg);
	cfg.oui[0] = cfg.oui[1] = cfg.oui[2] = 0x11;
	strcpy(cfg.vendor_id, "ODIO");
	strcpy(cfg.model, "0000");
	strcpy(cfg.hw_ver, "V1.0");
	strcpy(cfg.sw_ver, "odi-oss-1.5");
	strcpy(cfg.ext_model, "DFP-34X");
	strcpy(cfg.fw_ver, "odi-oss 1.5.0");
	cfg.chip_rev = 2;
	ctc_init(&c, 0, mac, &cfg, &env_ops);
	util_note(&c.u, e_note, NULL);
}

static uint8_t out[1500];

/* An Organization Specific OAMPDU of the OLT: OUI, opcode, body. */
static uint32_t pdu_room(uint8_t op, const uint8_t *body, uint32_t n, uint32_t room, uint32_t now)
{
	uint8_t req[1500] = { 0x11, 0x11, 0x11, op };

	memcpy(req + 4, body, n);
	memset(out, 0xee, sizeof out);
	return ctc_pdu(NULL, &c, req, 4 + n, out, room, now);
}

static uint32_t pdu(uint8_t op, const uint8_t *body, uint32_t n)
{
	return pdu_room(op, body, n, 1496, 0);
}

/* Whether the list of what the OLT set and this image keeps without
 * programming it (util.h) has a line with this in it. */
static int listed(const char *what)
{
	char line[UTIL_LINE_MAX];
	unsigned i;

	for (i = 0; util_set_line(&c.u, i, line, sizeof line); i++)
		if (strstr(line, what))
			return 1;
	return 0;
}

#define PDU(op, ...) pdu(op, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))
#define OUT_IS(n, ...) ((n) == sizeof((const uint8_t[]){ __VA_ARGS__ }) && \
			!memcmp(out, (const uint8_t[]){ __VA_ARGS__ }, (n)))

static uint32_t info(const uint8_t *body, uint32_t n, uint32_t room)
{
	memset(out, 0xee, sizeof out);
	return ctc_info(NULL, &c, body, n, out, room);
}

#define INFO(...) info((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }), 128)

/* ---- extended discovery ------------------------------------------------ */

static void agree(uint8_t version)
{
	(void)INFO(0x11, 0x11, 0x11, 0x01, 0x01, 0x11, 0x11, 0x11, version);
	(void)INFO(0x11, 0x11, 0x11, 0x01, version);
}

static void test_discovery(void)
{
	uint32_t n;

	fresh();
	CHECK(ctc_version_supported((const uint8_t[]){ 0x11, 0x11, 0x11 }, 0x21), "2.1 is spoken");
	CHECK(!ctc_version_supported((const uint8_t[]){ 0x11, 0x11, 0x11 }, 0x22), "2.2 is not");
	CHECK(!ctc_version_supported((const uint8_t[]){ 0x11, 0x11, 0x12 }, 0x21), "nor another OUI");

	/* The OLT opens with its list: answered with ours, 27 bytes. */
	n = INFO(0x11, 0x11, 0x11, 0x01, 0x01, 0x11, 0x11, 0x11, 0x01, 0x11, 0x11, 0x11, 0x30);
	CHECK(OUT_IS(n, 0xfe, 0x1b, 0x11, 0x11, 0x11, 0x01, 0x00,
		     0x11, 0x11, 0x11, 0x01, 0x11, 0x11, 0x11, 0x13, 0x11, 0x11, 0x11, 0x20,
		     0x11, 0x11, 0x11, 0x21, 0x11, 0x11, 0x11, 0x30), "the list of versions");
	CHECK(c.disc_state == 2 && c.version == 0, "offered, nothing agreed yet");

	/* The OLT names one: taken. */
	n = INFO(0x11, 0x11, 0x11, 0x01, 0x30);
	CHECK(OUT_IS(n, 0xfe, 0x07, 0x11, 0x11, 0x11, 0x01, 0x30), "the version is confirmed");
	CHECK(c.disc_state == 3 && c.version == 0x30, "agreed on 3.0");

	/* Agreed: nothing more is added. */
	n = INFO(0x11, 0x11, 0x11, 0x01, 0x30);
	CHECK(n == 0 && c.disc_state == 3, "no TLV once agreed");

	/* The OLT sends a list again: start over, from the next exchange. */
	n = INFO(0x11, 0x11, 0x11, 0x01, 0x01, 0x11, 0x11, 0x11, 0x21);
	CHECK(n == 0 && c.disc_state == 1 && c.version == 0, "a new list starts over");
	n = INFO(0x11, 0x11, 0x11, 0x01, 0x01, 0x11, 0x11, 0x11, 0x21);
	CHECK(n == 27 && c.disc_state == 2, "and is answered with ours");

	/* A version this end does not speak is refused and starts over. */
	n = INFO(0x11, 0x11, 0x11, 0x01, 0x22);
	CHECK(OUT_IS(n, 0xfe, 0x07, 0x11, 0x11, 0x11, 0x00, 0x22), "an unknown version is refused");
	CHECK(c.disc_state == 1 && c.version == 0, "back to waiting");

	/* An OLT that does not support the extension: the version is not taken. */
	(void)INFO(0x11, 0x11, 0x11, 0x01, 0x01, 0x11, 0x11, 0x11, 0x21);
	n = INFO(0x11, 0x11, 0x11, 0x00, 0x21);
	CHECK(OUT_IS(n, 0xfe, 0x07, 0x11, 0x11, 0x11, 0x00, 0x21), "no support, no agreement");
	CHECK(c.disc_state == 1, "back to waiting again");

	/* The first answer says whether the version the OLT opened with is known. */
	n = INFO(0x11, 0x11, 0x11, 0x01, 0x00);
	CHECK(n == 27 && out[5] == 0x00, "version 0 is not one of ours");

	/* Malformed: too short, or a support byte that is neither 0 nor 1. */
	fresh();
	CHECK(INFO(0x11, 0x11, 0x11, 0x01) == 0 && c.disc_state == 1, "a short TLV is passed over");
	CHECK(INFO(0x11, 0x11, 0x11, 0x02, 0x01) == 0 && c.disc_state == 1, "so is a bad support byte");
	/* No room for the answer: none, and the state stays. */
	CHECK(info((const uint8_t[]){ 0x11, 0x11, 0x11, 0x01, 0x01 }, 5, 26) == 0 && c.disc_state == 1,
	      "an answer that does not fit is not sent");

	/* A new registration negotiates again and starts with FEC off. */
	fresh();
	agree(0x21);
	CHECK(c.version == 0x21, "agreed on 2.1");
	env.fec = 1;
	ctc_reset(NULL, &c);
	CHECK(c.disc_state == 1 && c.version == 0, "a reset forgets the version");
	CHECK(env.fec == 0 && env.fec_sets == 1, "and turns FEC off");
}

/* ---- get ---------------------------------------------------------------- */

static void test_get_identity(void)
{
	uint32_t n;

	fresh();
	agree(0x21);
	/* ONU SN: vendor, model, the MAC, hardware and software version at
	 * the end of their fields. */
	n = PDU(0x01, 0xc7, 0x00, 0x01);
	CHECK(n == 4 + 4 + 38 + 1, "ONU SN is 38 bytes before 3.0");
	CHECK(OUT_IS(8, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x01, 38), "its container");
	CHECK(!memcmp(out + 8, "ODIO0000", 8), "vendor and model");
	CHECK(!memcmp(out + 16, mac, 6), "the ONU id is the MAC of the link");
	CHECK(!memcmp(out + 22, "\0\0\0\0V1.0", 8), "hardware version, right-aligned");
	CHECK(!memcmp(out + 30, "\0\0\0\0\0odi-oss-1.5", 16), "software version, right-aligned");
	CHECK(out[46] == 0x00, "the end of the answer");

	fresh();
	agree(0x30);
	n = PDU(0x01, 0xc7, 0x00, 0x01);
	CHECK(n == 4 + 4 + 54 + 1 && out[7] == 54, "54 bytes on 3.0");
	CHECK(!memcmp(out + 46, "\0\0\0\0\0\0\0\0\0DFP-34X", 16), "with the extended model");

	n = PDU(0x01, 0xc7, 0x00, 0x02);
	CHECK(n == 4 + 4 + 13 + 1 && out[7] == 13 && !memcmp(out + 8, "odi-oss 1.5.0", 13),
	      "the firmware version is its text and no more");

	n = PDU(0x01, 0xc7, 0x00, 0x03);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x03, 8,
		     0x04, 0x79, 0x96, 0x02, 0x03, 0x09, 0x08, 0x02, 0x00), "the chipset id");

	n = PDU(0x01, 0xc7, 0x00, 0x04);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x04, 26,
		     0x01, 0x01, 0, 0, 0, 0, 0, 0, 0, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		     0, 0, 8, 8, 8, 8, 0, 0x00), "capabilities 1: one gigabit port, 8 queues");

	n = PDU(0x01, 0xc7, 0x00, 0x07);
	CHECK(n == 4 + 4 + 40 + 1 && out[7] == 40, "capabilities 2 is 40 bytes");
	CHECK(out[8 + 4] == 1 && out[8 + 6] == 1 && out[8 + 8] == 5, "one LLID, one PON, five types");
	CHECK(out[8 + 14] == 1 && out[8 + 20] == 0, "one gigabit port, no fast Ethernet");
	CHECK(out[8 + 18] == 1 && out[8 + 36] == 6, "the type numbers");

	n = PDU(0x01, 0xc7, 0x00, 0x0c);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x0c, 3, 0, 0, 1, 0x00), "capabilities 3");
	n = PDU(0x01, 0xc7, 0x00, 0x0d);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x0d, 2, 0x00, 0x01, 0x00),
	      "no sleep mode is announced");

	n = PDU(0x01, 0xc7, 0x00, 0x05);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x05, 10,
		     0x1f, 0x00, 0x80, 0xe8, 0x13, 0x88, 0x4e, 0x20, 0x03, 0xe8, 0x00),
	      "the transceiver values as the module gives them");
	env.optics_rc = -5;
	CHECK(PDU(0x01, 0xc7, 0x00, 0x05) == 0, "no module answer, no reply");

	/* Several variables in one request, the standard ones too. */
	n = PDU(0x01, 0x07, 0x01, 0x39, 0x07, 0x01, 0x3a, 0x00);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0x07, 0x01, 0x39, 4, 0, 0, 0, 2,
		     0x07, 0x01, 0x3a, 4, 0, 0, 0, 3, 0x00), "FEC ability and mode (off)");
	env.fec = 1;
	n = PDU(0x01, 0x07, 0x01, 0x3a);
	CHECK(n == 13 && out[11] == 2, "FEC mode on");

	/* What this end does not have is passed over without a word. */
	CHECK(PDU(0x01, 0xc7, 0x00, 0x10) == 0, "an unknown variable alone: no reply");
	n = PDU(0x01, 0xc7, 0x00, 0x10, 0xc7, 0x00, 0x0d);
	CHECK(n == 4 + 6 + 1 && out[6] == 0x0d, "an unknown variable among known ones is left out");
	CHECK(c.cnt.get_unknown == 2, "and counted");
	/* A branch that is no branch is skipped a descriptor at a time. */
	n = PDU(0x01, 0x55, 0x00, 0x00, 0xc7, 0x00, 0x0d);
	CHECK(n == 4 + 6 + 1, "an unknown branch is skipped");
	/* The end marker ends the walk. */
	CHECK(PDU(0x01, 0x00, 0x00, 0x00, 0xc7, 0x00, 0x0d) == 0, "nothing after the end marker");
	/* Status answers. */
	n = PDU(0x01, 0xc7, 0x00, 0x0a);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x0a, 0x87, 0x00), "a status with no value");
	n = PDU(0x01, 0xc7, 0x00, 0xb2);
	CHECK(n == 9 && out[7] == 0x87, "no counters are collected, and it says so");
	CHECK(PDU(0x01, 0xc7, 0x00, 0x0f) == 0, "the protection parameters are not answered");
	/* A reply is never longer than the room. */
	CHECK(pdu_room(0x01, (const uint8_t[]){ 0xc7, 0x00, 0x01 }, 3, 40, 0) == 0,
	      "a value that does not fit is left out whole");
	CHECK(pdu_room(0x01, (const uint8_t[]){ 0xc7, 0x00, 0x0d, 0xc7, 0x00, 0x01 }, 6, 40, 0) == 11,
	      "the ones that fit are sent");
	CHECK(ctc_pdu(NULL, &c, (const uint8_t[]){ 0x11, 0x11, 0x11 }, 3, out, 100, 0) == 0,
	      "no opcode, no reply");
}

static void test_get_port(void)
{
	uint32_t n;

	fresh();
	agree(0x21);
	/* Without an instance a port variable has nothing to be about. */
	CHECK(PDU(0x01, 0xc7, 0x00, 0x11) == 0, "no instance, no link state");

	/* The new form: port 1 of the Ethernet kind. */
	n = PDU(0x01, 0x37, 0x00, 0x01, 0x04, 0x01, 0x00, 0x00, 0x01, 0xc7, 0x00, 0x11);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0x37, 0x00, 0x01, 0x04, 0x01, 0x00, 0x00, 0x01,
		     0xc7, 0x00, 0x11, 1, 1, 0x00), "the instance is echoed, the link is up");
	env.link = 0;
	n = PDU(0x01, 0x37, 0x00, 0x01, 0x04, 0x01, 0x00, 0x00, 0x01, 0xc7, 0x00, 0x11);
	CHECK(n == 18 && out[16] == 0, "the link is down");

	/* The old form: one byte. */
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0x07, 0x00, 0x25, 0x07, 0x00, 0x4f);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0x36, 0x00, 0x01, 0x01, 0x01,
		     0x07, 0x00, 0x25, 4, 0, 0, 0, 2, 0x07, 0x00, 0x4f, 4, 0, 0, 0, 2, 0x00),
	      "the port is enabled and negotiates");

	/* A port this stick does not have, and the PON port. */
	CHECK(PDU(0x01, 0x37, 0x00, 0x01, 0x04, 0x01, 0x00, 0x00, 0x02, 0xc7, 0x00, 0x11) == 13,
	      "port 2: the instance alone comes back");
	CHECK(PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x00, 0xc7, 0x00, 0x11) == 10,
	      "the PON port has no link state");
	/* An instance that does not parse is not echoed and clears the last. */
	CHECK(PDU(0x01, 0x37, 0x00, 0x01, 0x04, 0x01, 0x00, 0x00, 0x01,
		  0x37, 0x00, 0x09, 0x04, 0, 0, 0, 0, 0xc7, 0x00, 0x11) == 13,
	      "an unknown object leaves no instance");

	/* Every port: each under its own instance. */
	n = PDU(0x01, 0x37, 0x00, 0x01, 0x04, 0x01, 0x00, 0xff, 0xff, 0xc7, 0x00, 0x11);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0x37, 0x00, 0x01, 0x04, 0x01, 0x00, 0x00, 0x01,
		     0xc7, 0x00, 0x11, 1, 0, 0x00), "all ports is port 1 on this stick");
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0xff, 0xc7, 0x00, 0x11);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0x36, 0x00, 0x01, 0x01, 0x01,
		     0xc7, 0x00, 0x11, 1, 0, 0x00), "the same in the old form");

	/* The abilities. */
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0x07, 0x00, 0x52);
	CHECK(n == 4 + 5 + 4 + 16 + 1 && out[12] == 16 && out[16] == 3 && out[20] == 0x0e &&
	      out[24] == 0x19 && out[28] == 0x28, "the three speeds of a gigabit port");
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x21);
	CHECK(n == 4 + 5 + 5 + 1 && out[12] == 1 && out[13] == 0x00, "the VLAN mode is transparent");
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x46);
	CHECK(n == 4 + 5 + 4 + 28 + 1 && out[16] == 6, "six fast leave modes");

	/* The alarm variables take the alarm id after the descriptor. */
	n = PDU(0x01, 0xc7, 0x00, 0x81, 0x02, 0x01, 0x03);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x81, 6, 0x01, 0x03, 0, 0, 0, 1, 0x00),
	      "an alarm starts disabled");
	n = PDU(0x01, 0xc7, 0x00, 0x82, 0x02, 0x01, 0x01);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x82, 10, 0x01, 0x01,
		     0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00), "a high threshold never reached");
	CHECK(PDU(0x01, 0xc7, 0x00, 0x81) == 0, "without the alarm id: no reply");
}

/* ---- set ---------------------------------------------------------------- */

static void test_set(void)
{
	uint32_t n;
	unsigned notes;

	fresh();
	agree(0x21);
	/* FEC on. */
	n = PDU(0x03, 0x07, 0x01, 0x3a, 0x04, 0, 0, 0, 2);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x04, 0x07, 0x01, 0x3a, 0x80, 0x00), "FEC on: set OK");
	CHECK(env.fec == 1 && env.fec_sets == 1, "the MAC was told");
	n = PDU(0x03, 0x07, 0x01, 0x3a, 0x04, 0, 0, 0, 3);
	CHECK(n == 9 && out[7] == 0x80 && env.fec == 0, "and off");
	n = PDU(0x03, 0x07, 0x01, 0x3a, 0x04, 0, 0, 0, 9);
	CHECK(n == 9 && out[7] == 0x86 && env.fec_sets == 2, "another value is a bad parameter");
	env.fec_rc = -5;
	n = PDU(0x03, 0x07, 0x01, 0x3a, 0x04, 0, 0, 0, 2);
	CHECK(n == 9 && out[7] == 0x87, "a MAC that refuses is no resource");
	env.fec_rc = 0;
	CHECK(PDU(0x03, 0x07, 0x01, 0x3a, 0x02, 0, 2) == 0, "a wrong width is not answered");

	/* What this end does not know it says it has set, as the stock
	 * firmware does. */
	n = PDU(0x03, 0xc7, 0x00, 0x51, 0x03, 1, 2, 3, 0xc7, 0x00, 0x0e, 0x07, 0xff, 1, 2, 3, 4, 5, 6);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x04, 0xc7, 0x00, 0x51, 0x80, 0xc7, 0x00, 0x0e, 0x80, 0x00),
	      "an unknown variable is acknowledged, the next one is still read");
	CHECK(c.cnt.set_unknown == 1, "and counted");
	n = PDU(0x01, 0xc7, 0x00, 0x0e);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x0e, 7, 0xff, 1, 2, 3, 4, 5, 6, 0x00),
	      "what was set reads back");

	/* The host port cannot be taken down from the fibre. */
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0x09, 0x00, 0x05, 0x04, 0, 0, 0, 1);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x04, 0x36, 0x00, 0x01, 0x01, 0x01,
		     0x09, 0x00, 0x05, 0x80, 0x00), "port off is acknowledged");
	CHECK(c.cnt.set_refused == 1 && strstr(env.last_note, "not done"), "and not done");
	CHECK(!strcmp(env.last_note, "OLT set, not applied: CTC host port off (acknowledged, not done): value 00 00 00 01") &&
	      listed("CTC host port off"), "told as the other extensions tell what an OLT set, and on the list");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0x09, 0x00, 0x05, 0x04, 0, 0, 0, 2);
	CHECK(n == 14 && out[12] == 0x80 && !listed("CTC host port off"), "port on: off the list");
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0x07, 0x00, 0x25);
	CHECK(n == 18 && out[16] == 2, "the port still reads enabled");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0x09, 0x00, 0x05, 0x04, 0, 0, 0, 7);
	CHECK(n == 14 && out[12] == 0x86, "a bad admin value");
	/* The action without a width byte. */
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0x09, 0x00, 0x0b, 0xc7, 0x00, 0x12, 0x01, 0x01);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x04, 0x36, 0x00, 0x01, 0x01, 0x01,
		     0x09, 0x00, 0x0b, 0x80, 0xc7, 0x00, 0x12, 0x80, 0x00),
	      "restart of the negotiation carries no width, the next variable is read");

	/* The VLAN mode: kept, acknowledged, the port stays transparent. */
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x21, 0x05, 0x01, 0x81, 0x00, 0x00, 0x64);
	CHECK(n == 14 && out[12] == 0x80, "tag mode with VLAN 100 is acknowledged");
	CHECK(c.vlan_len == 5 && c.vlan[0] == 1 && c.vlan[4] == 0x64, "and kept for the status");
	CHECK(strstr(env.last_note, "stays transparent"), "with a line that says what happens");
	CHECK(listed("CTC VLAN mode of the port (the port stays transparent): value 01 81 00 00 64"), "on the list");
	notes = env.notes;
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x21, 0x05, 0x01, 0x81, 0x00, 0x00, 0x64);
	CHECK(n == 14 && out[12] == 0x80 && env.notes == notes, "the same again: no second line");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x21, 0x01, 0x00);
	CHECK(n == 14 && out[12] == 0x80 && c.vlan[0] == 0 && !listed("CTC VLAN mode") && env.notes == notes,
	      "transparent again: off the list, no line");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x21, 0x05, 0x01, 0x81, 0x00, 0x00, 0x64);
	CHECK(n == 14 && out[12] == 0x80 && env.notes == notes + 1 && listed("CTC VLAN mode"), "and tag mode again: told again");
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x21);
	CHECK(n == 15 && out[13] == 0x00, "the port reads transparent");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x21, 0x04, 0x02, 0x81, 0x00, 0x00);
	CHECK(n == 10 && out[9] == 0x00, "a translation of the wrong length is not answered");
	n = PDU(0x03, 0xc7, 0x00, 0x21, 0x01, 0x00);
	CHECK(n == 9 && out[7] == 0x86, "a VLAN set without a port is a bad parameter");

	/* Rate limits: kept and read back. */
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13, 0x0a, 0x01, 0, 0x27, 0x10, 0, 0, 1, 0, 0, 2);
	CHECK(n == 14 && out[12] == 0x80, "an upstream limit is acknowledged");
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13);
	CHECK(n == 4 + 5 + 4 + 10 + 1 && out[13] == 1 && out[15] == 0x27, "and reads back");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13, 0x01, 0x00);
	CHECK(n == 14 && out[12] == 0x80, "and is removed");
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x13);
	CHECK(n == 15 && out[13] == 0, "back to none");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x16, 0x07, 0x01, 0, 1, 0, 0, 2, 0);
	CHECK(n == 14 && out[12] == 0x80, "a downstream limit too");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x16, 0x03, 0x01, 0, 1);
	CHECK(n == 14 && out[12] == 0x86, "of the wrong shape: bad parameter");

	/* Things this end does not do, said plainly. */
	n = PDU(0x03, 0xc7, 0x00, 0x09, 0x11, 10, 0, 0, 1, 255, 255, 255, 0, 10, 0, 0, 254, 0, 1, 0, 2, 3);
	CHECK(n == 9 && out[7] == 0x87, "no management address on the fibre side");
	n = PDU(0x03, 0xc7, 0x00, 0xb1, 0x06, 0, 2, 0, 0, 3, 0x84);
	CHECK(n == 9 && out[7] == 0x87, "no performance monitoring");
	n = PDU(0x03, 0xc9, 0x00, 0x02, 0x0a, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0);
	CHECK(n == 9 && out[7] == 0x87, "no sleep");

	/* Holdover, aging, alarms: kept. */
	n = PDU(0x03, 0xc7, 0x00, 0x08, 0x08, 0, 0, 0, 2, 0, 0, 0, 0xc8);
	CHECK(n == 9 && out[7] == 0x80 && c.holdover_on && c.holdover_ms == 200, "holdover kept");
	n = PDU(0x03, 0xc7, 0x00, 0x81, 0x06, 0x01, 0x03, 0, 0, 0, 2);
	CHECK(n == 9 && out[7] == 0x80, "an alarm enabled");
	n = PDU(0x01, 0xc7, 0x00, 0x81, 0x02, 0x01, 0x03);
	CHECK(n == 15 && out[13] == 2, "reads enabled");
	n = PDU(0x03, 0xc7, 0x00, 0x82, 0x0a, 0x01, 0x03, 0, 0, 0, 9, 0, 0, 0, 5);
	CHECK(n == 9 && out[7] == 0x80, "its thresholds set");
	n = PDU(0x01, 0xc7, 0x00, 0x82, 0x02, 0x01, 0x03);
	CHECK(n == 19 && out[13] == 9 && out[17] == 5, "the raise and the clear one read back");

	/* The service SLA. */
	n = PDU(0x03, 0xc7, 0x00, 0x06, 0x12, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 100, 0, 200, 10);
	CHECK(n == 9 && out[7] == 0x80 && c.sla_len == 18, "a service SLA is kept");
	CHECK(listed("CTC service SLA (the queues stay strict priority): value 01 00"), "and on the list");
	n = PDU(0x01, 0xc7, 0x00, 0x06);
	CHECK(n == 4 + 4 + 18 + 1 && out[8] == 1, "and reads back");
	n = PDU(0x03, 0xc7, 0x00, 0x06, 0x12, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 100, 0, 200, 101);
	CHECK(n == 9 && out[7] == 0x86, "a weight above 100 is refused");
	n = PDU(0x03, 0xc7, 0x00, 0x06, 0x01, 0);
	CHECK(n == 9 && out[7] == 0x80 && c.sla_len == 0 && !listed("CTC service SLA"), "and turned off, off the list");

	/* A request cut short ends the walk with what was answered. */
	n = PDU(0x03, 0xc7, 0x00, 0x0e, 0x07, 0xff, 1, 2, 3, 4, 5, 6, 0xc7, 0x00, 0x08, 0x08, 0, 0);
	CHECK(n == 9 && out[6] == 0x0e, "the variable that is whole is answered");
}

static void test_set_long(void)
{
	uint8_t req[400], val[200];
	uint32_t n, i, j, k = 0, v = 0;

	fresh();
	/* Classification: eight rules of one condition each, on a 16-byte
	 * field, 186 bytes: more than a container holds, so the value comes
	 * as 128 bytes under width 0 and the rest under the descriptor
	 * repeated. */
	val[v++] = 0x01;                /* add */
	val[v++] = 8;                   /* rules */
	for (i = 0; i < 8; i++) {
		val[v++] = (uint8_t)(i + 1);    /* precedence */
		val[v++] = 21;                  /* length */
		val[v++] = (uint8_t)i;          /* queue */
		val[v++] = 0xff;                /* no mark */
		val[v++] = 1;                   /* entries */
		val[v++] = 0x0c;
		for (j = 0; j < 16; j++)
			val[v++] = (uint8_t)(0x10 * i + j);
		val[v++] = 0x01;
	}
	CHECK(v == 186, "eight rules of 23 bytes");
	req[k++] = 0x36; req[k++] = 0; req[k++] = 1; req[k++] = 1; req[k++] = 1;
	req[k++] = 0xc7; req[k++] = 0; req[k++] = 0x31; req[k++] = 0;
	memcpy(req + k, val, 128);
	k += 128;
	req[k++] = 0xc7; req[k++] = 0; req[k++] = 0x31; req[k++] = (uint8_t)(v - 128);
	memcpy(req + k, val + 128, v - 128);
	k += v - 128;
	n = pdu(0x03, req, k);
	CHECK(n == 14 && out[12] == 0x80, "the rules are acknowledged, once");
	CHECK(c.class_len[0] == 23 && c.class_len[7] == 23 && c.class_rule[7][6] == 0x70,
	      "all eight are kept");

	/* The answer is as long: it comes in pieces too. */
	n = PDU(0x01, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x31);
	CHECK(n == 4 + 5 + 4 + 128 + 4 + 58 + 1, "186 bytes in two containers");
	CHECK(out[9] == 0xc7 && out[12] == 0x00 && out[13] == 0x03 && out[14] == 8,
	      "128 bytes under width 0");
	CHECK(out[13 + 128] == 0xc7 && out[13 + 128 + 2] == 0x31 && out[13 + 128 + 3] == 58,
	      "then the descriptor again and the rest");
	CHECK(!memcmp(out + 15, val + 2, 126) && !memcmp(out + 13 + 128 + 4, val + 128, 58),
	      "the rules as they were set");
	/* With room for the first piece only, the value is left out whole. */
	CHECK(pdu_room(0x01, (const uint8_t[]){ 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x31 }, 8,
		       150, 0) == 10, "a value never comes half");

	/* A rule into an occupied slot moves the ones after it down, and the
	 * last falls off the end. */
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x31, 15,
		0x01, 1, 2, 11, 7, 0xff, 1, 0x01, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x07);
	CHECK(n == 14 && out[12] == 0x80, "a rule at precedence 2");
	CHECK(c.class_len[1] == 13 && c.class_rule[1][6] == 0xaa, "is the second rule");
	CHECK(c.class_rule[2][0] == 3 && c.class_rule[2][2] == 1 && c.class_rule[2][6] == 0x10,
	      "the old second rule is now the third");
	CHECK(c.class_rule[7][0] == 8 && c.class_rule[7][6] == 0x60, "the old seventh is the eighth");

	/* Two conditions in one rule, or an operator that is neither "equal"
	 * nor "always": no resource. */
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x31, 23,
		0x01, 1, 8, 19, 0, 0xff, 2, 0x01, 1, 2, 3, 4, 5, 6, 0x01, 0x02, 1, 2, 3, 4, 5, 6, 0x01);
	CHECK(n == 14 && out[12] == 0x87, "a rule with two conditions");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x31, 15,
		0x01, 1, 8, 11, 0, 0xff, 1, 0x01, 1, 2, 3, 4, 5, 6, 0x03);
	CHECK(n == 14 && out[12] == 0x87, "a rule with another operator");
	/* Delete by precedence, then clear. */
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x31, 15,
		0x00, 1, 2, 11, 0, 0, 1, 0x01, 0, 0, 0, 0, 0, 0, 0x01);
	CHECK(n == 14 && out[12] == 0x80 && c.class_len[1] == 0 && c.class_len[0] != 0, "one rule deleted");
	CHECK(listed("CTC classification rules of the port"), "the rules are on the list while there is one");
	n = PDU(0x03, 0x36, 0x00, 0x01, 0x01, 0x01, 0xc7, 0x00, 0x31, 1, 0x02);
	CHECK(n == 14 && out[12] == 0x80 && c.class_len[0] == 0 && !listed("CTC classification rules"),
	      "all cleared, and off the list");

	/* A set value in pieces: 128 bytes under width 0, then the rest
	 * under the same descriptor. An unknown variable takes both pieces
	 * as one value and acknowledges once. */
	k = 0;
	req[k++] = 0xc7; req[k++] = 0x00; req[k++] = 0x51; req[k++] = 0x00;
	memset(req + k, 0x5a, 128);
	k += 128;
	req[k++] = 0xc7; req[k++] = 0x00; req[k++] = 0x51; req[k++] = 10;
	memset(req + k, 0x5b, 10);
	k += 10;
	req[k++] = 0xc7; req[k++] = 0x00; req[k++] = 0x08; req[k++] = 8;
	memcpy(req + k, (const uint8_t[]){ 0, 0, 0, 1, 0, 0, 0, 0 }, 8);
	k += 8;
	n = pdu(0x03, req, k);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x04, 0xc7, 0x00, 0x51, 0x80, 0xc7, 0x00, 0x08, 0x80, 0x00),
	      "a value in two pieces is one variable");
}

/* ---- actions with consequences ----------------------------------------- */

static void test_reset_and_power(void)
{
	uint32_t n;

	/* Reset ONU: refused by default. */
	fresh();
	n = PDU(0x03, 0xc9, 0x00, 0x01);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x04, 0xc9, 0x00, 0x01, 0x87, 0x00), "a reset is refused");
	ctc_tick(NULL, &c, 5000);
	CHECK(env.reboots == 0 && c.cnt.resets_refused == 1, "and nothing reboots");

	/* Accepted: the answer first, the reboot a second later. */
	fresh();
	cfg.accept_reboot = 1;
	n = pdu_room(0x03, (const uint8_t[]){ 0xc9, 0x00, 0x01 }, 3, 1496, 10000);
	CHECK(n == 9 && out[7] == 0x80, "a reset is accepted");
	ctc_tick(NULL, &c, 10500);
	CHECK(env.reboots == 0, "not before the answer had a second to leave");
	ctc_tick(NULL, &c, 11000);
	CHECK(env.reboots == 1, "then the reboot");
	ctc_tick(NULL, &c, 12000);
	CHECK(env.reboots == 1 && c.cnt.resets_done == 1, "once");

	/* Acknowledged and not done. */
	fresh();
	cfg.accept_reboot = 2;
	n = PDU(0x03, 0xc9, 0x00, 0x01);
	CHECK(n == 9 && out[7] == 0x80, "a reset is acknowledged");
	ctc_tick(NULL, &c, 5000);
	CHECK(env.reboots == 0, "and not done");

	/* The laser off for 30 seconds, addressed to this ONU. */
	fresh();
	n = PDU(0x03, 0xc7, 0x00, 0xa1, 0x0c, 0x00, 0x1e, 0x02, 0x11, 0x22, 0x33, 0x44, 0x55, 0, 0, 0, 0);
	CHECK(n == 9 && out[7] == 0x80 && env.tx_calls == 1 && env.tx_seconds == 30, "laser off for 30 s");
	/* The ten-byte form, to every ONU, for good. */
	n = PDU(0x03, 0xc7, 0x00, 0xa1, 0x0a, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff);
	CHECK(n == 9 && out[7] == 0x80 && env.tx_seconds == 0xffff, "laser off until told");
	n = PDU(0x03, 0xc7, 0x00, 0xa1, 0x0c, 0x00, 0x00, 0x02, 0x11, 0x22, 0x33, 0x44, 0x55, 0, 0, 0, 0);
	CHECK(n == 9 && env.tx_seconds == 0 && env.tx_calls == 3, "laser on again");
	/* Addressed to another ONU: not a word, whatever else was in the request. */
	n = PDU(0x03, 0xc7, 0x00, 0x0e, 0x07, 0xff, 1, 2, 3, 4, 5, 6,
		0xc7, 0x00, 0xa1, 0x0c, 0x00, 0x1e, 0x02, 0x11, 0x22, 0x33, 0x44, 0x66, 0, 0, 0, 0);
	CHECK(n == 0 && env.tx_calls == 3, "another ONU's laser is not ours");
	/* The standby transmitter of a protected ONU. */
	n = PDU(0x03, 0xc7, 0x00, 0xa1, 0x0c, 0x00, 0x1e, 0x02, 0x11, 0x22, 0x33, 0x44, 0x55, 0, 0, 0, 1);
	CHECK(n == 0 && env.tx_calls == 3, "there is no second transmitter");
}

/* ---- authentication ------------------------------------------------------ */

static void test_auth(void)
{
	uint32_t n;

	fresh();
	strcpy(cfg.loid, "abc123");
	strcpy(cfg.passwd, "secret");
	n = PDU(0x05, 0x01, 0x00, 0x01, 0x01);
	CHECK(n == 4 + 40, "the response is 40 bytes after the header");
	CHECK(OUT_IS(8, 0x11, 0x11, 0x11, 0x05, 0x02, 0x00, 0x25, 0x01), "response, 37 bytes, LOID and password");
	CHECK(!memcmp(out + 8, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0abc123", 24), "the LOID at the end of 24 bytes");
	CHECK(!memcmp(out + 32, "\0\0\0\0\0\0secret", 12), "the password at the end of 12");
	CHECK(c.auth == CTC_AUTH_WAITING, "waiting for the verdict");

	/* Another kind of authentication: this end says which it has. */
	n = PDU(0x05, 0x01, 0x00, 0x01, 0x02);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x05, 0x02, 0x00, 0x02, 0x02, 0x01), "a NAK naming LOID and password");

	CHECK(PDU(0x05, 0x03, 0x00, 0x00) == 0 && c.auth == CTC_AUTH_OK, "success: no reply, remembered");
	CHECK(PDU(0x05, 0x04, 0x00, 0x01, 0x02) == 0 && c.auth == CTC_AUTH_FAILED &&
	      c.auth_fail_type == 2, "failure: no reply, remembered with its kind");

	/* A store with neither: what a stock stick answers. */
	fresh();
	n = PDU(0x05, 0x01, 0x00, 0x01, 0x01);
	CHECK(n == 44 && !memcmp(out + 28, "user", 4) && !memcmp(out + 36, "password", 8),
	      "the stock defaults");
	/* Too long for the fields: cut. */
	fresh();
	strcpy(cfg.loid, "123456789012345678901234");
	strcpy(cfg.passwd, "123456789012");
	n = PDU(0x05, 0x01, 0x00, 0x01, 0x01);
	CHECK(n == 44 && out[8] == '1' && out[31] == '4' && out[32] == '1' && out[43] == '2',
	      "a LOID and a password that fill their fields");
	/* Malformed. */
	CHECK(PDU(0x05, 0x01, 0x00) == 0, "a request cut short");
	CHECK(PDU(0x05, 0x01, 0x00, 0x05, 0x01) == 0, "a length past the frame");

	/* An OLT that never authenticates: its third set says it is content. */
	fresh();
	(void)PDU(0x03, 0xc7, 0x00, 0x0e, 0x07, 0xff, 1, 2, 3, 4, 5, 6);
	(void)PDU(0x03, 0xc7, 0x00, 0x0e, 0x07, 0xff, 1, 2, 3, 4, 5, 6);
	CHECK(c.auth == CTC_AUTH_NONE, "two sets: not yet");
	(void)PDU(0x03, 0xc7, 0x00, 0x0e, 0x07, 0xff, 1, 2, 3, 4, 5, 6);
	CHECK(c.auth == CTC_AUTH_OK, "three: taken as accepted");
	/* A new registration waits for the verdict again. */
	ctc_reset(NULL, &c);
	CHECK(c.auth == CTC_AUTH_WAITING, "a reset asks again");
}

/* ---- software download ------------------------------------------------------ */

static uint32_t swdl_block(uint16_t block, uint32_t n)
{
	uint8_t b[1500];

	b[0] = 0x01;
	b[1] = (uint8_t)((9 + n) >> 8);
	b[2] = (uint8_t)(9 + n);
	b[3] = 0x12; b[4] = 0x34;
	b[5] = 0x00; b[6] = 0x03;
	b[7] = (uint8_t)(block >> 8);
	b[8] = (uint8_t)block;
	memset(b + 9, 0xa5, n);
	return pdu(0x06, b, 9 + n);
}

static void test_swdl(void)
{
	uint32_t n;

	fresh();
	/* The write request: acknowledged with block 0. */
	n = PDU(0x06, 0x01, 0x00, 0x10, 0x12, 0x34, 0x00, 0x02, 'f', 'w', 0, 'o', 'c', 't', 'e', 't', 0);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x06, 0x01, 0x00, 0x09, 0x12, 0x34, 0x00, 0x04, 0x00, 0x00),
	      "write request acknowledged");
	/* Two full blocks and a short one. */
	n = swdl_block(1, 1400);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x06, 0x01, 0x00, 0x09, 0x12, 0x34, 0x00, 0x04, 0x00, 0x01),
	      "block 1 acknowledged");
	n = swdl_block(1, 1400);
	CHECK(n == 13 && out[12] == 1 && c.swdl_got == 1400, "a block sent twice is acknowledged, counted once");
	n = swdl_block(3, 1400);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x06, 0x01, 0x00, 0x0a, 0x12, 0x34, 0x00, 0x05, 0x00, 0x04, 0x00),
	      "a block out of turn is an error");
	/* The transfer is over after an error: start again. */
	(void)PDU(0x06, 0x01, 0x00, 0x10, 0x12, 0x34, 0x00, 0x02, 'f', 'w', 0, 'o', 'c', 't', 'e', 't', 0);
	(void)swdl_block(1, 1400);
	(void)swdl_block(2, 1400);
	n = swdl_block(3, 100);
	CHECK(n == 13 && out[12] == 3 && c.swdl_state == 4 && c.swdl_got == 2900, "a short block ends the file");
	/* The end: the length must match. */
	n = PDU(0x06, 0x02, 0x00, 0x0b, 0x12, 0x35, 0x00, 0x06, 0x00, 0x00, 0x0b, 0x54);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x06, 0x02, 0x00, 0x08, 0x12, 0x35, 0x00, 0x07, 0x00),
	      "the download is complete");
	CHECK(c.cnt.swdl_images == 1 && strstr(env.last_note, "discarded"), "and discarded");
	n = PDU(0x06, 0x02, 0x00, 0x0b, 0x12, 0x35, 0x00, 0x06, 0x00, 0x00, 0x0b, 0x54);
	CHECK(n == 12 && out[11] == 0, "asked again: still complete");
	/* Activate and commit: acknowledged, nothing done. */
	n = PDU(0x06, 0x03, 0x00, 0x08, 0x12, 0x36, 0x00, 0x08, 0x00);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x06, 0x03, 0x00, 0x08, 0x12, 0x36, 0x00, 0x09, 0x00),
	      "activate acknowledged");
	n = PDU(0x06, 0x04, 0x00, 0x08, 0x12, 0x37, 0x00, 0x0a, 0x00);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x06, 0x04, 0x00, 0x08, 0x12, 0x37, 0x00, 0x0b, 0x00),
	      "commit acknowledged");
	CHECK(env.reboots == 0, "nothing rebooted");
	n = PDU(0x06, 0x03, 0x00, 0x08, 0x12, 0x36, 0x00, 0x08, 0x01);
	CHECK(n == 12 && out[11] == 1, "a flag that is not 0 is a parameter error");

	/* A length that does not match what arrived. */
	fresh();
	(void)PDU(0x06, 0x01, 0x00, 0x10, 0x12, 0x34, 0x00, 0x02, 'f', 'w', 0, 'o', 'c', 't', 'e', 't', 0);
	(void)swdl_block(1, 500);
	n = PDU(0x06, 0x02, 0x00, 0x0b, 0x12, 0x35, 0x00, 0x06, 0x00, 0x00, 0x01, 0xf5);
	CHECK(n == 12 && out[11] == 2 && c.cnt.swdl_images == 0, "the check fails");
	/* A block with no transfer open, the end with nothing received. */
	fresh();
	n = swdl_block(1, 10);
	CHECK(n == 14 && out[10] == 0x05 && out[12] == 4, "a block out of nowhere is an error");
	CHECK(PDU(0x06, 0x02, 0x00, 0x0b, 0x12, 0x35, 0x00, 0x06, 0, 0, 0, 0) == 0, "an end out of nowhere: no reply");

	/* Refused altogether. */
	fresh();
	cfg.swdl_reject = 1;
	n = PDU(0x06, 0x01, 0x00, 0x10, 0x12, 0x34, 0x00, 0x02, 'f', 'w', 0, 'o', 'c', 't', 'e', 't', 0);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x06, 0x01, 0x00, 0x0a, 0x12, 0x34, 0x00, 0x05, 0x00, 0x02, 0x00),
	      "the write request is refused");
	n = PDU(0x06, 0x03, 0x00, 0x08, 0x12, 0x36, 0x00, 0x08, 0x00);
	CHECK(n == 12 && out[11] == 2, "activate is not supported");
}

/* ---- churning, DBA, alarm events ------------------------------------------ */

static void test_churning_dba_event(void)
{
	uint8_t first[3];
	uint32_t n;

	fresh();
	n = PDU(0x09, 0x00, 0x00);
	CHECK(n == 9 && OUT_IS(6, 0x11, 0x11, 0x11, 0x09, 0x01, 0x01), "a new key for index 1");
	CHECK(env.key_calls == 1 && env.key_idx == 1 && !memcmp(env.key, out + 6, 3),
	      "the MAC has the key the OLT was sent");
	memcpy(first, out + 6, 3);
	n = PDU(0x09, 0x00, 0x00);
	CHECK(n == 9 && !memcmp(out + 6, first, 3), "asked again for the same index: the same key");
	n = PDU(0x09, 0x00, 0x01);
	CHECK(n == 9 && out[5] == 0x00 && memcmp(out + 6, first, 3), "the next index: another key");
	CHECK(env.key_idx == 0 && env.key_calls == 3, "for key index 0");
	CHECK(PDU(0x09, 0x01, 0x00) == 0, "anything but a key request is ignored");

	/* DBA: the default, one set of eight thresholds never reached. */
	n = PDU(0x0a, 0x00);
	CHECK(n == 4 + 3 + 16 && OUT_IS(7, 0x11, 0x11, 0x11, 0x0a, 0x01, 0x02, 0xff) &&
	      out[7] == 0xff && out[22] == 0xff, "the default thresholds");
	n = PDU(0x0a, 0x02, 0x03, 0x03, 0x00, 0x10, 0x00, 0x20, 0x80, 0x01, 0x00);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x0a, 0x03, 0x01, 0x03, 0x03, 0x00, 0x10, 0x00, 0x20,
		     0x80, 0x01, 0x00), "three queue sets are echoed");
	n = PDU(0x0a, 0x00);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0x0a, 0x01, 0x03, 0x03, 0x00, 0x10, 0x00, 0x20, 0x80, 0x01, 0x00),
	      "and read back");
	CHECK(PDU(0x0a, 0x02, 0x05, 0xff) == 0 && c.dba_n == 3, "five queue sets are too many");
	CHECK(PDU(0x0a, 0x02, 0x02, 0x03, 0x00, 0x10) == 0 && c.dba_n == 3, "a set cut short changes nothing");

	/* Alarm state by event OAMPDU: ask, set, ask. */
	n = PDU(0xff, 0x01, 0x00, 0x01, 0x00, 0x04, 0, 0, 0, 0, 0x01, 0x05);
	CHECK(OUT_IS(n, 0x11, 0x11, 0x11, 0xff, 0x03, 0x00, 0x01, 0x00, 0x04, 0, 0, 0, 0, 0x01, 0x05, 0, 0, 0, 0),
	      "an alarm is off");
	n = PDU(0xff, 0x02, 0x00, 0x01, 0x00, 0x04, 0, 0, 0, 0, 0x01, 0x05, 0, 0, 0, 1);
	CHECK(n == 19 && out[18] == 1, "turned on");
	n = PDU(0xff, 0x04, 0x00, 0x01, 0x00, 0x04, 0, 0, 0, 0, 0x01, 0x05);
	CHECK(n == 23 && out[4] == 0x06 && out[15] == 0xff && out[19] == 0xff, "its thresholds");
	n = PDU(0xff, 0x05, 0x00, 0x01, 0x00, 0x04, 0, 0, 0, 0, 0x01, 0x05, 0, 0, 0, 7, 0, 0, 0, 3);
	CHECK(n == 23 && out[18] == 7 && out[22] == 3, "set and echoed");
	/* An alarm this end does not have reads as off, with no thresholds. */
	n = PDU(0xff, 0x01, 0x00, 0x01, 0x00, 0x04, 0, 0, 0, 0, 0x09, 0x99);
	CHECK(n == 19 && out[18] == 0, "an unknown alarm is off");
	/* The count is what was answered, not what was claimed. */
	n = PDU(0xff, 0x01, 0x00, 0x05, 0x00, 0x04, 0, 0, 0, 0, 0x01, 0x05);
	CHECK(n == 19 && out[5] == 0 && out[6] == 1, "five claimed, one there, one answered");
	CHECK(PDU(0xff, 0x09, 0x00, 0x00) == 0, "an unknown subtype");

	/* Opcodes that are answers, and ones that are nothing. */
	CHECK(PDU(0x02, 0xc7, 0x00, 0x01) == 0 && PDU(0x04, 0xc7, 0x00, 0x01) == 0, "responses are ignored");
	CHECK(PDU(0x77, 0x00) == 0 && c.cnt.unknown_op == 1, "an unknown opcode is counted");
}

/* ---- through a link -------------------------------------------------------- */

static struct {
	unsigned sends;
	uint8_t frame[OAM_MAX_FRAME];
	uint32_t len;
} hw;

static int hw_send(void *ctx, unsigned idx, const uint8_t *frame, uint32_t len)
{
	(void)ctx; (void)idx;
	hw.sends++;
	hw.len = len;
	memcpy(hw.frame, frame, len);
	return 0;
}
static int hw_nop1(void *ctx, unsigned idx, const uint8_t m[6]) { (void)ctx; (void)idx; (void)m; return 0; }
static int hw_nop2(void *ctx, unsigned idx) { (void)ctx; (void)idx; return 0; }
static int hw_nop3(void *ctx, unsigned idx, int on) { (void)ctx; (void)idx; (void)on; return 0; }

static const struct oam_hw hw_ops = {
	.send = hw_send, .reg_start = hw_nop1, .reg_drop = hw_nop2,
	.loopback = hw_nop3, .oam_up = hw_nop3,
};

static uint32_t olt_info(uint8_t *f, uint16_t flags, const struct oam_info *olt,
			 const struct oam_info *onu, const uint8_t *org, uint32_t org_len)
{
	static const uint8_t olt_mac[6] = { 0x00, 0x10, 0x20, 0x30, 0x40, 0x50 };
	uint32_t n = oam_put_hdr(f, olt_mac, flags, OAM_CODE_INFO);

	oam_put_info(f + n, OAM_TLV_LOCAL, olt);
	n += OAM_INFO_TLV_LEN;
	if (onu) {
		oam_put_info(f + n, OAM_TLV_REMOTE, onu);
		n += OAM_INFO_TLV_LEN;
	}
	memcpy(f + n, org, org_len);
	n += org_len;
	f[n++] = 0;
	return oam_pad(f, n, OAM_MAX_FRAME);
}

/* The whole of it as an OLT drives it: OAM discovery with the CTC TLV in
 * the Information OAMPDUs, then a get. */
static void test_through_link(void)
{
	static const uint8_t olt_mac[6] = { 0x00, 0x10, 0x20, 0x30, 0x40, 0x50 };
	static const uint8_t tlv_list[] = { 0xfe, 0x0b, 0x11, 0x11, 0x11, 0x01, 0x01, 0x11, 0x11, 0x11, 0x21 };
	static const uint8_t tlv_pick[] = { 0xfe, 0x07, 0x11, 0x11, 0x11, 0x01, 0x21 };
	struct oam_info local = { .revision = 1, .pdu_size = 1518, .version = 1,
				  .config = OAM_CFG_UNIDIR | OAM_CFG_LOOPBACK | OAM_CFG_VARS,
				  .oui = { 0x00, 0x13, 0x25 }, .vendor = { 0, 0, 0, 1 } };
	struct oam_info olt = { .revision = 1, .pdu_size = 1518, .version = 1,
				.config = OAM_CFG_ACTIVE | OAM_CFG_VARS,
				.oui = { 0x00, 0x0c, 0xd5 } };
	static struct oam_link l;
	static struct oam_org org;
	uint8_t f[OAM_MAX_FRAME];
	uint32_t n;

	fresh();
	memset(&hw, 0, sizeof hw);
	oam_link_init(&l, 0, mac, &local, &hw_ops);
	ctc_org(&org, &c);
	CHECK(oam_link_org_add(&l, &org) == 0, "the extension is added");
	oam_link_los(&l, 0, 0);

	/* The OLT opens: its Information with the CTC list. */
	n = olt_info(f, OAM_F_LOCAL_EVAL, &olt, NULL, tlv_list, sizeof tlv_list);
	oam_link_rx(&l, f, n, 100);
	CHECK(hw.sends == 1, "answered");
	CHECK(hw.frame[OAM_HDR_LEN + 32] == 0xfe && hw.frame[OAM_HDR_LEN + 33] == 27,
	      "with the version list after the two Information TLVs");
	/* It picks 2.1, and by now knows this end. */
	n = olt_info(f, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, &olt, &local, tlv_pick, sizeof tlv_pick);
	oam_link_rx(&l, f, n, 200);
	CHECK(hw.sends == 2 && hw.frame[OAM_HDR_LEN + 32] == 0xfe && hw.frame[OAM_HDR_LEN + 33] == 7 &&
	      hw.frame[OAM_HDR_LEN + 37] == 1, "the version is confirmed");
	CHECK(c.version == 0x21 && oam_disc_done(&l.disc), "OAM and CTC discovery are complete");

	/* A get of the chipset id. */
	n = oam_put_hdr(f, olt_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, OAM_CODE_ORG);
	memcpy(f + n, (const uint8_t[]){ 0x11, 0x11, 0x11, 0x01, 0xc7, 0x00, 0x03 }, 7);
	n = oam_pad(f, n + 7, OAM_MAX_FRAME);
	oam_link_rx(&l, f, n, 300);
	CHECK(hw.sends == 3 && hw.frame[OAM_OFF_CODE] == OAM_CODE_ORG, "an Organization Specific answer");
	CHECK(!memcmp(hw.frame + OAM_HDR_LEN, (const uint8_t[]){ 0x11, 0x11, 0x11, 0x02, 0xc7, 0x00, 0x03, 8,
		      0x04, 0x79, 0x96, 0x02, 0x03, 0x09, 0x08, 0x02 }, 16), "with the chipset id");
	CHECK(hw.len == 60, "padded to the shortest frame");

	/* The OLT falls silent: the link starts over, and so does CTC. */
	oam_link_tick(&l, 6000);
	CHECK(c.disc_state == 1 && c.version == 0, "a lost link resets the extension");
}

int main(void)
{
	test_discovery();
	test_get_identity();
	test_get_port();
	test_set();
	test_set_long();
	test_reset_and_power();
	test_auth();
	test_swdl();
	test_churning_dba_event();
	test_through_link();
	if (failures) {
		fprintf(stderr, "epon_ctc_test: %d FAILED\n", failures);
		return 1;
	}
	printf("epon_ctc_test: ok\n");
	return 0;
}

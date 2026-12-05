/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_status_test.c -- the status of oamd as text (src/epon/status.c), on
 * the host: which keys `oamd -s` has and in which order, what stands
 * behind the ones that count, and the list of what an OLT set through any
 * of the organisation extensions.
 */
#include "status.h"
#include "epon_oui_fixture.h"

static struct oam_link l;
static struct ctc ctc;
static struct tk tk;
static struct kt kt;
static struct pmc pmc;
static struct dasan dasan;
static struct gcom gcom;
static struct cortina cortina;
static struct oam_org o_gcom;
static struct status_in in;
static char text[24576];

static void fresh(void)
{
	static const struct oam_info local = { .revision = 1, .pdu_size = 1518, .version = 1 };
	static const struct ctc_cfg cfg;
	static const struct ctc_env env;

	oam_link_init(&l, 0, mac, &local, &hw_ops);
	ctc_init(&ctc, 0, mac, &cfg, &env);
	tk_init(&tk, mac, NULL, NULL);
	kt_init(&kt);
	pmc_init(&pmc);
	dasan_init(&dasan, NULL, "ONT", 0);
	gcom_org(&o_gcom, &gcom);
	cortina_init(&cortina);
	memset(&in, 0, sizeof in);
	in.state = "up";
	in.mac = mac;
	in.link = &l;
	in.ctc = &ctc;
	in.tk = &tk;
	in.kt = &kt;
	in.pmc = &pmc;
	in.dasan = &dasan;
	in.gcom = &gcom;
	in.cortina = &cortina;
}

/* The keys of the text, one a line, as "a b c". */
static const char *keys(void)
{
	static char k[4096];
	unsigned n = 0;
	const char *p = text;

	while (*p) {
		const char *e = strchr(p, '\n'), *sp = strchr(p, ' ');

		if (!e)
			break;
		if (sp && sp < e) {
			if (n)
				k[n++] = ' ';
			memcpy(k + n, p, (size_t)(sp - p));
			n += (unsigned)(sp - p);
		}
		p = e + 1;
	}
	k[n] = 0;
	return k;
}

static int has(const char *line)
{
	char want[UTIL_LINE_MAX + 2];
	const char *at;

	snprintf(want, sizeof want, "%s\n", line);
	at = strstr(text, want);
	return at && (at == text || at[-1] == '\n');
}

static void test_keys(void)
{
	unsigned n;

	/* A daemon that could ask the kernel nothing: what it has itself. */
	fresh();
	n = status_text(&in, text, sizeof text);
	CHECK(n == strlen(text) && n && text[n - 1] == '\n', "the text, its length, a line at its end");
	CHECK(!strcmp(keys(),
		      "state mac oam_complete ctc_version auth loopback register_tries register_refused "
		      "deregistered los oam_lost oam_completions oam_rx oam_tx oam_dropped oam_unanswered "
		      "ctc_get ctc_set ctc_set_unknown ctc_get_unknown ctc_downloads_discarded "
		      "tk_gets tk_sets tk_attributes tk_attributes_unknown kt_gets kt_sets kt_status_events "
		      "kt_window_events olt_sets_noted olt_sets_no_place tk_other_answers tk_unanswered "
		      "kt_unanswered gcom_answered cortina_get cortina_set cortina_answered pmc_answered "
		      "pmc_unknown pmc_dropped dasan_answered dasan_sets dasan_unknown dasan_images_dropped "
		      "dasan_image_blocks unknown_organisation driver_errors"),
	      "the keys of a link that has seen nothing, in their order");
	CHECK(has("state up") && has("mac 02:11:22:33:44:55") && has("ctc_version none") && has("auth none") &&
	      has("oam_complete 0") && has("olt_sets_noted 0"), "and what they say");

	/* What the kernel says of the line and of the link. */
	in.line_known = 1;
	in.signal = 1;
	in.laser = 1;
	in.host_link = 0;
	in.llid_known = 1;
	in.registered = 1;
	in.llid = 0x21;
	(void)status_text(&in, text, sizeof text);
	CHECK(has("signal 1") && has("laser 1") && has("host_link 0") && has("registered 1") && has("llid 0x0021"),
	      "the line and the link, when the kernel could be asked");
	CHECK(strstr(keys(), "state mac signal laser host_link registered llid oam_complete") == keys(),
	      "behind the address, in front of the rest");

	/* The counters each extension keeps. */
	tk.cnt.gets = 3;
	tk.cnt.others = 2;
	tk.u.unanswered = 1;
	tk.u.last_len = 3;
	memcpy(tk.u.last, "\x08\x01\x02", 3);
	kt.cnt.window_events = 4;
	pmc.answered = 5;
	pmc.sensed = 2;
	pmc.dropped = 6;
	dasan.silent = 7;
	dasan.images = 1;
	dasan.image_blocks = 9;
	gcom.answered = 8;
	cortina.set_req = 10;
	(void)status_text(&in, text, sizeof text);
	CHECK(has("tk_gets 3") && has("tk_other_answers 2") && has("tk_unanswered 1") &&
	      has("tk_last_unanswered 08 01 02") && has("kt_window_events 4"), "TK and KT");
	CHECK(has("pmc_answered 7") && has("pmc_dropped 6") && has("dasan_sets 7") &&
	      has("dasan_images_dropped 1") && has("dasan_image_blocks 9"), "PMC and Dasan, the two that were not shown before among them");
	CHECK(has("gcom_answered 8") && has("cortina_set 10"), "GCOM and Cortina");
}

static uint32_t ask_tk(const uint8_t *req, uint32_t n) { return ask(tk_pdu, &tk, (const uint8_t[]){ 0x00, 0x0d, 0xb6 }, req, n); }
static uint32_t ask_kt(const uint8_t *req, uint32_t n) { return ask(kt_pdu, &kt, (const uint8_t[]){ 0xaa, 0xaa, 0xaa }, req, n); }
static uint32_t ask_pmc(const uint8_t *req, uint32_t n) { return ask(pmc_pdu, &pmc, (const uint8_t[]){ 0x00, 0x0c, 0xd5 }, req, n); }
static uint32_t ask_dasan(const uint8_t *req, uint32_t n) { return ask(dasan_pdu, &dasan, (const uint8_t[]){ 0x00, 0xd0, 0xcb }, req, n); }
#define ASK(who, ...) ask_##who((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

static void test_sets(void)
{
	const char *p;

	/* A set through each: one list, in the order of the extensions. */
	fresh();
	(void)ASK(tk, 0x03, 0x07, 0x00, 0xd0, 0x01, 0x00);
	(void)ASK(kt, 0x03, 0xa7, 0x00, 0x02, 0x02, 0x01, 0x08);
	(void)ASK(pmc, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0x00, 0x00, 0x0a, 0x02, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00);
	(void)ASK(dasan, 0x09, 0x03, 0x01, 0x10);
	(void)cortina_pdu(NULL, &cortina, (const uint8_t[]){ 0x00, 0xa1, 0x02, 0x03, 0x36, 0x00, 0x01, 0x01, 0x01,
							      0xc7, 0x00, 0x13, 0x05, 0x40, 0x07, 0x00, 0x03, 0xe8 }, 18,
			  out, 1496, 0);
	util_set_put(&ctc.u, 0, 0, 0, 1, 5, (const uint8_t[]){ 0x01, 0x81, 0x00, 0x00, 0x64 }, 5, 5, 0);
	(void)status_text(&in, text, sizeof text);
	CHECK(has("olt_sets_noted 6") && has("olt_sets_no_place 0"), "six sets told");
	CHECK(has("olt_set CTC VLAN mode of the port (the port stays transparent): value 01 81 00 00 64"), "the one of CTC");
	CHECK(has("olt_set KT a7/0002 address learning limit: addresses 8"), "of KT");
	CHECK(has("olt_set PMC opcode 020a address learning limit: addresses 8"), "of PMC");
	CHECK(has("olt_set Dasan flag 0903 multicast channels: on at most 16"), "of Dasan");
	CHECK(has("olt_set Cortina c7/0013 storm control of the port: classes 0x07 rate 0x0003e8"), "of Cortina");
	p = strstr(text, "olt_set CTC ");
	CHECK(p && (p = strstr(p, "olt_set TK ")) && (p = strstr(p, "olt_set KT ")) && (p = strstr(p, "olt_set PMC ")) &&
	      (p = strstr(p, "olt_set Dasan ")) && strstr(p, "olt_set Cortina "), "CTC first, then TK, KT, PMC, Dasan and Cortina");
	CHECK(!strstr(text, "org_0") && !strstr(text, "olt_storm_control"), "no key by an OUI, and none of its own for storm control");
}

static void test_room(void)
{
	char small[64];
	unsigned n;

	fresh();
	memset(small, 0x7f, sizeof small);
	n = status_text(&in, small, 40);
	CHECK(n == 39 && small[39] == 0 && small[40] == 0x7f && !strncmp(small, "state up\nmac 02:11:22:33:44:55\n", 31),
	      "a buffer too small: cut, ended, and nothing behind it touched");
	CHECK(status_text(&in, small, 0) == 0 && small[0] == 's', "no buffer: nothing");
}

int main(void)
{
	test_keys();
	test_sets();
	test_room();
	if (failures) {
		fprintf(stderr, "epon_status_test: %d FAILED\n", failures);
		return 1;
	}
	printf("epon_status_test: ok\n");
	return 0;
}

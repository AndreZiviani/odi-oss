/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_oui_fixture.h -- what the tests of the organisation extensions of
 * oamd (src/epon/oui, one test an extension) share: the check, a request
 * as it arrives and its answer as it is compared, a link to send through,
 * stand-ins for the log and for what the hardware says, and, for a test
 * that includes epon_pairs.h in front of this, the tables of requests
 * and answers asked entry by entry. For those tests only.
 */
#ifndef ODI_TEST_EPON_OUI_FIXTURE_H
#define ODI_TEST_EPON_OUI_FIXTURE_H

#include "oui/util.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

/* ---- a request, and its answer -------------------------------------------- */

static const uint8_t mac[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
static uint8_t out[1500];

typedef uint32_t (*pdu_fn)(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
			   uint8_t *out, uint32_t room, uint32_t now_ms);

/* A request as it arrives: the OUI, the bytes, and the zeros that fill a
 * 60-byte frame (42 bytes behind the code). */
static inline uint32_t ask(pdu_fn pdu, void *priv, const uint8_t oui[3], const uint8_t *req, uint32_t n)
{
	uint8_t data[1500];
	uint32_t len = 3 + n;

	memset(data, 0, sizeof data);
	memcpy(data, oui, 3);
	memcpy(data + 3, req, n);
	if (len < 42)
		len = 42;
	memset(out, 0xee, sizeof out);
	return pdu(NULL, priv, data, len, out, 1496, 0);
}

/* The answer: all of it from the OUI on, all of it behind the OUI, or its
 * first bytes behind the OUI. */
#define OUT_IS(n, ...) ((n) == sizeof((const uint8_t[]){ __VA_ARGS__ }) && \
			!memcmp(out, (const uint8_t[]){ __VA_ARGS__ }, (n)))
#define ANS_IS(n, ...) ((n) == 3 + sizeof((const uint8_t[]){ __VA_ARGS__ }) && \
			!memcmp(out + 3, (const uint8_t[]){ __VA_ARGS__ }, (n) - 3))
#define STARTS(...) (!memcmp(out + 3, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ })))

/* ---- a link to send through ---------------------------------------------- */

/* What this end sent: how many frames since the count was last cleared,
 * the last of them, and the first four. */
static struct {
	unsigned sends;
	uint8_t frame[OAM_MAX_FRAME];
	uint32_t len;
	uint8_t burst[4][OAM_MAX_FRAME];
	uint32_t burst_len[4];
} hw;

static inline int hw_send(void *ctx, unsigned idx, const uint8_t *frame, uint32_t len)
{
	(void)ctx; (void)idx;
	if (hw.sends < 4) {
		hw.burst_len[hw.sends] = len;
		memcpy(hw.burst[hw.sends], frame, len);
	}
	hw.sends++;
	hw.len = len;
	memcpy(hw.frame, frame, len);
	return 0;
}
static inline int hw_nop1(void *ctx, unsigned idx, const uint8_t m[6]) { (void)ctx; (void)idx; (void)m; return 0; }
static inline int hw_nop2(void *ctx, unsigned idx) { (void)ctx; (void)idx; return 0; }
static inline int hw_nop3(void *ctx, unsigned idx, int on) { (void)ctx; (void)idx; (void)on; return 0; }

static const struct oam_hw hw_ops = {
	.send = hw_send, .reg_start = hw_nop1, .reg_drop = hw_nop2,
	.loopback = hw_nop3, .oam_up = hw_nop3,
};

static const uint8_t olt_mac[6] = { 0x00, 0x10, 0x20, 0x30, 0x40, 0x50 };

static inline uint32_t olt_info(uint8_t *f, uint16_t flags, const struct oam_info *olt,
			 const struct oam_info *onu)
{
	uint32_t n = oam_put_hdr(f, olt_mac, flags, OAM_CODE_INFO);

	oam_put_info(f + n, OAM_TLV_LOCAL, olt);
	n += OAM_INFO_TLV_LEN;
	if (onu) {
		oam_put_info(f + n, OAM_TLV_REMOTE, onu);
		n += OAM_INFO_TLV_LEN;
	}
	f[n++] = 0;
	return oam_pad(f, n, OAM_MAX_FRAME);
}

static inline uint32_t olt_org(uint8_t *f, const uint8_t *data, uint32_t n)
{
	uint32_t h = oam_put_hdr(f, olt_mac, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, OAM_CODE_ORG);

	memcpy(f + h, data, n);
	return oam_pad(f, h + n, OAM_MAX_FRAME);
}

/* A link with one extension on it and light on the fibre, before OAM
 * discovery; then the two information frames of an OLT that announces oui,
 * which complete it at 200 ms. */
static inline struct oam_info link_start(struct oam_link *l, struct oam_org *o)
{
	struct oam_info local = { .revision = 1, .pdu_size = 1518, .version = 1,
				  .config = OAM_CFG_LOOPBACK | OAM_CFG_VARS,
				  .oui = { 0x02, 0x11, 0x22 }, .vendor = { 0x22, 0x33, 0x44, 0x55 } };

	memset(&hw, 0, sizeof hw);
	oam_link_init(l, 0, mac, &local, &hw_ops);
	CHECK(oam_link_org_add(l, o) == 0, "the extension is added");
	oam_link_los(l, 0, 0);
	oam_link_tick(l, 50);
	return local;
}

static inline void link_discover(struct oam_link *l, const uint8_t oui[3], const struct oam_info *local)
{
	struct oam_info olt = { .revision = 1, .pdu_size = 1518, .version = 1,
				.config = OAM_CFG_ACTIVE | OAM_CFG_VARS };
	uint8_t f[OAM_MAX_FRAME];
	uint32_t n;

	memcpy(olt.oui, oui, 3);
	n = olt_info(f, OAM_F_LOCAL_EVAL, &olt, NULL);
	oam_link_rx(l, f, n, 100);
	n = olt_info(f, OAM_F_LOCAL_STABLE | OAM_F_REMOTE_STABLE, &olt, local);
	oam_link_rx(l, f, n, 200);
	CHECK(oam_disc_done(&l->disc) && hw.sends == 2, "OAM discovery is complete, in two frames of this end");
}

static inline void link_up(struct oam_link *l, struct oam_org *o, const uint8_t oui[3])
{
	struct oam_info local = link_start(l, o);

	link_discover(l, oui, &local);
}

/* ---- the log, and what the hardware says ---------------------------------- */

static char notes[40][UTIL_LINE_MAX];
static unsigned note_n;

static inline void note_fn(void *ctx, const char *line)
{
	(void)ctx;
	if (note_n < 40) {
		strncpy(notes[note_n], line, UTIL_LINE_MAX - 1);
		notes[note_n][UTIL_LINE_MAX - 1] = 0;
	}
	note_n++;
}

static inline int noted(const char *part)
{
	unsigned i;

	for (i = 0; i < note_n && i < 40; i++)
		if (strstr(notes[i], part))
			return 1;
	return 0;
}

static unsigned stats_calls;
static int stats_pon;

static inline int stats_fn(void *ctx, int pon, struct port_stats *s)
{
	unsigned i;

	(void)ctx;
	stats_calls++;
	stats_pon = pon;
	s->tx_uc = 100;
	s->tx_mc = 20;
	s->tx_bc = 3;
	s->tx_octets = 0x123456789aULL;
	s->tx_pause = 7;
	s->tx_coll_single = 11;
	s->tx_coll_late = 12;
	s->tx_coll_excess = 13;
	s->rx_uc = 1000;
	s->rx_mc = 200;
	s->rx_bc = 30;
	s->rx_octets = 5000;
	s->rx_pause = 9;
	s->rx_fcs = 4;
	s->rx_undersize = 5;
	s->rx_oversize = 6;
	for (i = 0; i < 7; i++) {
		s->tx_size[i] = 40 + i;
		s->rx_size[i] = 50 + i;
	}
	return 0;
}

static int link_state;
static inline int link_fn(void *ctx)
{
	(void)ctx;
	return link_state;
}

/* ---- the tables of requests and answers (epon_pairs.h) ------------------- */

#ifdef ODI_TEST_EPON_PAIRS_H

/* CRC-32 as zlib computes it. */
static inline uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
	uint32_t i;
	int k;

	for (i = 0; i < n; i++) {
		crc ^= p[i];
		for (k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
	}
	return crc;
}

/* Over the entries from..to-1: the length of its request, the request, the
 * length of its answer, the answer. first_req, when not NULL, stands in for
 * the request of entry 0. */
static inline uint32_t table_crc(const struct pair_table *t, unsigned from, unsigned to,
			  const uint8_t *first_req, unsigned first_len)
{
	uint32_t crc = ~0u;
	unsigned i;

	for (i = from; i < to; i++) {
		uint8_t b[256], len;
		unsigned n;

		if (i == 0 && first_req) {
			n = first_len;
			memcpy(b, first_req, n);
		} else {
			n = pair_hex_bytes(t->entry[i].req, b, sizeof b);
		}
		len = (uint8_t)n;
		crc = crc32_update(crc, &len, 1);
		crc = crc32_update(crc, b, n);
		n = pair_hex_bytes(t->entry[i].rsp, b, sizeof b);
		len = (uint8_t)n;
		crc = crc32_update(crc, &len, 1);
		crc = crc32_update(crc, b, n);
	}
	return ~crc;
}

/* A table is what it was: so many entries of the stock firmware, byte for
 * byte, and behind them the ones from the KT line. first_req, when not
 * NULL, stands in for the request of entry 0. */
static inline void table_pins(const struct pair_table *tab, unsigned stock, unsigned n,
			      uint32_t stock_crc, uint32_t line_crc, const uint8_t *first_req,
			      unsigned first_len)
{
	unsigned i;

	CHECK(tab->stock == stock && tab->n == n, "the entries of the stock firmware, and the ones from the KT line");
	CHECK(table_crc(tab, 0, tab->stock, first_req, first_len) == stock_crc, "the table starts with the stock one");
	CHECK(table_crc(tab, tab->stock, tab->n, NULL, 0) == line_crc, "the entries from the KT line");
	/* The text is hex and nothing else: a typo would cut an entry short. */
	for (i = 0; i < tab->n; i++) {
		const struct pair *e = &tab->entry[i];
		unsigned dq = 0, da = 0;
		const char *p;

		for (p = e->req; *p; p++)
			dq += *p != ' ';
		for (p = e->rsp; *p; p++)
			da += *p != ' ';
		CHECK(dq && dq == 2 * pair_hex_len(e->req) && da && da == 2 * pair_hex_len(e->rsp),
		      "a request and an answer are whole bytes");
	}
}

/* Every request of a table asked, and the answer held against the table's:
 * the same, or the same but for one zero byte at the end, either way.
 * prepare starts the extension afresh and may add to the request what the
 * entry leaves out; ask_it asks. */
struct table_result {
	unsigned asked, same, zero_more, zero_less;
};

static inline struct table_result table_ask(const struct pair_table *tab,
		void (*prepare)(const struct pair *e, uint8_t *req, unsigned *rn, const uint8_t *want),
		uint32_t (*ask_it)(const uint8_t *req, uint32_t n))
{
	struct table_result r = { 0, 0, 0, 0 };
	unsigned i;

	for (i = 0; i < tab->n; i++) {
		uint8_t req[128], want[256];
		unsigned rn = pair_hex_bytes(tab->entry[i].req, req, sizeof req);
		unsigned wn = pair_hex_bytes(tab->entry[i].rsp, want, sizeof want);
		uint32_t n;
		int ok;

		prepare(&tab->entry[i], req, &rn, want);
		n = ask_it(req, rn);
		r.asked++;
		ok = n >= 3 && !memcmp(out, tab->oui, 3);
		n = ok ? n - 3 : 0;
		if (ok && n == wn && !memcmp(out + 3, want, wn)) {
			r.same++;
		} else if (ok && n + 1 == wn && !memcmp(out + 3, want, n) && want[n] == 0) {
			r.zero_more++;  /* the table ends in a zero more */
		} else if (ok && n == wn + 1 && !memcmp(out + 3, want, wn) && out[3 + wn] == 0) {
			r.zero_less++;  /* the table is a zero short */
		} else {
			unsigned k;

			fprintf(stderr, "%s entry %u: asked ", tab->name, i);
			for (k = 0; k < rn; k++)
				fprintf(stderr, "%02x ", req[k]);
			fprintf(stderr, "\n  the table: ");
			for (k = 0; k < wn; k++)
				fprintf(stderr, "%02x ", want[k]);
			fprintf(stderr, "\n  answered:  ");
			for (k = 0; k < n; k++)
				fprintf(stderr, "%02x ", out[3 + k]);
			fprintf(stderr, "\n");
			CHECK(0, "a request of the table is answered as the table has it");
		}
	}
	return r;
}

#endif

#endif

/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The KT extended OAM, as the ONT of a KT line answers it. kt.h has what
 * it is and where its behaviour comes from. */
#include "kt.h"
#include "util_in.h"

#define OP_GET          0x01
#define OP_GET_RSP      0x02
#define OP_SET          0x03
#define OP_SET_RSP      0x04

#define BR_KT           0xa7
#define BR_KT_ACT       0xa9
#define BR_KT_PORT      0x36

#define W_NONE          0x80    /* in place of a width: no value, or done */
#define W_REFUSED       0x00    /* a set that ONT writes no code for */
#define KT_FAILED       0x86

/* ---- what a line says of a set -------------------------------------------- */

/* What a KT set asks for, in words. Returns 0 for a leaf that ONT has no
 * setting behind. */
static int say_kt(struct txt *x, const struct util_set *s)
{
	static const char *const storm[3] = { "broadcast", "unknown multicast", "unknown unicast" };
	unsigned i, n;

	if (s->branch == BR_KT_ACT) {
		switch (s->leaf) {
		case 0x01:
			x_s(x, "clear the statistics");
			return 1;
		case 0x02:
			x_s(x, "action 2 (nothing to the ONT)");
			return 1;
		case 0x03:
			x_s(x, "laser off:");
			if (!v8(s, 0)) {
				x_s(x, " cancelled (the ONT only logs this)");
			} else if (v8(s, 1) == 0xff) {
				x_s(x, " until told otherwise");
			} else {
				x_ku(x, "seconds", v8(s, 1) ? v8(s, 1) : 2);
			}
			return 1;
		default:
			return 0;
		}
	}
	switch (s->leaf) {
	case 0x01:
		x_s(x, "downstream rate limit of user port 1:");
		if (v8(s, 0))
			x_ku(x, "kbit/s", v24(s, 1));
		else
			x_s(x, " off");
		return 1;
	case 0x02:
		x_s(x, "address learning limit:");
		n = v8(s, 1);
		if (!v8(s, 0) || !n || n > 64) {
			x_ku(x, "operation", v8(s, 0));
			x_ku(x, "addresses", n);
			x_s(x, " (the ONT takes 64)");
		} else {
			x_ku(x, "addresses", n);
		}
		return 1;
	case 0x03:
		x_s(x, "user traffic:");
		x_s(x, v8(s, 0) ? " pass" : " block");
		x_ku(x, "action", v8(s, 0));
		return 1;
	case 0x12:
		x_s(x, "spanning tree on the user ports: ");
		x_s(x, on_off(v8(s, 0)));
		return 1;
	case 0x13:
		x_s(x, "loop detection: ");
		x_s(x, on_off(v8(s, 0)));
		if (v8(s, 0)) {
			x_ku(x, "interval s", v8(s, 1));
			x_ku(x, "block time s", v8(s, 2));
		}
		return 1;
	case 0x15:
		x_s(x, "static addresses:");
		if (s->len == 1) {
			x_s(x, " all removed");
			return 1;
		}
		n = v8(s, 0);
		x_ku(x, "count", n);
		for (i = 0; i < n && 1 + 6 * i + 6 <= s->kept; i++) {
			x_c(x, ' ');
			x_mac(x, &s->val[1 + 6 * i]);
		}
		return 1;
	case 0x18:
		x_s(x, "DHCP option handling: ");
		x_s(x, on_off(v8(s, 0)));
		return 1;
	case 0x1a:
		x_s(x, "optical power alarm of the OLT for this ONU:");
		x_s(x, v8(s, 0) == 1 ? " raised" : v8(s, 0) == 2 ? " cleared" : " (a value the ONT refuses)");
		return 1;
	case 0x1c:
		x_s(x, "time: ");
		x_u(x, v8(s, 0) * 100 + v8(s, 1));
		x_c(x, '-');
		x_h(x, v8(s, 2) / 10 * 16 + v8(s, 2) % 10, 2);
		x_c(x, '-');
		x_h(x, v8(s, 3) / 10 * 16 + v8(s, 3) % 10, 2);
		x_c(x, ' ');
		x_h(x, v8(s, 4) / 10 * 16 + v8(s, 4) % 10, 2);
		x_c(x, ':');
		x_h(x, v8(s, 5) / 10 * 16 + v8(s, 5) % 10, 2);
		x_c(x, ':');
		x_h(x, v8(s, 6) / 10 * 16 + v8(s, 6) % 10, 2);
		return 1;
	case 0x1e:
		x_s(x, "clear the statistics of ");
		if (v8(s, 0) == 0xff) {
			x_s(x, "every port");
		} else if (!v8(s, 0)) {
			x_s(x, "the PON port");
		} else {
			x_s(x, "user port ");
			x_u(x, v8(s, 0));
		}
		return 1;
	case 0x20:
		x_s(x, "forget the learned addresses");
		return 1;
	case 0x21:
		x_s(x, "IPv6 option 254 handling: ");
		x_s(x, on_off(v8(s, 0)));
		return 1;
	case 0x24:
		x_s(x, "storm limit, ");
		x_s(x, v8(s, 1) < 3 ? storm[v8(s, 1)] : "a kind the ONT refuses");
		x_s(x, ":");
		x_ku(x, "kbit/s", v16(s, 2));
		if (v8(s, 0) != 0xff)
			x_ku(x, "port (the ONT takes only all of them)", v8(s, 0));
		return 1;
	case 0x25:
		x_s(x, "storm limits: ");
		x_s(x, on_off(v8(s, 0)));
		return 1;
	case 0x26:
		x_s(x, "address kept on the PON side: ");
		for (i = 1; i < 7; i++) {
			if (i > 1)
				x_c(x, ':');
			x_h(x, v8(s, i), 2);
		}
		x_c(x, ' ');
		x_s(x, on_off(v8(s, 0)));
		return 1;
	case 0x27:
		x_s(x, "link fault counting of ");
		if (v8(s, 0) == 0xff) {
			x_s(x, "every user port");
		} else {
			x_s(x, "user port ");
			x_u(x, v8(s, 0));
		}
		x_s(x, ": ");
		x_s(x, on_off(v8(s, 1)));
		return 1;
	case 0x28:
		x_s(x, "leaf 28 (the ONT refuses it):");
		x_raw(x, s, s->len >= 0x80);
		return 1;
	case 0x2a:
	case 0x2b: {
		/* The upstream and the downstream rate threshold, a start and
		 * an end, each high byte first; a7/002b carries a mode in
		 * front of the start. */
		unsigned b = s->leaf == 0x2b ? 2 : 0;

		x_s(x, "reboot when idle:");
		x_ku(x, "from", v16(s, 4 + b));
		x_c(x, ':');
		x_h(x, v16(s, 6 + b) / 10 * 16 + v16(s, 6 + b) % 10, 2);
		x_ku(x, "to", v16(s, 8 + b));
		x_c(x, ':');
		x_h(x, v16(s, 10 + b) / 10 * 16 + v16(s, 10 + b) % 10, 2);
		x_ku(x, "while under kbit/s up", v16(s, 0));
		x_ku(x, "down", v16(s, 2));
		if (s->leaf == 0x2b)
			x_ku(x, "mode", v16(s, 4));
		return 1;
	}
	default:
		return 0;
	}
}

/* A KT set as a line: which leaf, and what it asks for. */
static void kt_line(struct txt *x, const struct util_set *s)
{
	util_desc_line(x, s, "KT", 0, say_kt);
}

/* ---- the leaves ----------------------------------------------------------- */

/* The leaves a set of which that ONT answers. */
static int kt_settable(uint8_t branch, uint16_t leaf)
{
	static const uint8_t a7[] = {
		0x01, 0x02, 0x03, 0x12, 0x13, 0x15, 0x18, 0x1a, 0x1c, 0x1e, 0x20, 0x21, 0x24,
		0x25, 0x26, 0x27, 0x28, 0x2a, 0x2b,
	};
	unsigned i;

	if (leaf > 0xff)
		return 0;
	if (branch == BR_KT_ACT)
		return leaf >= 1 && leaf <= 3;
	for (i = 0; i < sizeof a7; i++)
		if (a7[i] == leaf)
			return 1;
	return 0;
}

/* The counters of a port as KT leaf 1d has them: fifteen numbers. */
static void kt_stats(struct kt *t, struct wr *w, unsigned port)
{
	struct port_stats s;

	(void)util_stats_of(&t->u, port, &s);
	wr_b(w, 0x7b);
	wr_b(w, (uint8_t)port);
	wr_16(w, 0x7fff);
	wr_64(w, s.tx_uc + s.tx_mc + s.tx_bc);
	wr_64(w, s.tx_octets);
	wr_64(w, s.tx_uc);
	wr_64(w, s.tx_mc);
	wr_64(w, s.tx_bc);
	wr_64(w, 0);
	wr_64(w, s.rx_uc + s.rx_mc + s.rx_bc);
	wr_64(w, s.rx_octets);
	wr_64(w, s.rx_uc);
	wr_64(w, s.rx_mc);
	wr_64(w, s.rx_bc);
	wr_64(w, s.rx_oversize);
	wr_64(w, s.rx_undersize);
	wr_64(w, s.rx_fcs);
	wr_64(w, s.rx_pause);
}

/* One leaf of a get behind its descriptor (already written). arg is the
 * second of the two request bytes some leaves take, sel the port a selector
 * in front of the descriptor named (-1: none). 0 when that ONT has no
 * answer for the leaf, and the whole request then gets none. */
static int kt_get_value(struct kt *t, struct wr *w, uint16_t leaf, uint8_t arg, int sel,
			uint32_t now_ms)
{
	unsigned port, i, first = 1;
	uint8_t v[10];

	switch (leaf) {
	case 0x01:
		if (!t->ds_on) {
			wr_b(w, 1);
			wr_b(w, 0);
		} else {
			wr_b(w, 4);
			wr_b(w, 1);
			wr_bytes(w, t->ds_rate, 3);
		}
		return 1;
	case 0x02:
		if (!t->limit_on) {
			wr_b(w, 1);
			wr_b(w, 0);
		} else {
			wr_b(w, 2);
			wr_b(w, 1);
			wr_b(w, t->limit);
		}
		return 1;
	case 0x03:              /* reads 0 whatever was set */
		wr_b(w, 1);
		wr_b(w, 0);
		return 1;
	case 0x04:
		wr_b(w, 6);
		wr_zero(w, 6);
		return 1;
	case 0x05:              /* 130 bytes that ONT never fills */
		wr_b(w, 0x82);
		wr_zero(w, 130);
		return 1;
	case 0x14:              /* a width of 42 in front of 122 */
		wr_b(w, 0x2a);
		wr_zero(w, 122);
		return 1;
	case 0x11:
		/* The one leaf that takes the port of a selector, and gives
		 * it back in front of each answer. */
		if (sel < 0) {
			wr_b(w, KT_FAILED);
			return 1;
		}
		w->n -= 3;
		for (port = 1; port <= KT_PORTS; port++) {
			if (sel != 0xff && (unsigned)sel != port)
				continue;
			wr_desc(w, BR_KT_PORT, 1);
			wr_b(w, 1);
			wr_b(w, (uint8_t)port);
			wr_desc(w, BR_KT, leaf);
			wr_b(w, 0x5a);
			wr_zero(w, 122);
			first = 0;
		}
		if (first) {
			wr_desc(w, BR_KT_PORT, 1);
			wr_b(w, 1);
			wr_b(w, (uint8_t)sel);
			wr_desc(w, BR_KT, leaf);
			wr_b(w, 0x5a);
			wr_zero(w, 122);
		}
		return 1;
	case 0x12:
		wr_b(w, 1);
		wr_b(w, t->rstp);
		return 1;
	case 0x13:
		if (!t->loop[0]) {
			wr_b(w, 1);
			wr_b(w, 0);
		} else {
			wr_b(w, 3);
			wr_bytes(w, t->loop, 3);
		}
		return 1;
	case 0x15:
		wr_b(w, (uint8_t)(6 * t->statics + 1));
		wr_b(w, t->statics);
		for (i = 0; i < t->statics; i++)
			wr_bytes(w, t->static_mac[i], 6);
		return 1;
	case 0x16:
		/* The state of the event this end sends when discovery is
		 * complete, as the ONT of the line sent it: raised. */
		wr_b(w, 1);
		wr_b(w, 0x01);
		return 1;
	case 0x17:              /* no voltage monitor */
		wr_b(w, 1);
		wr_b(w, 0xff);
		return 1;
	case 0x18:
		wr_b(w, 1);
		wr_b(w, t->dhcp);
		return 1;
	case 0x19:              /* the learned addresses: none are told */
		wr_b(w, W_NONE);
		return 1;
	case 0x1a:
		wr_b(w, 1);
		wr_b(w, t->alarm);
		return 1;
	case 0x1b:
		/* The five diagnostic values of the transceiver. */
		wr_b(w, 10);
		if (t->optics && t->optics(t->optics_ctx, v) == 0)
			wr_bytes(w, v, 10);
		else
			wr_zero(w, 10);
		return 1;
	case 0x1d:
		if (arg > KT_PORTS)
			wr_b(w, KT_FAILED);
		else
			kt_stats(t, w, arg);
		return 1;
	case 0x21:
		wr_b(w, 1);
		wr_b(w, t->ipv6);
		return 1;
	case 0x22:              /* the learned addresses of a port: none */
		wr_b(w, (arg == 0xff || (arg >= 1 && arg <= KT_PORTS)) ? W_NONE : KT_FAILED);
		return 1;
	case 0x23:              /* answered under the number of another leaf */
		w->n -= 3;
		wr_desc(w, BR_KT, 0x1d);
		wr_b(w, KT_FAILED);
		return 1;
	case 0x24:
		/* Three numbers a port; for every port (ff) each behind a
		 * descriptor of its own. The first descriptor is there. */
		if (arg != 0xff && !(arg >= 1 && arg <= KT_PORTS)) {
			wr_b(w, KT_FAILED);
			wr_b(w, arg);
			wr_zero(w, 6);
			return 1;
		}
		for (port = 1; port <= KT_PORTS; port++) {
			if (arg != 0xff && arg != port)
				continue;
			if (!first)
				wr_desc(w, BR_KT, leaf);
			first = 0;
			wr_b(w, 7);
			wr_b(w, (uint8_t)port);
			for (i = 0; i < KT_RATES; i++)
				wr_16(w, t->rate[port - 1][i]);
		}
		return 1;
	case 0x25:
		wr_b(w, 1);
		wr_b(w, t->storm);
		return 1;
	case 0x26:
		wr_b(w, 7);
		wr_bytes(w, t->mac, 7);
		return 1;
	case 0x27:
	case 0x29:
		/* A port: how often its link failed (never, here), or
		 * whether that is counted. */
		if (arg != 0xff && !(arg >= 1 && arg <= KT_PORTS)) {
			wr_b(w, KT_FAILED);
			return 1;
		}
		for (port = 1; port <= KT_PORTS; port++) {
			if (arg != 0xff && arg != port)
				continue;
			if (!first)
				wr_desc(w, BR_KT, leaf);
			first = 0;
			if (leaf == 0x27) {
				wr_b(w, 5);
				wr_b(w, (uint8_t)port);
				wr_zero(w, 4);
			} else {
				wr_b(w, 2);
				wr_b(w, (uint8_t)port);
				wr_b(w, t->fault[port - 1]);
			}
		}
		if (arg == 0xff) {
			wr_desc(w, BR_KT, leaf);
			wr_b(w, W_NONE);
		}
		return 1;
	case 0x28:
		wr_b(w, KT_FAILED);
		return 1;
	case 0x2b:
		/* The idle-reboot window read back: the mode (0xffff until a
		 * set was taken), the upstream and the downstream threshold,
		 * a start and an end. Seven numbers, each high byte first. */
		wr_b(w, 14);
		wr_16(w, t->rb_mode);
		wr_16(w, t->rb_up);
		wr_16(w, t->rb_dn);
		wr_16(w, t->rb_sh);
		wr_16(w, t->rb_sm);
		wr_16(w, t->rb_eh);
		wr_16(w, t->rb_em);
		return 1;
	case 0x2c: {
		/* How long this stick has been up: days (four bytes, high byte
		 * first), hours, minutes. */
		uint32_t sec = t->uptime ? t->uptime(t->uptime_ctx) : now_ms / 1000u;
		uint32_t days = sec / 86400u;

		wr_b(w, 6);
		wr_16(w, days >> 16);
		wr_16(w, days);
		wr_b(w, (uint8_t)(sec / 3600u % 24u));
		wr_b(w, (uint8_t)(sec / 60u % 60u));
		return 1;
	}
	default:
		return 0;
	}
}

static uint32_t kt_get(struct kt *t, const uint8_t *req, uint32_t rem, struct wr *w,
		       uint32_t now_ms)
{
	/* The argument of the leaves that take one: the two bytes behind
	 * the first descriptor, wherever the leaf itself stands. */
	uint8_t arg = rem >= 5 ? req[4] : 0;
	const uint8_t *p = req;
	int any = 0, sel = -1;

	while (rem > 3) {
		uint16_t leaf = (uint16_t)((p[1] << 8) | p[2]);

		if (p[0] == BR_KT_PORT) {
			if (leaf != 1 || rem < 5)
				return 0;
			sel = p[4];
			p += 5;
			rem -= 5;
			continue;
		}
		if (p[0] != BR_KT)
			break;
		/* The longest answer: the 126 bytes of leaf 11 for each of
		 * four ports. */
		if (!wr_fits(w, 4 * 131 + 8))
			break;
		wr_desc(w, BR_KT, leaf);
		if (leaf > 0xff || !kt_get_value(t, w, leaf, arg, sel, now_ms))
			return 0;
		sel = -1;
		t->cnt.attrs++;
		any = 1;
		p += 3;
		rem -= 3;
		if (rem <= 2)
			break;
	}
	if (!any)
		return 0;
	t->cnt.gets++;
	return w->n;
}

/* What a KT set leaves behind for the gets that follow, and its code: 80,
 * 86 where that ONT refuses the value, 00 where it says nothing. Nothing
 * here reaches the hardware. */
/* The time of day the OLT set, brought up to now_ms. (By what has passed
 * since the last time: the clock of the daemon starts over after 49 days,
 * a tick comes twenty times a second.) */
static void kt_clock_run(struct kt *t, uint32_t now_ms)
{
	uint32_t d = now_ms - t->clock_ms + t->clock_rem;

	t->clock_ms = now_ms;
	t->clock_sec = (t->clock_sec + d / 1000u) % 86400u;
	t->clock_rem = d % 1000u;
}

static uint8_t kt_set_keep(struct kt *t, uint8_t branch, uint16_t leaf, const uint8_t *v,
			   uint32_t vlen, uint32_t avail, uint32_t now_ms)
{
	uint32_t n = vlen >= 0x80 ? 0 : (vlen < avail ? vlen : avail);
	uint32_t v0 = n ? v[0] : 0, v1 = n > 1 ? v[1] : 0, u;
	unsigned port, i;

	if (branch == BR_KT_ACT)
		return W_NONE;
	switch (leaf) {
	case 0x01:
		u = n >= 4 ? (((uint32_t)v[1] << 16) | ((uint32_t)v[2] << 8) | v[3]) : 0;
		if (v0 && u > 1000000u)
			return KT_FAILED;
		t->ds_on = v0 != 0;
		for (i = 0; i < 3; i++)
			t->ds_rate[i] = (v0 && n >= 4) ? v[1 + i] : 0;
		return W_NONE;
	case 0x02:
		t->limit_on = 1;
		t->limit = (uint8_t)((!v0 || !v1 || v1 > 64) ? 64 : v1);
		return W_NONE;
	case 0x12:
		t->rstp = (uint8_t)v0;       /* read back as it came */
		return W_NONE;
	case 0x13:
		t->loop[0] = (uint8_t)v0;
		t->loop[1] = (uint8_t)v1;
		t->loop[2] = n > 2 ? v[2] : 0;
		return W_NONE;
	case 0x15:
		t->statics = 0;
		if (vlen == 1)
			return W_REFUSED;       /* cleared, and no code written */
		for (i = 0; i < v0 && i < KT_STATIC_MACS && 1 + 6 * i + 6 <= n; i++) {
			unsigned k;

			for (k = 0; k < 6; k++)
				t->static_mac[i][k] = v[1 + 6 * i + k];
			t->statics++;
		}
		return W_NONE;
	case 0x18:
		if (v0 > 1)
			return KT_FAILED;
		t->dhcp = (uint8_t)v0;
		return W_NONE;
	case 0x1a:
		if (v0 != 1 && v0 != 2)
			return KT_FAILED;
		t->alarm = (uint8_t)v0;
		return W_NONE;
	case 0x1c:
		if (n < 7 || v0 * 100u + v1 > 9999u || v[2] < 1 || v[2] > 12 || v[3] < 1 ||
		    v[3] > 31 || v[4] > 23 || v[5] > 59 || v[6] > 59)
			return KT_FAILED;
		/* Not the clock of the stick: the time of day the idle-reboot
		 * window is held against (kt_tick()). */
		t->clock_set = 1;
		t->clock_sec = v[4] * 3600u + v[5] * 60u + v[6];
		t->clock_ms = now_ms;
		t->clock_rem = 0;
		return W_NONE;
	case 0x1e:
		return (v0 <= KT_PORTS || v0 == 0xff) ? W_NONE : KT_FAILED;
	case 0x20:
		return vlen == 0 ? W_NONE : KT_FAILED;
	case 0x21:
		t->ipv6 = (uint8_t)v0;
		return W_NONE;
	case 0x24:
		if (n < 4 || v0 != 0xff || v1 >= KT_RATES || !t->storm)
			return KT_FAILED;
		u = ((uint32_t)v[2] << 8) | v[3];
		if (u < 8)
			u = 8;
		for (port = 0; port < KT_PORTS; port++)
			t->rate[port][v1] = (uint16_t)u;
		return W_NONE;
	case 0x25:
		if (v0 > 1)
			return KT_FAILED;
		if (v0 && !t->storm)
			for (port = 0; port < KT_PORTS; port++) {
				t->rate[port][0] = 0x03cc;
				t->rate[port][1] = 0x00b6;
				t->rate[port][2] = 0x00b6;
			}
		t->storm = (uint8_t)v0;
		return W_NONE;
	case 0x26:
		if (v0 > 1)
			return KT_FAILED;
		for (i = 0; i < 7; i++)
			t->mac[i] = i < n ? v[i] : 0;
		return W_NONE;
	case 0x27:
		if (!(v0 == 0xff || (v0 >= 1 && v0 <= KT_PORTS)) || v1 > 1)
			return KT_FAILED;
		for (port = 1; port <= KT_PORTS; port++)
			if (v0 == 0xff || v0 == port)
				t->fault[port - 1] = (uint8_t)v1;
		return W_NONE;
	case 0x28:
		return KT_FAILED;
	case 0x2a:
	case 0x2b: {
		/* The upstream and the downstream rate threshold, then a start
		 * and an end as hours and minutes, each number its high byte
		 * first. a7/002b carries a mode in front of the start; a7/002a
		 * has none and stands for mode 0. A mode above 3 and a window
		 * that ends before it starts are refused and change nothing;
		 * one that ends as it starts is refused and switches the
		 * window off. Kept for the get; all that comes of it here is
		 * the event at its end (kt_tick()). */
		unsigned b = leaf == 0x2b ? 2 : 0;    /* the mode pushes the rest along */
		uint32_t mode = b ? (n >= 6 ? (((uint32_t)v[4] << 8) | v[5]) : 0) : 0;
		uint32_t up = n >= 2 ? (((uint32_t)v[0] << 8) | v[1]) : 0;
		uint32_t dn = n >= 4 ? (((uint32_t)v[2] << 8) | v[3]) : 0;
		uint32_t h1 = n >= 6 + b ? (((uint32_t)v[4 + b] << 8) | v[5 + b]) : 0;
		uint32_t m1 = n >= 8 + b ? (((uint32_t)v[6 + b] << 8) | v[7 + b]) : 0;
		uint32_t h2 = n >= 10 + b ? (((uint32_t)v[8 + b] << 8) | v[9 + b]) : 0;
		uint32_t m2 = n >= 12 + b ? (((uint32_t)v[10 + b] << 8) | v[11 + b]) : 0;
		uint32_t start = h1 * 60 + m1, end = h2 * 60 + m2;

		if (mode > 3)
			return KT_FAILED;
		if (h1 > 23 || h2 > 23 || m1 > 59 || m2 > 59 || start > end)
			return KT_FAILED;
		if (start == end) {
			t->rb_on = 0;
			return KT_FAILED;
		}
		/* A window set in the very minute it starts in is kept as
		 * starting a minute later. */
		if (t->clock_set) {
			kt_clock_run(t, now_ms);
			if (t->clock_sec / 60u == start)
				start++;
		}
		t->rb_mode = (uint16_t)mode;
		t->rb_up = (uint16_t)up;
		t->rb_dn = (uint16_t)dn;
		t->rb_sh = (uint16_t)(start / 60u);
		t->rb_sm = (uint16_t)(start % 60u);
		t->rb_eh = (uint16_t)h2;
		t->rb_em = (uint16_t)m2;
		/* Modes 2 and 3 put the start off by up to half an hour, by
		 * chance there, by the clock here. */
		t->rb_delay = (uint16_t)((mode == 2 || mode == 3) ? now_ms % 30u : 0);
		t->rb_next = 0;
		t->rb_last = 0xffff;
		t->rb_on = 1;
		return W_NONE;
	}
	default:
		return W_NONE;
	}
}

/* The KT sets that are an order or a notice and no setting: a line each
 * time. */
static int kt_is_order(uint8_t branch, uint16_t leaf)
{
	if (branch == BR_KT_ACT)
		return 1;
	return leaf == 0x1a || leaf == 0x1c || leaf == 0x1e || leaf == 0x20;
}

/* A KT set is one descriptor, and its answer the descriptor with a code. */
static uint32_t kt_set(struct kt *t, const uint8_t *req, uint32_t rem, struct wr *w,
		       uint32_t now_ms)
{
	uint16_t leaf, idx = 0;
	uint32_t vlen, avail;

	if (rem < 4 || (req[0] != BR_KT && req[0] != BR_KT_ACT))
		return 0;
	leaf = (uint16_t)((req[1] << 8) | req[2]);
	if (!kt_settable(req[0], leaf))
		return 0;
	vlen = req[3];
	avail = vlen >= 0x80 ? 0 : (vlen + 4 > rem ? rem - 4 : vlen);
	wr_desc(w, req[0], leaf);
	wr_b(w, kt_set_keep(t, req[0], leaf, req + 4, vlen, avail, now_ms));
	/* A place a kind of storm, and a place a port of the fault counts:
	 * each has a value of its own. */
	if (req[0] == BR_KT && leaf == 0x24 && avail >= 2)
		idx = req[5];
	else if (req[0] == BR_KT && leaf == 0x27 && avail >= 1)
		idx = req[4];
	util_set_put_desc(&t->u, req[0], leaf, 0, idx, req + 4, vlen, avail, kt_is_order(req[0], leaf));
	t->cnt.attrs++;
	t->cnt.sets++;
	return w->n;
}

/* ---- what it sends of its own accord -------------------------------------- */

/* The status event of a discovery: once, and only to a TK OLT (kt.h). */
static void kt_status_event(struct oam_link *l, struct kt *t, uint32_t now_ms)
{
	static const uint8_t event[9] = { 0xaa, 0xaa, 0xaa, 0x0f, 0x02, 0x03, 0x01, 0x00, 0x00 };
	static const uint8_t oui_tk[3] = { 0x00, 0x0d, 0xb6 };
	unsigned i;

	if (t->event_sent)
		return;
	for (i = 0; i < 3; i++)
		if (l->disc.remote.oui[i] != oui_tk[i])
			return;
	if (oam_link_send_org(l, event, sizeof event, now_ms) == 0) {
		t->event_sent = 1;
		t->cnt.events++;
	}
}

/* A round of the idle-reboot window (kt.h): one starts in the minute the
 * window starts in, the mode's delay added, and each busy round sets the
 * next five minutes on; the one that comes within a minute of the end is
 * the last, and tells the OLT that the window is over and nothing
 * rebooted. As with that ONT: a round whose minute goes by unseen is lost,
 * and the window with it until the next day; and a round that sets the
 * next past midnight ends the window for good, until it is set again.
 * (Unlike it: a window a minute long gets one event, not one a tick.) */
static void kt_window_round(struct oam_link *l, struct kt *t, uint32_t now_ms)
{
	static const uint8_t event[7] = { 0xaa, 0xaa, 0xaa, 0x0f, 0x0b, 0x01, 0x00 };
	uint32_t now, start, end;

	if (!t->clock_set || !t->rb_on)
		return;
	now = t->clock_sec / 60u;
	start = t->rb_sh * 60u + t->rb_sm + t->rb_delay;
	end = t->rb_eh * 60u + t->rb_em;
	if (t->rb_last != now)
		t->rb_last = 0xffff;
	if (t->rb_next < start)
		t->rb_next = (uint16_t)start;
	if (now != t->rb_next || t->rb_last == now)
		return;
	t->rb_last = (uint16_t)now;
	if (now + 1 < end) {
		t->rb_next = (uint16_t)(now + 5);
		return;
	}
	t->rb_next = 0;
	if (oam_link_send_org(l, event, sizeof event, now_ms) == 0) {
		t->cnt.window_events++;
		if (t->u.note)
			t->u.note(t->u.note_ctx, "KT event sent: the idle-reboot window is over, nothing rebooted");
	}
}

void kt_tick(struct oam_link *l, void *priv, uint32_t now_ms)
{
	struct kt *t = priv;

	if (t->clock_set)
		kt_clock_run(t, now_ms);
	if (!l || !l->up) {
		/* Discovery is not complete, or no longer: the next one
		 * gets its event. */
		t->event_sent = 0;
		return;
	}
	kt_status_event(l, t, now_ms);
	kt_window_round(l, t, now_ms);
}

/* ---- the extension -------------------------------------------------------- */

static void kt_defaults(struct kt *t)
{
	unsigned i;

	util_forget(&t->u);
	for (i = 0; i < KT_PORTS; i++) {
		t->rate[i][0] = 0x03cc;
		t->rate[i][1] = 0x00b6;
		t->rate[i][2] = 0x00b6;
		t->fault[i] = 1;
	}
	t->ds_on = 0;
	t->limit_on = 1;
	t->limit = 5;
	t->rstp = 0;
	t->loop[0] = 1;                 /* on, every 2 s, a port blocked 600 s: */
	t->loop[1] = 2;                 /* the low byte of 600 is what is read */
	t->loop[2] = 0x58;
	t->statics = 0;
	t->dhcp = 1;                    /* what the stock table of this stick reads */
	t->ipv6 = 0;
	t->alarm = 2;
	t->storm = 1;
	t->mac[0] = 1;
	for (i = 1; i < 7; i++)
		t->mac[i] = 0;
	t->rb_mode = 0xffff;            /* the window unconfigured, as that ONT starts */
	t->rb_up = t->rb_dn = 0;
	t->rb_sh = t->rb_sm = t->rb_eh = t->rb_em = 0;
	t->rb_on = 0;
	t->rb_delay = t->rb_next = 0;
	t->rb_last = 0xffff;
	t->clock_set = 0;
	t->clock_sec = t->clock_ms = t->clock_rem = 0;
}

void kt_init(struct kt *t)
{
	uint8_t *b = (uint8_t *)t;
	unsigned i;

	for (i = 0; i < sizeof *t; i++)
		b[i] = 0;
	util_init(&t->u, "kt", kt_line, t->set, KT_SETS, KT_SET_KEEP);
	kt_defaults(t);
}

void kt_optics(struct kt *t, int (*fn)(void *ctx, uint8_t out[10]), void *ctx)
{
	t->optics = fn;
	t->optics_ctx = ctx;
}

void kt_uptime(struct kt *t, uint32_t (*fn)(void *ctx), void *ctx)
{
	t->uptime = fn;
	t->uptime_ctx = ctx;
}

void kt_reset(struct oam_link *l, void *priv)
{
	struct kt *t = priv;

	(void)l;
	kt_defaults(t);
	t->event_sent = 0;
}

uint32_t kt_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		uint8_t *out, uint32_t room, uint32_t now_ms)
{
	struct kt *t = priv;
	struct wr w = { out, 0, room };
	uint32_t n = 0;

	(void)l;
	if (len < 3)
		return 0;
	if (len >= 4 && room >= 8 && (data[3] == OP_GET || data[3] == OP_SET)) {
		wr_bytes(&w, data, 3);
		wr_b(&w, data[3] == OP_GET ? OP_GET_RSP : OP_SET_RSP);
		n = data[3] == OP_GET ? kt_get(t, data + 4, len - 4, &w, now_ms) :
					kt_set(t, data + 4, len - 4, &w, now_ms);
	}
	if (!n)
		util_unanswered(&t->u, data, len);
	return n;
}

void kt_org(struct oam_org *o, struct kt *t)
{
	o->oui[0] = 0xaa;
	o->oui[1] = 0xaa;
	o->oui[2] = 0xaa;
	o->name = "kt";
	o->priv = t;
	o->info = 0;
	o->pdu = kt_pdu;
	o->reset = kt_reset;
	o->tick = kt_tick;
}

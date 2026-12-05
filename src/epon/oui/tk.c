/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The TK extended OAM, as the ONT of a KT line answers it. tk.h has what
 * it is and where its behaviour comes from. */
#include "tk.h"
#include "util_in.h"

#define OP_INFO         0x00
#define OP_GET          0x01
#define OP_GET_RSP      0x02
#define OP_SET          0x03
#define OP_SET_RSP      0x04
#define OP_MC_A         0x05    /* the multicast request, under either number */
#define OP_MC_B         0x06
#define OP_MC_RSP       0x07

#define BR_OBJ          0x06
#define BR_ATTR         0x07
#define BR_ACT          0x09

#define W_NONE          0x80    /* in place of a width: no value, or done */
#define W_FAILED        0xa0    /* the ONT could not do it */
#define W_UNSUPPORTED   0xa1
#define W_REFUSED       0x00    /* a set of a width the ONT does not take */

#define PORT_ONU        0x10    /* the port number that stands for the whole ONU */

/* The ONT adds no descriptor once its answer is this long. */
#define ANSWER_STOP     (0x5ecu - 18u)

/* ---- what a line says of a set -------------------------------------------- */

/* The technology words of the autonegotiation attribute, as that ONT takes
 * them. */
static const char *tech_name(uint32_t t)
{
	switch (t) {
	case 0x0138: return "PAUSE (flow control on)";
	case 0x0028:
	case 0x0192: return "1000 Mbit/s full duplex";
	case 0x0019: return "100 Mbit/s half duplex";
	case 0x00fc: return "100 Mbit/s full duplex";
	case 0x008e: return "10 Mbit/s full duplex";
	case 0x000e: return "10 Mbit/s half duplex";
	default: return 0;
	}
}

/* What a TK set asks for, in words. Returns 0 for a leaf that ONT has no
 * setting behind. */
static int say_tk(struct txt *x, const struct util_set *s)
{
	unsigned i, n;

	if (s->branch == BR_ATTR) {
		switch (s->leaf) {
		case 0x00a8:
			x_s(x, "report threshold:");
			x_ku(x, "threshold", v16(s, 0));
			return 1;
		case 0x0082:
		case 0x00d1:
			x_s(x, s->leaf == 0x0082 ? "address table size:" : "address learning limit:");
			x_ku(x, "addresses", v16(s, 0));
			if (!v16(s, 0) || v16(s, 0) > 64)
				x_s(x, " (the ONT takes 64)");
			return 1;
		case 0x0083:
			x_s(x, "address age time:");
			x_ku(x, "value", v16(s, 0));
			return 1;
		case 0x00d0:
			x_s(x, "address learning mode:");
			x_ku(x, "mode", v8(s, 0));
			return 1;
		case 0x00a2:
			x_s(x, "encryption key expiry:");
			x_ku(x, "value", v16(s, 0));
			return 1;
		case 0x00c3:
			x_s(x, "bridge mode:");
			x_ku(x, "mode", v8(s, 0));
			switch (v8(s, 0)) {
			case 0:
			case 3: x_s(x, " (loop detection on, spanning tree off)"); break;
			case 1: x_s(x, " (spanning tree frames left to the switch)"); break;
			case 2: x_s(x, " (loop detection off, spanning tree on)"); break;
			default: x_s(x, " (nothing to the ONT)"); break;
			}
			return 1;
		case 0x001a:
			x_s(x, "port enable:");
			x_s(x, v8(s, 0) ? " up" : " down");
			return 1;
		case 0x00b8:
			x_s(x, "downstream rate limit:");
			if (v32(s, 4))
				x_ku(x, "kbit/s", v32(s, 4));
			else
				x_s(x, " none (rate 0)");
			x_ku(x, "burst", v16(s, 8));
			x_kh(x, "traffic type", v8(s, 0), 2);
			x_kh(x, "queues", v8(s, 3), 2);
			x_ku(x, "shapers", v8(s, 2));
			return 1;
		case 0x00b9:
			x_s(x, "upstream rate limit:");
			if (s->len >= 7 && v32(s, 3))
				x_ku(x, "kbit/s", v32(s, 3));
			else if (s->len >= 7)
				x_s(x, " none (rate 0)");
			else
				x_s(x, " no rate given");
			x_kh(x, "traffic type", v8(s, 2), 2);
			x_ku(x, "levels", v8(s, 1));
			return 1;
		case 0x00bc:
			x_s(x, "VLAN policy:");
			x_ku(x, "default VLAN", v16(s, 4));
			x_ku(x, "ingress policy", v8(s, 2));
			x_ku(x, "egress policy", v8(s, 3));
			return 1;
		case 0x00bd:
			x_s(x, "VLAN members:");
			n = v16(s, 0);
			if (!n) {
				x_s(x, " none (all removed)");
				return 1;
			}
			for (i = 0; i < n && 2 + 7 * i + 7 <= s->kept; i++) {
				x_ku(x, "VLAN", v16(s, 2 + 7 * i));
				x_s(x, v8(s, 2 + 7 * i + 5) == 2 ? " tagged" : " untagged");
			}
			return 1;
		case 0x0053:
			x_s(x, "advertised technology:");
			if (s->len >= 0x80) {
				x_s(x, " none (flow control off)");
				return 1;
			}
			for (i = 0; i + 2 <= s->kept && i < 10; i += 2) {
				const char *name = tech_name(v16(s, i));

				x_s(x, i ? ", " : " ");
				if (name) {
					x_s(x, name);
				} else {
					x_s(x, "0x");
					x_h(x, v16(s, i), 4);
				}
			}
			return 1;
		default:
			return 0;
		}
	}
	switch (s->leaf) {
	case 0x00a1:
	case 0x00a8:
		x_s(x, s->leaf == 0x00a1 ? "add a rule:" : "delete a rule:");
		x_ku(x, "direction", v8(s, 0));
		x_ku(x, "precedence", v8(s, 7));
		x_ku(x, "action", v8(s, 8));
		x_ku(x, "clauses", v8(s, 9));
		x_s(x, ", action parameter");
		for (i = 1; i < 7; i++) {
			x_c(x, ' ');
			x_h(x, v8(s, i), 2);
		}
		return 1;
	case 0x00ac:
		x_s(x, "delete all rules");
		return 1;
	case 0x00a6:
		x_s(x, "OAM rate:");
		x_ku(x, "min", v8(s, 0));
		x_ku(x, "max", v8(s, 1));
		return 1;
	case 0x009a:
	case 0x0099:
		x_s(x, s->leaf == 0x009a ? "add multicast groups:" : "delete multicast groups:");
		n = v8(s, 0);
		x_ku(x, "count", n);
		for (i = 0; i < n && 1 + 7 * i + 7 <= s->kept; i++) {
			unsigned o = 1 + 7 * i;

			x_s(x, i ? ", " : " ");
			x_u(x, v8(s, o));
			x_c(x, '.');
			x_u(x, v8(s, o + 1));
			x_c(x, '.');
			x_u(x, v8(s, o + 2));
			x_c(x, '.');
			x_u(x, v8(s, o + 3));
			x_kh(x, "ports", v8(s, o + 4), 2);
		}
		return 1;
	case 0x0096:
		x_s(x, "multicast settings:");
		x_ku(x, "robustness", v8(s, 0));
		x_ku(x, "last member queries", v8(s, 1));
		x_ku(x, "ports", v8(s, 2));
		x_s(x, ", groups/queue a port");
		for (i = 0; i < TK_PORTS; i++) {
			x_c(x, ' ');
			x_u(x, v8(s, 3 + 2 * i));
			x_c(x, '/');
			x_u(x, v8(s, 4 + 2 * i));
		}
		x_kh(x, "qualifier", v16(s, 11), 4);
		x_kh(x, "options", v8(s, 13), 2);
		return 1;
	case 0x00a2:
		x_s(x, "enable user traffic");
		return 1;
	case 0x00a3:
		x_s(x, "disable user traffic");
		return 1;
	case 0x0088:
		x_s(x, "clear the statistics");
		return 1;
	case 0x0087:
		x_s(x, "reset the ONU");
		return 1;
	case 0x009f:
		x_s(x, "write a PHY register:");
		x_ku(x, "PHY", v8(s, 0));
		x_kh(x, "register", v16(s, 1), 4);
		x_kh(x, "mask", v16(s, 3), 4);
		x_kh(x, "value", v16(s, 5), 4);
		return 1;
	case 0x008f:
		x_s(x, "loopback on (user port 1)");
		return 1;
	case 0x0090:
		x_s(x, "loopback off (user port 1)");
		return 1;
	case 0x000c:
		x_s(x, "autonegotiation:");
		x_s(x, v8(s, 0) == 2 ? " on" : v8(s, 0) == 1 ? " off" : " (a value the ONT ignores)");
		x_ku(x, "value", v8(s, 0));
		return 1;
	case 0x008c:
		x_s(x, "set output pins:");
		x_kh(x, "mask", v32(s, 0), 8);
		x_kh(x, "value", v32(s, 4), 8);
		if (v32(s, 0) & 0x04)
			x_s(x, (v32(s, 4) & 0x04) ? " (laser on)" : " (laser off)");
		if (v32(s, 0) & 0x20)
			x_s(x, (v32(s, 4) & 0x20) ? " (laser off)" : " (laser on)");
		return 1;
	default:
		return 0;
	}
}

/* The object a set is about, as the OLT named it; that ONT takes the low
 * byte of its number for a port whatever the object is. */
static void tk_where(struct txt *x, const struct util_set *s)
{
	if (s->obj == 0x0001) {
		x_s(x, " ONU");
	} else if ((s->idx & 0xff) == PORT_ONU) {
		x_s(x, " whole ONU");
	} else if (s->obj == 0x0082) {
		x_s(x, " bridge");
	} else if (s->obj) {
		if (s->obj != 0x0003) {
			x_s(x, " object ");
			x_h(x, s->obj, 4);
		}
		x_ku(x, "port", s->idx & 0xff);
	}
	if (s->idx >> 8) {
		x_s(x, " #");
		x_u(x, (s->idx >> 8) + 1u);
	}
}

/* A TK set as a line: which leaf, of what, and what it asks for. */
static void tk_line(struct txt *x, const struct util_set *s)
{
	util_desc_line(x, s, "TK", tk_where, say_tk);
}

/* ---- the attributes ------------------------------------------------------- */

/* The object the descriptors behind it are about. That ONT hands its
 * handlers one number of it, the low byte of the index. */
struct tk_obj {
	uint16_t leaf;
	uint16_t idx;
};

/* The place of a port in the per-port tables: 0 for the ONU as a whole
 * (port 0 or 16), 1..4, or -1 for a port there is none of. */
static int slot_of(unsigned port)
{
	if (port == 0 || port == PORT_ONU)
		return 0;
	return port <= TK_PORTS ? (int)port : -1;
}

/* The frame and octet counters of a port. */
static int tk_is_counter(uint8_t branch, uint16_t leaf)
{
	if (branch != BR_ATTR)
		return 0;
	return (leaf >= 0x0002 && leaf <= 0x0017) || leaf == 0x0019 ||
	       leaf == 0x0062 || leaf == 0x0063 || (leaf >= 0x0084 && leaf <= 0x009f);
}

/* Which of them that ONT says it does not have. */
static int tk_counter_unsupported(uint16_t leaf)
{
	return leaf == 0x0095 || leaf == 0x0096 || (leaf >= 0x0099 && leaf <= 0x009c);
}

/* One counter out of what the switch counted for a port, as that ONT maps
 * its own: the frames a port sent are its unicast, multicast and broadcast
 * ones together, the collision counters are those of a user port only,
 * and a handful of numbers in the range are no counters and read 0. */
static uint64_t tk_counter(const struct port_stats *s, uint16_t leaf, int pon)
{
	switch (leaf) {
	case 0x0002: return s->tx_uc + s->tx_mc + s->tx_bc;
	case 0x0003:
	case 0x0004: return pon ? 0 : s->tx_coll_single;
	case 0x0005: return s->rx_uc + s->rx_mc + s->rx_bc;
	case 0x0006: return s->rx_fcs;
	case 0x0008: return s->tx_octets;
	case 0x000a: return pon ? 0 : s->tx_coll_late;
	case 0x000b: return pon ? 0 : s->tx_coll_excess;
	case 0x000e: return s->rx_octets;
	case 0x0012: return s->tx_mc;
	case 0x0013: return s->tx_bc;
	case 0x0015: return s->rx_mc;
	case 0x0016: return s->rx_bc;
	case 0x0019: return s->rx_oversize;
	case 0x0062: return s->tx_pause;
	case 0x0063: return s->rx_pause;
	case 0x0084: return s->rx_uc;
	case 0x0085: return s->tx_uc;
	case 0x0086: return s->rx_undersize;
	case 0x008d: return pon ? 0 : s->rx_size[6];
	case 0x0094: return pon ? 0 : s->tx_size[6];
	default:
		if (leaf >= 0x0087 && leaf <= 0x008c)
			return s->rx_size[leaf - 0x0087];
		if (leaf >= 0x008e && leaf <= 0x0093)
			return s->tx_size[leaf - 0x008e];
		return 0;
	}
}

/* Takes the object descriptor at p (rem bytes left) and writes it into the
 * answer. Returns the bytes of the request it stands for, 0 when the walk
 * ends here (the answer then holds the descriptor with 80).
 *
 * One of them is taken short on purpose: for object 0083 the ONT answers
 * four bytes and moves on four, not the six the descriptor has, so it reads
 * the two bytes of its index as the next descriptor. An OLT of the line
 * sends exactly that and gets exactly that back. */
static uint32_t tk_obj_take(struct wr *w, const uint8_t *p, uint32_t rem, struct tk_obj *o)
{
	uint16_t leaf = (uint16_t)((p[1] << 8) | p[2]);

	if (rem < 6)
		return 0;
	if (leaf == 0x0003 || leaf == 0x0004 || leaf == 0x0082) {
		if (!wr_fits(w, 6))
			return 0;
		o->leaf = leaf;
		o->idx = (uint16_t)((p[4] << 8) | p[5]);
		wr_desc(w, BR_OBJ, leaf);
		wr_b(w, 2);
		wr_b(w, p[4]);
		wr_b(w, p[5]);
		return 6;
	}
	if (leaf == 0x0001) {
		if (rem < 8 || !wr_fits(w, 8))
			return 0;
		o->leaf = leaf;
		o->idx = (uint16_t)((p[4] << 8) | p[5]);
		wr_desc(w, BR_OBJ, leaf);
		wr_b(w, 4);
		wr_b(w, p[4]);
		wr_b(w, p[5]);
		wr_b(w, 0);
		wr_b(w, 0);
		return 8;
	}
	if (leaf == 0x0083) {
		if (!wr_fits(w, 4))
			return 0;
		o->leaf = leaf;
		o->idx = (uint16_t)((p[4] << 8) | p[5]);
		wr_desc(w, BR_OBJ, leaf);
		wr_b(w, W_NONE);
		return 4;
	}
	if (wr_fits(w, 4)) {
		wr_desc(w, BR_OBJ, leaf);
		wr_b(w, W_NONE);
	}
	return 0;
}

/* A branch that is none of the three ends the walk, answered with its leaf
 * bytes the other way round, as that ONT does. */
static void tk_unknown_branch(struct wr *w, const uint8_t *p)
{
	if (!wr_fits(w, 4))
		return;
	wr_b(w, p[0]);
	wr_b(w, p[2]);
	wr_b(w, p[1]);
	wr_b(w, W_NONE);
}

static void tk_tail(struct wr *w, uint8_t branch, uint16_t leaf, uint8_t code)
{
	wr_desc(w, branch, leaf);
	wr_b(w, code);
}

/* The six things that ONT says of a user port. Its numbers are those of
 * the port a request names; this stick has one user port, the first, and
 * the three others read as ports without a link. */
static void tk_port_status(struct tk *t, struct wr *w, uint16_t leaf, unsigned port)
{
	int slot = slot_of(port);
	int link = port == 1 ? util_uni_link(&t->u) : 0;

	if (slot < 0)
		slot = 0;
	switch (leaf) {
	case 0x0020:            /* the speed: 1000 Mbit/s */
		wr_b(w, 1);
		wr_b(w, 0x24);
		break;
	case 0x005d:            /* PAUSE, where flow control is on */
		wr_b(w, 2);
		wr_16(w, t->pause[slot] ? 0x0138 : 0);
		break;
	case 0x005a:            /* full duplex */
		wr_b(w, 1);
		wr_b(w, 0x02);
		break;
	case 0x004f:
		wr_b(w, 1);
		wr_b(w, t->autoneg[slot]);
		break;
	case 0x001a:
		wr_b(w, 1);
		wr_b(w, t->admin[slot]);
		break;
	case 0x0047:            /* 3: a link, 1: none */
		wr_b(w, 1);
		wr_b(w, link > 0 ? 0x03 : 0x01);
		break;
	default:                /* 00a3 */
		wr_b(w, 1);
		wr_b(w, 0x00);
		break;
	}
}

/* The value of an attribute behind its descriptor. */
static void tk_get_value(struct tk *t, struct wr *w, uint8_t branch, uint16_t leaf,
			 unsigned port, const struct port_stats *st, int st_ok)
{
	int slot = slot_of(port);
	unsigned i;

	if (tk_is_counter(branch, leaf)) {
		t->cnt.attrs++;
		if (tk_counter_unsupported(leaf)) {
			wr_b(w, W_UNSUPPORTED);
		} else if (!st_ok) {
			wr_b(w, W_FAILED);
		} else {
			wr_b(w, 8);
			wr_64(w, tk_counter(st, leaf, port == 0));
		}
		return;
	}
	t->cnt.attrs++;
	if (branch == BR_ACT) {
		switch (leaf) {
		case 0x00a7:            /* no width, and the descriptor again */
			wr_b(w, 0);
			tk_tail(w, branch, leaf, W_NONE);
			return;
		case 0x0094:
			wr_b(w, 15);
			wr_zero(w, 15);
			return;
		case 0x00a0:
			wr_b(w, 7);
			wr_zero(w, 7);
			return;
		default:
			t->cnt.attrs--;
			t->cnt.unknown++;
			wr_b(w, W_NONE);
			return;
		}
	}
	switch (leaf) {
	case 0x0023:
	case 0x00f9:
		wr_b(w, W_UNSUPPORTED);
		return;
	case 0x0020:
	case 0x005d:
	case 0x005a:
	case 0x004f:
	case 0x001a:
	case 0x0047:
	case 0x00a3:
		tk_port_status(t, w, leaf, port);
		return;
	case 0x00a8:
		wr_b(w, 4);
		wr_16(w, 0);
		wr_16(w, t->report_threshold);
		tk_tail(w, branch, leaf, W_NONE);
		return;
	case 0x0082:
	case 0x00d1:
		wr_b(w, 2);
		wr_16(w, slot < 0 ? 0 : t->mac_limit[slot]);
		return;
	case 0x0083:
		wr_b(w, 2);
		wr_16(w, t->age);
		return;
	case 0x00d0:
		wr_b(w, 1);
		wr_b(w, t->learn_mode);
		return;
	case 0x00a2:            /* reads 0 whatever was set */
		wr_b(w, 2);
		wr_16(w, 0);
		return;
	case 0x00c3:
		wr_b(w, 1);
		wr_b(w, t->bridge_mode);
		return;
	case 0x00b8:
		wr_b(w, 13);
		if (slot < 0) {
			wr_zero(w, 13);
			tk_tail(w, branch, leaf, W_FAILED);
		} else {
			wr_bytes(w, t->shaper[slot], 13);
			tk_tail(w, branch, leaf, W_NONE);
		}
		return;
	case 0x00b9:
		wr_b(w, 7);
		if (slot < 0) {
			wr_zero(w, 7);
			tk_tail(w, branch, leaf, W_FAILED);
		} else {
			wr_bytes(w, t->policer[slot], 7);
			tk_tail(w, branch, leaf, W_NONE);
		}
		return;
	case 0x00ba: {
		static const uint8_t v[19] = {
			0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03, 0x04, 0x04,
			0x05, 0x05, 0x06, 0x06, 0x07, 0x07,
		};

		wr_b(w, sizeof v);
		wr_bytes(w, v, sizeof v);
		return;
	}
	case 0x00bb: {
		static const uint8_t v[21] = {
			0x00, 0x00, 0x01, 0x00, 0x08, 0x00, 0x00, 0x01, 0x00, 0x02, 0x01, 0x03, 0x01,
			0x04, 0x02, 0x05, 0x02, 0x06, 0x03, 0x07, 0x03,
		};

		wr_b(w, sizeof v);
		wr_bytes(w, v, sizeof v);
		return;
	}
	case 0x00bc:
		/* The policy reads 3 where the port has VLANs, the default
		 * VLAN as it was set. */
		wr_b(w, 6);
		wr_16(w, 0);
		wr_b(w, slot >= 0 && t->vlans[slot] ? 3 : 0);
		wr_b(w, 0);
		wr_16(w, slot < 0 ? 0 : t->pvid[slot]);
		return;
	case 0x00bd:
		if (slot < 0 || !t->vlans[slot]) {
			wr_b(w, 2);
			wr_16(w, 0);
			return;
		}
		/* A descriptor a VLAN, the first of them the one of the walk. */
		for (i = 0; i < t->vlans[slot]; i++) {
			if (i)
				wr_desc(w, branch, leaf);
			wr_b(w, 9);
			wr_16(w, 1);
			wr_16(w, t->vlan[slot][i].vid);
			wr_16(w, t->vlan[slot][i].vid);
			wr_b(w, 0);
			wr_b(w, t->vlan[slot][i].mode == 2 ? 2 : 1);
			wr_b(w, 0);
		}
		return;
	case 0x0053:
		wr_b(w, 2);
		wr_16(w, slot < 0 ? 0x00fc : t->tech[slot]);
		tk_tail(w, branch, leaf, W_NONE);
		return;
	case 0x0080: {
		/* The four digits of the firmware number read as one
		 * decimal number: 6722 is 1a42 here, 67 22 in the
		 * information message. */
		uint32_t n = (t->fw[0] >> 4) * 1000u + (t->fw[0] & 0xfu) * 100u +
			     (t->fw[1] >> 4) * 10u + (t->fw[1] & 0xfu);

		wr_b(w, 2);
		wr_16(w, n);
		return;
	}
	case 0x0081:
		/* Not the name: the number of the chip of that ONT, the low
		 * byte first, and zeros. */
		wr_b(w, 64);
		wr_b(w, 0x32);
		wr_b(w, 0x80);
		wr_zero(w, 62);
		return;
	case 0x00a6:
	case 0x00a7:
		wr_b(w, 75);
		wr_zero(w, 75);
		return;
	default:
		/* 00a4, 00b1, 00b2 (nothing learned, no rule) and 0024 are 80
		 * on that ONT too; so is a leaf it does not have. */
		t->cnt.attrs--;
		t->cnt.unknown++;
		wr_b(w, W_NONE);
		return;
	}
}

/* A get. req is what follows the opcode, rem its length. Returns 0 when
 * that ONT would send nothing. */
static uint32_t tk_get(struct tk *t, const uint8_t *req, uint32_t rem, struct wr *w)
{
	struct tk_obj o = { 0, 0 };
	struct port_stats st;
	const uint8_t *p = req;
	int any = 0, st_have = 0, st_ok = 0;

	while (rem > 3) {
		uint16_t leaf = (uint16_t)((p[1] << 8) | p[2]);
		uint32_t n;

		if (p[0] == BR_OBJ) {
			n = tk_obj_take(w, p, rem, &o);
			if (!n)
				break;
			p += n;
			rem -= n;
			continue;
		}
		if (p[0] == 0) {
			if (!any)
				return 0;
			break;
		}
		if (p[0] != BR_ATTR && p[0] != BR_ACT) {
			tk_unknown_branch(w, p);
			break;
		}
		/* The longest value is 64 bytes: 3 + 1 + 64, and a tail. */
		if (!wr_fits(w, 96))
			break;
		/* The counters are read once a request, for the port in force
		 * at the first of them, as that ONT reads them. */
		if (tk_is_counter(p[0], leaf) && !tk_counter_unsupported(leaf) && !st_have) {
			st_have = 1;
			st_ok = util_stats_of(&t->u, o.idx & 0xffu, &st) == 0;
		}
		wr_desc(w, p[0], leaf);
		tk_get_value(t, w, p[0], leaf, o.idx & 0xffu, &st, st_ok);
		p += 3;
		rem -= 3;
		if (rem <= 2 || w->n > ANSWER_STOP)
			break;
		any = 1;
	}
	t->cnt.gets++;
	return w->n;
}

/* What a set leaves behind for the gets that follow, as that ONT keeps it,
 * and the code it answers: 80, or 00 for a width it does not take.
 * Nothing here reaches the hardware. flushed: the VLANs of a port are
 * cleared once a request, at its first VLAN member descriptor. */
static uint8_t tk_set_keep(struct tk *t, uint8_t branch, uint16_t leaf, unsigned port,
			   const uint8_t *v, uint32_t vlen, uint32_t avail, int *flushed)
{
	int slot = slot_of(port);
	/* n: the bytes of the value that are in the frame. */
	uint32_t n = vlen >= 0x80 ? 0 : (vlen < avail ? vlen : avail), v0 = n ? v[0] : 0, u;
	unsigned i;

	if (branch == BR_ACT) {
		switch (leaf) {
		case 0x00a6:
			return vlen == 2 ? W_NONE : W_REFUSED;
		case 0x0096:
			/* The robustness, the queue of each port, and the
			 * groups of the first port for all of them. */
			if (n >= 1 && v[0])
				t->mc_robust = v[0];
			for (i = 0; i < TK_PORTS && 4 + 2 * i < n; i++)
				t->mc_queue[i] = v[4 + 2 * i];
			if (n >= 4 && v[3])
				t->mc_groups = v[3] > 64 ? 64 : v[3];
			return W_NONE;
		case 0x000c:
			if (slot >= 0 && (v0 == 1 || v0 == 2))
				t->autoneg[slot] = (uint8_t)v0;
			return W_NONE;
		default:
			return W_NONE;
		}
	}
	switch (leaf) {
	case 0x00a8:
		if (vlen != 4 || n != 4)
			return W_REFUSED;
		u = ((uint32_t)v[0] << 8) | v[1];
		t->report_threshold = (uint16_t)(u <= 0x0fff ? 0x1f80 : u);
		return W_NONE;
	case 0x0082:
	case 0x00d1:
		/* One limit under two numbers; the first of them checks the
		 * width. Nothing, or more than 64, is 64. */
		if (leaf == 0x0082 && (vlen != 2 || n != 2))
			return W_REFUSED;
		u = n >= 2 ? (((uint32_t)v[0] << 8) | v[1]) : 0;
		if (slot >= 0)
			t->mac_limit[slot] = (uint16_t)((!u || u > 64) ? 64 : u);
		return W_NONE;
	case 0x0083:
		if (vlen != 2 || n != 2)
			return W_REFUSED;
		t->age = (uint16_t)((v[0] << 8) | v[1]);
		return W_NONE;
	case 0x00d0:
		t->learn_mode = (uint8_t)v0;
		return W_NONE;
	case 0x00c3:
		if (v0 == 0 || v0 == 3)
			t->bridge_mode = 3;
		else if (v0 == 1 || v0 == 2)
			t->bridge_mode = (uint8_t)v0;
		return W_NONE;
	case 0x001a:
		if (slot >= 0)
			t->admin[slot] = (uint8_t)v0;
		return W_NONE;
	case 0x00b8:
		if (slot < 0)
			return W_FAILED;
		/* The first shaper of the list; the units read 0, one
		 * shaper, one algorithm, whatever was sent. */
		for (i = 0; i < 13; i++)
			t->shaper[slot][i] = 0;
		t->shaper[slot][0] = (uint8_t)v0;
		t->shaper[slot][2] = 1;
		for (i = 3; i < 13 && i < n; i++)
			t->shaper[slot][i] = v[i];
		t->shaper[slot][10] = 1;
		return W_NONE;
	case 0x00b9:
		/* Written for the whole ONU where a get reads the first
		 * port: kept as that ONT keeps it. */
		if (slot < 0)
			return W_FAILED;
		if (slot == 0)
			slot = 1;
		for (i = 0; i < 7; i++)
			t->policer[slot][i] = 0;
		t->policer[slot][1] = 1;
		for (i = 2; i < 7 && i < n; i++)
			t->policer[slot][i] = v[i];
		return W_NONE;
	case 0x00bc:
		if (vlen != 6 || n != 6)
			return W_REFUSED;
		if (slot >= 0)
			t->pvid[slot] = (uint16_t)((v[4] << 8) | v[5]);
		return W_NONE;
	case 0x00bd:
		if (vlen != n || (!(n == 2 && !v[0] && !v[1]) && n != 9))
			return W_REFUSED;
		if (slot < 0)
			return W_FAILED;
		if (n == 2 || !*flushed)
			t->vlans[slot] = 0;
		*flushed = 1;
		if (n == 9) {
			if (v[7] > 2)
				return W_FAILED;
			if (((v[0] << 8) | v[1]) && t->vlans[slot] < TK_VLANS) {
				struct tk_vlan *e = &t->vlan[slot][t->vlans[slot]++];

				e->vid = (uint16_t)((v[2] << 8) | v[3]);
				e->mode = v[7];
			}
		}
		return W_NONE;
	case 0x0053:
		if (slot < 0)
			return W_NONE;
		if (vlen >= 0x80) {
			t->pause[slot] = 0;
			return W_NONE;
		}
		for (i = 0; i + 2 <= n && i < 10; i += 2) {
			u = ((uint32_t)v[i] << 8) | v[i + 1];
			if (u == 0x0138) {
				t->pause[slot] = 1;
				continue;
			}
			t->pause[slot] = 0;
			if (t->autoneg[slot] != 2)
				t->tech[slot] = (uint16_t)((u == 0x0019 || u == 0x008e || u == 0x000e) ?
							   u : 0x00fc);
		}
		return W_NONE;
	default:
		return W_NONE;
	}
}

/* The sets that are an order and no setting: each gets its line. */
static int tk_is_order(uint8_t branch, uint16_t leaf)
{
	if (branch != BR_ACT)
		return 0;
	switch (leaf) {
	case 0x00a1: case 0x00a8: case 0x00ac: case 0x009a: case 0x0099: case 0x00a2:
	case 0x00a3: case 0x0088: case 0x0087: case 0x009f: case 0x008f: case 0x0090:
	case 0x008c:
		return 1;
	default:
		return 0;
	}
}

/* A set: the same walk with a width and a value behind every attribute and
 * action, each answered 80, done.
 *
 * A width of 80 is "no value", and what that ONT does behind it is its own
 * business: it moves on by the width plus four, 132 bytes, out of the frame,
 * and answers whatever its buffer holds there. What an OLT of the line
 * gets is nothing more behind an action and `04 00 00 80` behind an
 * attribute, every time, so that is what is sent here. */
static uint32_t tk_set(struct tk *t, const uint8_t *req, uint32_t rem, struct wr *w)
{
	static const uint8_t junk[4] = { 0x04, 0x00, 0x00, W_NONE };
	struct tk_obj o = { 0, 0 };
	const uint8_t *p = req;
	int any = 0, flushed = 0;
	/* A leaf that comes several times running (the VLANs of a port, one
	 * a descriptor) has a place for each of them in the record. */
	uint16_t last_leaf = 0, rep = 0;
	uint8_t last_branch = 0;

	while (rem > 3) {
		uint16_t leaf = (uint16_t)((p[1] << 8) | p[2]);
		uint32_t n, vlen, avail;

		if (p[0] == BR_OBJ) {
			n = tk_obj_take(w, p, rem, &o);
			if (!n)
				break;
			p += n;
			rem -= n;
			last_branch = 0;
			continue;
		}
		if (p[0] == 0) {
			if (!any)
				return 0;
			break;
		}
		if (p[0] != BR_ATTR && p[0] != BR_ACT) {
			tk_unknown_branch(w, p);
			break;
		}
		if (!wr_fits(w, 24))
			break;
		wr_desc(w, p[0], leaf);
		vlen = p[3];
		avail = vlen >= 0x80 ? 0 : (vlen + 4 > rem ? rem - 4 : vlen);
		if (p[0] == BR_ACT && leaf == 0x0097) {
			/* Reads through the set: the multicast settings. */
			unsigned i;

			wr_b(w, 14);
			wr_b(w, t->mc_robust);
			wr_b(w, 2);
			wr_b(w, TK_PORTS);
			for (i = 0; i < TK_PORTS; i++) {
				wr_b(w, t->mc_groups);
				wr_b(w, t->mc_queue[i]);
			}
			wr_16(w, 1);
			wr_b(w, 0);
		} else if (p[0] == BR_ACT && leaf == 0x0098) {
			/* And the multicast groups: none. */
			wr_b(w, 1);
			wr_b(w, 0);
		} else {
			wr_b(w, tk_set_keep(t, p[0], leaf, o.idx & 0xffu, p + 4, vlen, avail, &flushed));
			if (p[0] == BR_ACT && leaf == 0x00a1) {
				/* The descriptor once more, its leaf the other
				 * way round: what that ONT sends. */
				wr_b(w, BR_ACT);
				wr_b(w, (uint8_t)leaf);
				wr_b(w, (uint8_t)(leaf >> 8));
				wr_b(w, W_NONE);
			}
			if (p[0] == last_branch && leaf == last_leaf && rep < 0xff)
				rep++;
			else
				rep = 0;
			last_branch = p[0];
			last_leaf = leaf;
			util_set_put_desc(&t->u, p[0], leaf, o.leaf, (uint16_t)((o.idx & 0xffu) | (uint16_t)(rep << 8)),
				 p + 4, vlen, avail, tk_is_order(p[0], leaf));
		}
		t->cnt.attrs++;
		if (p[0] == BR_ACT && (leaf == 0x00a2 || leaf == 0x00a3) && t->traffic)
			t->traffic(t->traffic_ctx, leaf == 0x00a2);
		if (vlen >= 0x80) {
			if (p[0] == BR_ATTR)
				wr_bytes(w, junk, sizeof junk);
			break;
		}
		if (vlen + 4 > rem)
			break;
		p += vlen + 4;
		rem -= vlen + 4;
		if (w->n > ANSWER_STOP)
			break;
		any = 1;
	}
	t->cnt.sets++;
	return w->n;
}

/* ---- the other two requests ----------------------------------------------- */

/* The answer to the information message of a TK OLT: the opcode again and
 * 99 bytes. The firmware number, the name and the MAC address of the link
 * are this ONU's; the rest is what that ONT says, and the stock firmware of
 * this stick with it: an OUI and two product numbers in front, and behind
 * the address one link, its user ports and one more, the queues of a link
 * and of a port, and the product number again. Nothing when it does not
 * fit. */
static uint32_t tk_info(struct tk *t, const uint8_t *data, uint8_t *out, uint32_t room)
{
	static const uint8_t head[7] = { 0x00, 0x13, 0x25, 0x80, 0x32, 0x80, 0x32 };
	static const uint8_t tail[18] = { 0x08, 0x08, 0x00, 0x08, 0x08, 0, 0, 0, 0, 0,
					  0x02, 0x03, 0xd8, 0x04, 0x00, 0x00, 0x80, 0x32 };
	struct wr w = { out, 0, room };
	unsigned i;

	if (room < 3 + 100)
		return 0;
	wr_bytes(&w, data, 4);
	wr_bytes(&w, t->fw, 2);
	wr_bytes(&w, head, sizeof head);
	for (i = 0; i < TK_NAME_MAX + 1; i++)
		wr_b(&w, i < TK_NAME_MAX ? (uint8_t)t->name[i] : 0);
	wr_bytes(&w, t->mac, 6);
	wr_b(&w, 0x01);
	wr_b(&w, TK_PORTS + 1);
	wr_bytes(&w, tail, sizeof tail);
	return w.n;
}

/* The answer to the multicast request (opcode 05 or 06): opcode 07, a 01,
 * and the four bytes of the request behind its second. */
static uint32_t tk_mc(const uint8_t *data, uint32_t len, uint8_t *out, uint32_t room)
{
	struct wr w = { out, 0, room };
	unsigned i;

	if (room < 3 + 6)
		return 0;
	wr_bytes(&w, data, 3);
	wr_b(&w, OP_MC_RSP);
	wr_b(&w, 0x01);
	for (i = 5; i < 9; i++)
		wr_b(&w, i < len ? data[i] : 0);
	return w.n;
}

/* ---- the extension -------------------------------------------------------- */

static void tk_defaults(struct tk *t)
{
	static const uint8_t shaper[13] = { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0 };
	static const uint8_t policer[7] = { 0, 1, 0, 0, 0, 0, 0 };
	unsigned i, k;

	util_forget(&t->u);
	t->report_threshold = 0;
	t->age = 0x7fbc;
	t->learn_mode = 1;
	t->bridge_mode = 3;
	for (i = 0; i <= TK_PORTS; i++) {
		t->mac_limit[i] = i ? 0 : 0x0043;
		t->admin[i] = 1;
		t->autoneg[i] = 2;
		t->pause[i] = 0;
		t->tech[i] = 0x00fc;
		for (k = 0; k < 13; k++)
			t->shaper[i][k] = shaper[k];
		for (k = 0; k < 7; k++)
			t->policer[i][k] = policer[k];
		t->pvid[i] = 1;
		t->vlans[i] = 0;
	}
	t->mc_robust = 2;
	t->mc_groups = 16;
	for (i = 0; i < TK_PORTS; i++)
		t->mc_queue[i] = 0;
}

void tk_init(struct tk *t, const uint8_t mac[6], const uint8_t *fw, const char *name)
{
	static const char stock_name[] = "4GEONU";
	uint8_t *b = (uint8_t *)t;
	unsigned i;

	for (i = 0; i < sizeof *t; i++)
		b[i] = 0;
	util_init(&t->u, "tk", tk_line, t->set, TK_SETS, TK_SET_KEEP);
	for (i = 0; mac && i < 6; i++)
		t->mac[i] = mac[i];
	t->fw[0] = fw ? fw[0] : 0x67;
	t->fw[1] = fw ? fw[1] : 0x16;
	if (!name)
		name = stock_name;
	for (i = 0; i < TK_NAME_MAX && name[i]; i++)
		t->name[i] = name[i];
	tk_defaults(t);
}

void tk_traffic(struct tk *t, void (*fn)(void *ctx, int on), void *ctx)
{
	t->traffic = fn;
	t->traffic_ctx = ctx;
}

void tk_reset(struct oam_link *l, void *priv)
{
	struct tk *t = priv;

	(void)l;
	tk_defaults(t);
	if (t->traffic)
		t->traffic(t->traffic_ctx, 0);
}

uint32_t tk_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		uint8_t *out, uint32_t room, uint32_t now_ms)
{
	struct tk *t = priv;
	struct wr w = { out, 0, room };
	uint32_t n = 0;

	(void)l;
	(void)now_ms;
	if (len < 3)
		return 0;
	if (len >= 4 && (data[3] == OP_INFO || data[3] == OP_MC_A || data[3] == OP_MC_B)) {
		n = data[3] == OP_INFO ? tk_info(t, data, out, room) : tk_mc(data, len, out, room);
		if (n)
			t->cnt.others++;
	} else if (len >= 4 && room >= 8 && (data[3] == OP_GET || data[3] == OP_SET)) {
		wr_bytes(&w, data, 3);
		wr_b(&w, data[3] == OP_GET ? OP_GET_RSP : OP_SET_RSP);
		n = data[3] == OP_GET ? tk_get(t, data + 4, len - 4, &w) :
					tk_set(t, data + 4, len - 4, &w);
	}
	if (!n)
		util_unanswered(&t->u, data, len);
	return n;
}

void tk_org(struct oam_org *o, struct tk *t)
{
	o->oui[0] = 0x00;
	o->oui[1] = 0x0d;
	o->oui[2] = 0xb6;
	o->name = "tk";
	o->priv = t;
	o->info = 0;
	o->pdu = tk_pdu;
	o->reset = tk_reset;
	o->tick = 0;
}

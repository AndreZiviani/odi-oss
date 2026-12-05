/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* PMC OAM (OUI 00:0C:D5). pmc.h has what it is. */
#include "pmc.h"
#include "util_in.h"

#define ANSWER_MIN      42u     /* a frame of 60 bytes, behind its header */

static uint32_t le32(const uint8_t *p)
{
	return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

#define PMC_ARGS         11u     /* where the arguments stand, behind the OUI */
#define PMC_HEAD         14u     /* the OUI and what is in front of them */

#define PMC_PORT_GET     0x0302u
#define PMC_PORT_SET     0x0301u
#define PMC_STATS_CLEAR  0x0407u
#define PMC_STATS_GET    0x070bu
#define PMC_RULE_ADD     0x0108u
#define PMC_RULE_DEL     0x010au
#define PMC_RULE_GET     0x0109u
#define PMC_PRI_ADD      0x0111u
#define PMC_PRI_DEL      0x0113u
#define PMC_PRI_GET      0x0112u
#define PMC_L3_GET       0x013bu
#define PMC_L3_SET       0x0139u
#define PMC_L3_SET2      0x013au
#define PMC_LOOP_SET     0x60001u
#define PMC_LOOP_GET     0x60002u
#define PMC_LEARN_SET    0x0202u
#define PMC_LIMIT_SET    0x020au
#define PMC_RESET        0x050eu

/* The bytes of arguments a set has, the bytes a get answers; -1 for an
 * opcode that ONT does not have. */
static int pmc_width(uint32_t op, int *get)
{
	*get = 0;
	switch (op) {
	case PMC_PORT_GET:    *get = 1; return 12;
	case PMC_STATS_GET:   *get = 1; return 8;
	case PMC_RULE_GET:    *get = 1; return 4;
	case PMC_PRI_GET:     *get = 1; return 12;
	case PMC_L3_GET:      *get = 1; return 8;
	case PMC_LOOP_GET:    *get = 1; return 4;
	case PMC_PORT_SET:    return 8;
	case PMC_STATS_CLEAR: return 0;
	case PMC_RULE_ADD:    return 16;
	case PMC_RULE_DEL:    return 12;
	case PMC_PRI_ADD:     return 20;
	case PMC_PRI_DEL:     return 12;
	case PMC_L3_SET:
	case PMC_L3_SET2:     return 24;
	case PMC_LOOP_SET:    return 8;
	case PMC_LEARN_SET:   return 4;
	case PMC_LIMIT_SET:   return 4;
	case PMC_RESET:       return 4;
	default:             return -1;
	}
}

static int pmc_is_order(uint32_t op)
{
	return op == PMC_STATS_CLEAR || op == PMC_RESET || op == PMC_LOOP_SET || op == 0x75u;
}

static void pmc_text(struct txt *x, const struct util_set *s)
{
	x_s(x, "PMC ");
	if (s->op == 0x75u) {
		x_s(x, "reset the ONU (in the capability exchange)");
		return;
	}
	x_s(x, "opcode ");
	x_h(x, s->op, s->op > 0xffffu ? 5 : 4);
	x_c(x, ' ');
	switch (s->op) {
	case PMC_PORT_SET:
		/* Two numbers, the low byte first; each 0 or 1 or the set is
		 * not taken. */
		x_s(x, "user port: to the CPU ");
		x_s(x, on_off(v32le(s, 0)));
		x_s(x, ", data path ");
		x_s(x, on_off(v32le(s, 4)));
		if (v32le(s, 0) > 1 || v32le(s, 4) > 1)
			x_s(x, " (values the ONT does not take)");
		break;
	case PMC_STATS_CLEAR:
		x_s(x, "clear the statistics");
		break;
	case PMC_RULE_ADD:
	case PMC_RULE_DEL:
		x_s(x, s->op == PMC_RULE_ADD ? "add a rule:" : "delete a rule:");
		x_ku(x, "direction", v32(s, 0));
		x_ku(x, "qualifier", v32(s, 4));
		x_kh(x, "value", v32(s, 8), 8);
		if (s->op == PMC_RULE_ADD)
			x_ku(x, "action", v32(s, 12));
		break;
	case PMC_PRI_ADD:
	case PMC_PRI_DEL:
		x_s(x, s->op == PMC_PRI_ADD ? "add a priority rule:" : "delete a priority rule:");
		x_ku(x, "direction", v32(s, 0));
		x_ku(x, "qualifier", v32(s, 4));
		x_kh(x, "value", v32(s, 8), 8);
		if (s->op == PMC_PRI_ADD) {
			x_kh(x, "VLAN priority", v32(s, 12), 8);
			x_kh(x, "queue map", v32(s, 16), 8);
		}
		break;
	case PMC_L3_SET:
	case PMC_L3_SET2:
		x_s(x, "address rule:");
		x_ku(x, "direction", v32(s, 0));
		x_ku(x, "traffic", v32(s, 4));
		x_ku(x, "address kind", v32(s, 8));
		x_c(x, ' ');
		x_u(x, v8(s, 12));
		x_c(x, '.');
		x_u(x, v8(s, 13));
		x_c(x, '.');
		x_u(x, v8(s, 14));
		x_c(x, '.');
		x_u(x, v8(s, 15));
		x_ku(x, "port", v32(s, 16));
		x_ku(x, "action", v32(s, 20));
		break;
	case PMC_LOOP_SET:
		x_s(x, "loopback:");
		x_ku(x, "port", v32(s, 0));
		x_ku(x, "mode", v32(s, 4));
		x_s(x, v32(s, 4) ? " (on)" : " (off)");
		break;
	case PMC_LEARN_SET:
		x_s(x, "address learning mode:");
		x_ku(x, "mode", v32le(s, 0));
		x_s(x, " (the ONT sets its learning limit to 64 instead)");
		break;
	case PMC_LIMIT_SET:
		x_s(x, "address learning limit:");
		x_ku(x, "addresses", v32le(s, 0));
		if (!v32le(s, 0) || v32le(s, 0) > 64)
			x_s(x, " (the ONT takes 64)");
		break;
	case PMC_RESET:
		x_s(x, "reset the ONU");
		break;
	default:
		x_s(x, "(no setting of the ONT):");
		x_raw(x, s, !s->len);
		break;
	}
}

static void pmc_note(struct pmc *d, uint32_t op, const uint8_t *val, uint32_t len)
{
	util_set_put(&d->u, 0, 0, 0, 0, op, val, len, len, pmc_is_order(op));
}

/* The fixed exchange in front of the opcodes: by its first byte. Five
 * answers to the capability request, taken in turn. Returns the length of
 * the answer, 0 for none; *taken is 0 when the byte is none of them and
 * the opcodes are to look at the request. */
static uint32_t pmc_sense(struct pmc *d, const uint8_t *p, uint32_t plen, uint8_t *out,
			 uint32_t room, int *taken)
{
	static const uint8_t cap0[] = {
		0x03, 0x02, 0x08, 0x00, 0x08, 0x04, 0x00, 0x00, 0x01, 0x00, 0x06, 0x5a, 0x01, 0x00,
		0x0c, 0x5a, 0x10,
	};
	static const uint8_t cap1[] = {
		0x03, 0x02, 0x01, 0x00, 0x1e, 0x20, 0x07, 0x00, 0x50, 0x1a, 0x01, 0x02, 0x02, 0x10,
		0x01, 0x00, 0x00, 0x00, 0x2d, 0x00, 0x80, 0x00, 0x0c, 0xd5, 0x50, 0x01, 0x00, 0x03,
	};
	static const uint8_t cap2[] = {
		0x03, 0x02, 0x01, 0x00, 0x1e, 0x20, 0x07, 0x00, 0x50, 0x1a, 0xe9, 0x79, 0x7d, 0xb4,
		0x1b, 0x76, 0x7a, 0x8a, 0x69, 0x6d, 0x73, 0x74, 0x33, 0x00, 0x50, 0x01, 0x00, 0x03,
	};
	static const uint8_t cap3[] = {
		0x03, 0x04, 0x01, 0x00, 0x1e, 0x20, 0x07, 0x00, 0x00, 0x00, 0x01, 0x02, 0x02, 0x10,
		0x01, 0x00, 0x00, 0x00, 0x2d, 0x00, 0x80, 0x00, 0x0c, 0xd5, 0x50, 0x01, 0x00, 0x03,
	};
	static const uint8_t cap4[] = {
		0x02, 0x04, 0x02, 0x00, 0x15, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x7d, 0xb4,
		0x1b, 0x76, 0x7a, 0x8a, 0x69, 0x6d, 0x73, 0x74, 0x33, 0x00, 0x50, 0x01, 0x00, 0x03,
	};
	static const uint8_t kind[] = {
		0x01, 0x62, 0x04, 0x00, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00, 0x03, 0x00, 0x01, 0x00,
		0x05,
	};
	static const uint8_t chip[] = {
		0x98, 0x1b, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0xce, 0x00, 0x40, 0x11, 0x6d, 0x79,
		0xe1, 0x05, 0x01, 0x0c, 0x00, 0x07, 0x00, 0x38,
	};
	/* The request that makes that ONT restart in the middle of the
	 * exchange. */
	static const uint8_t restart[10] = { 0x03, 0x03, 0x01, 0x00, 0x12, 0x04, 0x00, 0x00, 0xab, 0xab };
	static const struct {
		const uint8_t *b;
		uint8_t n;
	} cap[5] = {
		{ cap0, sizeof cap0 }, { cap1, sizeof cap1 }, { cap2, sizeof cap2 },
		{ cap3, sizeof cap3 }, { cap4, sizeof cap4 },
	};
	const uint8_t *body = 0;
	uint32_t n = 0, i;
	uint8_t first = p[0];

	*taken = 1;
	switch (p[0]) {
	case 0x70:
	case 0x71:
		break;
	case 0x73:
		first = 0x74;
		body = kind;
		n = sizeof kind;
		break;
	case 0x84:
		first = 0x85;
		body = chip;
		n = sizeof chip;
		break;
	case 0x75:
		for (i = 0; i < sizeof restart && 1 + i < plen && p[1 + i] == restart[i]; i++)
			;
		if (i == sizeof restart) {
			/* An order, told and not carried out; that ONT has
			 * no answer to it either. */
			pmc_note(d, 0x75u, p + 1, sizeof restart);
			d->dropped++;
			return 0;
		}
		body = cap[d->sense].b;
		n = cap[d->sense].n;
		d->sense = (uint8_t)((d->sense + 1u) % 5u);
		break;
	default:
		*taken = 0;
		return 0;
	}
	if (room < 3 + 1 + n + 1)
		return 0;
	out[3] = first;
	if (n)
		copy(out + 4, body, n);
	out[4 + n] = 0;
	d->sensed++;
	return 3 + 1 + n + 1;
}

uint32_t pmc_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		      uint8_t *out, uint32_t room, uint32_t now_ms)
{
	struct pmc *d = priv;
	const uint8_t *p;
	uint32_t plen, op, n, i;
	int get, width, taken;

	/* That ONT answers nothing shorter than this. */
	if (len <= PMC_HEAD || room < ANSWER_MIN)
		return 0;
	p = data + 3;
	plen = len - 3;
	copy(out, data, 3);
	n = pmc_sense(d, p, plen, out, room, &taken);
	if (taken)
		return n;
	/* The two bytes of a request that are not 0 in an answer. */
	if (p[5] || p[6]) {
		d->dropped++;
		return 0;
	}
	op = le32(p + 7);
	width = pmc_width(op, &get);
	/* A loopback: that ONT says so in a frame of its own first, with the
	 * mode in it and not the port. Sent before a byte of the answer is
	 * written: the link builds both in one buffer. */
	if (op == PMC_LOOP_SET && l) {
		uint8_t ev[22];

		zero(ev, sizeof ev);
		copy(ev, data, 3);
		ev[3] = 0xff;
		ev[9] = 0x02;
		oam_put32(ev + 10, 0x0801);
		oam_put32(ev + 14, 0x8008);
		ev[18] = (plen >= PMC_ARGS + 8 && oam_get32(p + PMC_ARGS + 4)) ? 0x01 : 0x00;
		(void)oam_link_send_org(l, ev, sizeof ev, now_ms);
		copy(out, data, 3);
	}
	/* The answer: the request, the mark, and behind the opcode what a
	 * get reads; a set has its own arguments there, as they came. */
	copy(out + 3, p, 5);
	out[8] = 0x01;
	out[9] = 0x00;
	copy(out + 10, p + 7, 4);
	n = PMC_HEAD;
	if (width < 0) {
		d->unknown++;
	} else if (get) {
		uint8_t *v = out + PMC_HEAD;

		zero(v, (uint32_t)width);
		switch (op) {
		case PMC_PORT_GET:
			/* Each the other way round: 1 where the path is off. */
			oam_put32(v + 4, !d->datapath);
			oam_put32(v + 8, !d->to_cpu);
			break;
		case PMC_RULE_GET:
			copy(v, d->rule_action, 4);
			break;
		case PMC_PRI_GET:
			copy(v + 4, d->pri, 8);
			break;
		default:        /* no counter, no address rule, no loopback */
			break;
		}
		n += (uint32_t)width;
		d->answered++;
	} else {
		uint32_t have = plen > PMC_ARGS ? plen - PMC_ARGS : 0;
		const uint8_t *arg = p + PMC_ARGS;

		if (have > (uint32_t)width)
			have = (uint32_t)width;
		zero(out + PMC_HEAD, (uint32_t)width);
		copy(out + PMC_HEAD, arg, have);
		n += (uint32_t)width;
		switch (op) {
		case PMC_PORT_SET:
			if (have == 8 && le32(arg) <= 1 && le32(arg + 4) <= 1) {
				d->to_cpu = (uint8_t)le32(arg);
				d->datapath = (uint8_t)le32(arg + 4);
			}
			break;
		case PMC_RULE_ADD:
			if (have == 16)
				copy(d->rule_action, arg + 12, 4);
			break;
		case PMC_PRI_ADD:
			if (have == 20)
				copy(d->pri, arg + 12, 8);
			break;
		default:
			break;
		}
		pmc_note(d, op, arg, have);
		d->answered++;
	}
	/* A short answer goes out with the bytes of the request behind it,
	 * as that ONT builds it in a copy of what it got. */
	for (i = n; i < ANSWER_MIN; i++)
		out[i] = i < len ? data[i] : 0;
	return n < ANSWER_MIN ? ANSWER_MIN : n;
}

static void pmc_start(struct pmc *d)
{
	d->sense = 0;
	d->to_cpu = 1;
	d->datapath = 1;
	zero(d->rule_action, sizeof d->rule_action);
	zero(d->pri, sizeof d->pri);
	util_forget(&d->u);
}

static void pmc_reset(struct oam_link *l, void *priv)
{
	(void)l;
	pmc_start(priv);
}

void pmc_init(struct pmc *d)
{
	zero((uint8_t *)d, sizeof *d);
	util_init(&d->u, "pmc", pmc_text, d->set, PMC_SETS, UTIL_SET_MAX);
	pmc_start(d);
}

void pmc_org(struct oam_org *o, struct pmc *d)
{
	o->oui[0] = 0x00;
	o->oui[1] = 0x0c;
	o->oui[2] = 0xd5;
	o->name = "pmc";
	o->priv = d;
	o->info = 0;
	o->pdu = pmc_pdu;
	o->reset = pmc_reset;
	o->tick = 0;
}

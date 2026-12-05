/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Cortina OAM (OUI 00:A1:02). cortina.h has what it is and what this
 * image does with what it carries. */
#include "cortina.h"
#include "util_in.h"

#define CORTINA_OP_GET_REQ   0x01
#define CORTINA_OP_GET_RESP  0x02
#define CORTINA_OP_SET_REQ   0x03
#define CORTINA_OP_SET_RESP  0x04

#define CORTINA_LEAF_STORM   0x0013
#define CORTINA_LEAF_MACS    0x0103

/* The descriptor, then the instance as it came: its width and value. */
static void cortina_echo(struct wr *w, uint8_t branch, uint16_t leaf, const uint8_t *v, uint32_t vlen)
{
	if (!wr_fits(w, 4 + vlen))
		return;
	wr_desc(w, branch, leaf);
	wr_b(w, (uint8_t)vlen);
	wr_bytes(w, v, vlen);
}

/* A value of n bytes behind its descriptor. Unlike CTC, a value of 128
 * bytes or more goes out whole behind the width byte 0x80; no value here
 * is that long. */
static void cortina_value(struct wr *w, uint8_t branch, uint16_t leaf, const uint8_t *v, uint32_t n)
{
	if (!wr_fits(w, 4 + n))
		return;
	wr_desc(w, branch, leaf);
	wr_b(w, n < 0x80 ? (uint8_t)n : 0x80);
	wr_bytes(w, v, n);
}

static int cortina_is_var(uint8_t b)
{
	return b == CTC_BR_STD_ATTR || b == CTC_BR_STD_ACT || b == CTC_BR_EXT_ATTR ||
	       b == CTC_BR_EXT_ACT;
}

/* Storm control as it was last set: five zero bytes for off, else 40, the
 * classes, the rate in three bytes. */
static uint32_t cortina_storm_get(const struct cortina *a, uint8_t *v)
{
	if (!a->storm_types) {
		v[0] = v[1] = v[2] = v[3] = v[4] = 0;
		return 5;
	}
	v[0] = CORTINA_STORM_ENABLE;
	v[1] = a->storm_types;
	v[2] = (uint8_t)(a->storm_rate >> 16);
	v[3] = (uint8_t)(a->storm_rate >> 8);
	v[4] = (uint8_t)a->storm_rate;
	return 5;
}

/* The storm control an OLT set, as a line. */
static void cortina_line(struct txt *x, const struct util_set *s)
{
	x_s(x, "Cortina ");
	x_h(x, s->branch, 2);
	x_c(x, '/');
	x_h(x, s->leaf, 4);
	x_s(x, " storm control of the port:");
	if (!(v8(s, 0) & CORTINA_STORM_ENABLE) || !v8(s, 1)) {
		x_s(x, " off");
		return;
	}
	x_kh(x, "classes", v8(s, 1), 2);
	x_kh(x, "rate", v24(s, 2), 6);
}

static void cortina_get(struct cortina *a, const uint8_t *d, uint32_t len, struct wr *w)
{
	struct ctc_inst cur = { 0 };
	uint8_t val[8];

	while (len >= 3) {
		uint8_t branch = d[0];
		uint16_t leaf = oam_get16(d + 1);

		if (branch == OAM_BRANCH_END)
			return;
		d += 3;
		len -= 3;

		if (branch == CTC_BR_INST_OLD || branch == CTC_BR_INST_NEW) {
			uint32_t vlen = branch == CTC_BR_INST_OLD ? 1 : 4;

			/* A width byte, not looked at, then the value. */
			if (len < 1 + vlen)
				return;
			if (branch == CTC_BR_INST_OLD)
				ctc_inst_old(&cur, leaf, d[1]);
			else
				ctc_inst_new(&cur, leaf, d + 1);
			if (cur.valid && !ctc_inst_all_ports(&cur))
				cortina_echo(w, branch, leaf, d + 1, vlen);
			d += 1 + vlen;
			len -= 1 + vlen;
			continue;
		}
		if (!cortina_is_var(branch))
			continue;
		/* Nothing is answered for "every port": no walk over the ports
		 * here, unlike CTC. */
		if (ctc_inst_all_ports(&cur))
			continue;
		if (branch == CTC_BR_EXT_ATTR && leaf == CORTINA_LEAF_MACS) {
			/* No more entries, none in this answer. */
			if (!cur.valid)
				continue;
			val[0] = 0;
			val[1] = 0;
			cortina_value(w, branch, leaf, val, 2);
		} else if (branch == CTC_BR_EXT_ATTR && leaf == CORTINA_LEAF_STORM) {
			if (!ctc_inst_uni(&cur))
				continue;
			cortina_value(w, branch, leaf, val, cortina_storm_get(a, val));
		} else {
			a->skipped++;
		}
	}
}

static void cortina_set(struct cortina *a, const uint8_t *d, uint32_t len, struct wr *w)
{
	struct ctc_inst cur = { 0 };

	while (len >= 4) {
		uint8_t branch = d[0];
		uint16_t leaf = oam_get16(d + 1);
		uint32_t width = d[3];

		if (branch == OAM_BRANCH_END)
			return;
		/* Every descriptor has a width byte, 0 for 128. */
		if (width == 0)
			width = 128;
		d += 4;
		len -= 4;

		if (branch == CTC_BR_INST_OLD || branch == CTC_BR_INST_NEW) {
			uint32_t vlen = branch == CTC_BR_INST_OLD ? 1 : 4;

			if (len < width || len < vlen)
				return;
			if (branch == CTC_BR_INST_OLD)
				ctc_inst_old(&cur, leaf, d[0]);
			else
				ctc_inst_new(&cur, leaf, d);
			if (cur.valid)
				cortina_echo(w, branch, leaf, d, vlen);
			d += vlen;
			len -= vlen;
			continue;
		}
		if (!cortina_is_var(branch))
			continue;
		if (len < width)
			return;
		if (branch == CTC_BR_EXT_ATTR && leaf == CORTINA_LEAF_STORM) {
			/* flags, classes, rate[3]. A value of another width, or
			 * one for no port of this stick, is not answered. */
			if (width == 5 && ctc_inst_uni(&cur)) {
				a->storm_rate = ((uint32_t)d[2] << 16) | ((uint32_t)d[3] << 8) | d[4];
				a->storm_types = (d[0] & CORTINA_STORM_ENABLE) ? d[1] : 0;
				util_set_put(&a->u, branch, leaf, 0, cur.port, 0, d, 5, 5, 0);
				if (wr_fits(w, 4)) {
					wr_desc(w, branch, leaf);
					wr_b(w, CTC_SET_OK);
				}
			}
		} else {
			/* Passed over: no "set OK" for what this end does not
			 * have, unlike CTC. */
			a->skipped++;
		}
		d += width;
		len -= width;
	}
}

uint32_t cortina_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		      uint8_t *out, uint32_t room, uint32_t now_ms)
{
	struct cortina *a = priv;
	struct wr w = { out, 4, room };

	(void)l;
	(void)now_ms;
	if (len < 4 || room < 4)
		return 0;
	if (data[3] == CORTINA_OP_GET_REQ) {
		a->get_req++;
		out[3] = CORTINA_OP_GET_RESP;
		cortina_get(a, data + 4, len - 4, &w);
	} else if (data[3] == CORTINA_OP_SET_REQ) {
		a->set_req++;
		out[3] = CORTINA_OP_SET_RESP;
		cortina_set(a, data + 4, len - 4, &w);
	} else {
		return 0;
	}
	/* A request that leaves nothing to say gets no answer at all. */
	if (w.n == 4)
		return 0;
	out[0] = data[0];
	out[1] = data[1];
	out[2] = data[2];
	a->answered++;
	return w.n;
}

void cortina_init(struct cortina *a)
{
	zero((uint8_t *)a, sizeof *a);
	util_init(&a->u, "cortina", cortina_line, a->set, CORTINA_SETS, UTIL_SET_MAX);
}

void cortina_org(struct oam_org *o, struct cortina *a)
{
	o->oui[0] = 0x00;
	o->oui[1] = 0xa1;
	o->oui[2] = 0x02;
	o->name = "cortina";
	o->priv = a;
	o->info = 0;
	o->pdu = cortina_pdu;
	o->reset = 0;
	o->tick = 0;
}

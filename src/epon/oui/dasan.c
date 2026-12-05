/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Dasan OAM (OUI 00:D0:CB). dasan.h has what it is. */
#include "dasan.h"
#include "util_in.h"

static int llid_of(const struct dasan *c)
{
	return c->llid ? c->llid(c->llid_ctx) : 0;
}

#define DASAN_VERSION      0x0900u
#define DASAN_FW_VERSION   0x0907u
#define DASAN_GET_0A       0x090au
#define DASAN_STATS        0x0901u
#define DASAN_ECHO         0x090fu
#define DASAN_PORTS_GET    0x0201u
#define DASAN_IMAGE        0x0004u
#define DASAN_IMAGE_ALL    0x0034u
#define DASAN_RATE         0x090du
#define DASAN_STATS_CLEAR  0x0902u
#define DASAN_LOOP         0x0013u
#define DASAN_UNBLOCK      0x0014u
#define DASAN_PORTS        0x0001u
#define DASAN_MC_MAX       0x0903u
#define DASAN_MC_FILTER    0x0904u
#define DASAN_VLANS        0x0002u
#define DASAN_STP          0x0011u
#define DASAN_LASER_OFF    0x0012u
#define DASAN_SET_0800     0x0800u
#define DASAN_L3           0x0802u
#define DASAN_ISOLATE      0x0015u
/* What stands for a download in the record. */
#define DASAN_NOTE_IMAGE   0x10000u
#define DASAN_NOTE_IMAGE_END 0x10001u

static int dasan_is_set(uint32_t flag)
{
	switch (flag) {
	case DASAN_RATE: case DASAN_STATS_CLEAR: case DASAN_LOOP: case DASAN_UNBLOCK: case DASAN_PORTS:
	case DASAN_MC_MAX: case DASAN_MC_FILTER: case DASAN_VLANS: case DASAN_STP: case DASAN_LASER_OFF:
	case DASAN_SET_0800: case DASAN_L3: case DASAN_ISOLATE:
		return 1;
	default:
		return 0;
	}
}

static int dasan_is_order(uint32_t flag)
{
	return flag == DASAN_STATS_CLEAR || flag == DASAN_UNBLOCK || flag == DASAN_LASER_OFF ||
	       flag == DASAN_NOTE_IMAGE || flag == DASAN_NOTE_IMAGE_END;
}

/* The value of a set is what follows its flag. */
static void dasan_text(struct txt *x, const struct util_set *s)
{
	unsigned i, n, o;

	x_s(x, "Dasan ");
	if (s->op == DASAN_NOTE_IMAGE) {
		x_s(x, "firmware download:");
		x_ku(x, "bytes announced", v32(s, 0));
		x_s(x, v8(s, 4) ? ", refused (OLT_SW_DOWNLOAD=reject)" : ", will be received and dropped");
		return;
	}
	if (s->op == DASAN_NOTE_IMAGE_END) {
		x_s(x, "firmware download ended:");
		x_ku(x, "bytes received", v32(s, 0));
		x_ku(x, "of", v32(s, 4));
		x_s(x, ", dropped: nothing was kept or written");
		return;
	}
	x_s(x, "flag ");
	x_h(x, s->op, 4);
	x_c(x, ' ');
	switch (s->op) {
	case DASAN_RATE:
		x_s(x, "rate limit of the user port: ");
		x_s(x, on_off(v16(s, 0)));
		x_ku(x, "bandwidth", v32(s, 2));
		break;
	case DASAN_STATS_CLEAR:
		x_s(x, "clear the statistics");
		break;
	case DASAN_LOOP:
		x_s(x, "loop detection: ");
		x_s(x, on_off(v8(s, 8)));
		x_ku(x, "block", v8(s, 9));
		x_ku(x, "send", v8(s, 10));
		x_ku(x, "OLT address", v8(s, 11));
		x_ku(x, "send period s", v32(s, 12));
		x_ku(x, "block time s", v32(s, 16));
		break;
	case DASAN_UNBLOCK:
		x_s(x, "release the ports a loop blocked");
		break;
	case DASAN_PORTS:
		/* Ten bytes a port, five places of them, and behind them a
		 * byte of flow control each. */
		n = v16(s, 0);
		x_s(x, "port settings:");
		x_ku(x, "ports", n);
		for (i = 0; i < n && i < 5 && 2 + 10 * i + 10 <= s->kept; i++) {
			o = 2 + 10 * i;
			x_s(x, i ? "; port " : ": port ");
			x_u(x, v16(s, o));
			x_s(x, v8(s, o + 2) ? " down" : " up");
			if (v8(s, o + 3)) {
				x_s(x, " autonegotiation");
			} else {
				x_c(x, ' ');
				x_u(x, v16(s, o + 4));
				x_s(x, v16(s, o + 6) ? " full" : " half");
			}
			x_ku(x, "hosts", v16(s, o + 8));
			if (52 + i < s->kept)
				x_s(x, v8(s, 52 + i) ? " flow control" : "");
		}
		break;
	case DASAN_MC_MAX:
		x_s(x, "multicast channels: ");
		x_s(x, on_off(v8(s, 0)));
		x_ku(x, "at most", v8(s, 1));
		break;
	case DASAN_MC_FILTER:
		x_s(x, "multicast filter:");
		x_kh(x, "ports", v8(s, 0), 2);
		break;
	case DASAN_VLANS:
		n = v16(s, 0);
		x_s(x, "port VLANs:");
		x_ku(x, "ports", n);
		o = 2;
		for (i = 0; i < n && o + 4 <= s->kept; i++) {
			unsigned k, vn = v16(s, o + 2);

			x_s(x, i ? "; port " : ": port ");
			x_u(x, v16(s, o));
			o += 4;
			for (k = 0; k < vn && o + 4 <= s->kept; k++) {
				x_ku(x, "VLAN", v16(s, o + 2));
				x_kh(x, "flag", v16(s, o), 4);
				o += 4;
			}
			if (o + 2 <= s->kept)
				x_ku(x, "default VLAN", v16(s, o));
			o += 2;
		}
		break;
	case DASAN_STP:
		x_s(x, "spanning tree: ");
		x_s(x, on_off(v16(s, 0)));
		x_ku(x, "max age", v16(s, 2));
		x_ku(x, "forward delay", v16(s, 4));
		x_ku(x, "hello time", v16(s, 6));
		break;
	case DASAN_LASER_OFF:
		x_s(x, "laser off:");
		if (!v16(s, 0))
			x_s(x, " until told otherwise");
		else
			x_ku(x, "seconds", v16(s, 0) < 10 ? 10 : v16(s, 0));
		break;
	case DASAN_L3:
		x_s(x, "address rule:");
		x_ku(x, "action", v8(s, 8));
		x_ku(x, "direction", v32(s, 9));
		x_ku(x, "qualifier", v32(s, 13));
		x_ku(x, "address kind", v32(s, 17));
		x_c(x, ' ');
		x_u(x, v8(s, 21));
		x_c(x, '.');
		x_u(x, v8(s, 22));
		x_c(x, '.');
		x_u(x, v8(s, 23));
		x_c(x, '.');
		x_u(x, v8(s, 24));
		x_ku(x, "port", v16(s, 25));
		x_ku(x, "priority", v8(s, 27));
		break;
	case DASAN_ISOLATE:
		x_s(x, "port isolation: ");
		x_s(x, on_off(v16(s, 2) == 0x000f));
		x_kh(x, "ports", v16(s, 2), 4);
		break;
	default:
		x_s(x, "(no setting of the ONT):");
		x_raw(x, s, !s->len);
		break;
	}
}

static void dasan_note(struct dasan *c, uint32_t flag, const uint8_t *val, uint32_t len)
{
	util_set_put(&c->u, 0, 0, 0, 0, flag, val, len, len, dasan_is_order(flag));
}

/* The head of every answer that carries something: the flag, the LLID,
 * f0 and three zeros. Returns its length. */
static uint32_t dasan_head(const struct dasan *c, uint8_t *out, uint32_t flag)
{
	out[0] = 0x00;
	out[1] = 0xd0;
	out[2] = 0xcb;
	oam_put16(out + 3, flag);
	oam_put16(out + 5, (uint32_t)llid_of(c));
	out[7] = 0xf0;
	out[8] = 0;
	out[9] = 0;
	out[10] = 0;
	return 11;
}

/* The version as that ONT words it: "6.7 #22" of the four digits 6722,
 * the third left out where it is 0. Returns the length. */
static unsigned dasan_version(const struct dasan *c, char *v)
{
	unsigned n = 0;

	v[n++] = "0123456789abcdef"[c->fw[0] >> 4];
	v[n++] = '.';
	v[n++] = "0123456789abcdef"[c->fw[0] & 0xf];
	v[n++] = ' ';
	v[n++] = '#';
	if (c->fw[1] >> 4)
		v[n++] = "0123456789abcdef"[c->fw[1] >> 4];
	v[n++] = "0123456789abcdef"[c->fw[1] & 0xf];
	v[n] = 0;
	return n;
}

/* The firmware of the two slots: the one that runs, and another that ONT
 * has none of. 41 bytes. */
static uint32_t dasan_fw_version(const struct dasan *c, uint8_t *out)
{
	static const char none[] = "0.0 #00";
	char v[8];
	unsigned vn = dasan_version(c, v), i;

	out[0] = 0x00;
	out[1] = 0xd0;
	out[2] = 0xcb;
	oam_put16(out + 3, DASAN_FW_VERSION);
	oam_put16(out + 5, (uint32_t)llid_of(c));
	out[7] = 0x01;
	out[8] = 0x00;
	zero(out + 9, 32);
	for (i = 0; i < vn; i++)
		out[9 + i] = (uint8_t)v[i];
	for (i = 0; none[i]; i++)
		out[25 + i] = (uint8_t)none[i];
	return 41;
}

/* The product name, " version " and the version, behind their length and
 * in front of 34 zeros. */
static uint32_t dasan_version_get(const struct dasan *c, uint8_t *out)
{
	static const char mid[] = " version ";
	char v[8];
	unsigned vn = dasan_version(c, v), i, n = dasan_head(c, out, DASAN_VERSION), text = 0;

	n += 2;                         /* the length of the text goes here */
	for (i = 0; c->name[i]; i++)
		out[n + text++] = (uint8_t)c->name[i];
	for (i = 0; mid[i]; i++)
		out[n + text++] = (uint8_t)mid[i];
	for (i = 0; i < vn; i++)
		out[n + text++] = (uint8_t)v[i];
	oam_put16(out + n - 2, text + 2);
	n += text;
	zero(out + n, 34);
	return n + 34;
}

/* The settings of five ports: four user ports and one that is always the
 * same. Of this stick's one user port the link is its own. */
static uint32_t dasan_ports_get(const struct dasan *c, uint8_t *out)
{
	static const uint8_t fixed[5] = { 0x02, 0x06, 0x00, 0x1a, 0x05 };
	static const uint8_t last[5] = { 0x04, 0x0a, 0x00, 0x00, 0x01 };
	int link = util_uni_link(&c->u);
	unsigned n = dasan_head(c, out, 0x0300), port;

	copy(out + n, fixed, 5);
	n += 5;
	for (port = 0; port < 4; port++) {
		int up = port == 0 && link > 0;

		out[n++] = (uint8_t)port;
		out[n++] = up ? 1 : 0;
		oam_put16(out + n, up ? 1000 : 10);
		n += 2;
		out[n++] = 0x01;
	}
	copy(out + n, last, 5);
	return n + 5;
}

/* One of the three frames of counters: type 1 the first two ports, type 2
 * the other two, ten numbers each; type 3 all four, five numbers each.
 * 92 bytes. */
static uint32_t dasan_stats(const struct dasan *c, uint8_t *out, unsigned type)
{
	struct port_stats s;
	uint8_t *w, *b = (uint8_t *)&s;
	unsigned i, n = dasan_head(c, out, DASAN_STATS);

	for (i = 0; i < sizeof s; i++)
		b[i] = 0;
	if (c->u.stats && c->u.stats(c->u.hw_ctx, 0, &s) != 0)
		for (i = 0; i < sizeof s; i++)
			b[i] = 0;
	out[n++] = (uint8_t)type;
	w = out + n;
	zero(w, 80);
	/* The first user port is the only one that counts anything. */
	if (type == 1) {
		oam_put32(w, (uint32_t)(s.rx_octets >> 32));
		oam_put32(w + 4, (uint32_t)s.rx_octets);
		oam_put32(w + 8, (uint32_t)s.rx_uc);
		oam_put32(w + 12, (uint32_t)s.rx_bc);
		oam_put32(w + 16, (uint32_t)s.rx_mc);
		oam_put32(w + 20, (uint32_t)(s.tx_octets >> 32));
		oam_put32(w + 24, (uint32_t)s.tx_octets);
		oam_put32(w + 28, (uint32_t)s.tx_uc);
		oam_put32(w + 32, (uint32_t)s.tx_bc);
		oam_put32(w + 36, (uint32_t)s.tx_mc);
	} else if (type == 3) {
		oam_put32(w, (uint32_t)s.rx_undersize);
		oam_put32(w + 4, (uint32_t)s.rx_oversize);
		oam_put32(w + 16, (uint32_t)s.rx_fcs);
	}
	return n + 80;
}

/* What that ONT says of a loop on its own: the LLID and two bytes. */
static void dasan_loop_report(struct dasan *c, struct oam_link *l, uint8_t b1, uint8_t b2,
			   uint32_t now_ms)
{
	uint8_t ev[9] = { 0x00, 0xd0, 0xcb, 0x09, 0x0c, 0, 0, 0, 0 };

	if (!l)
		return;
	oam_put16(ev + 5, (uint32_t)llid_of(c));
	ev[7] = b1;
	ev[8] = b2;
	(void)oam_link_send_org(l, ev, sizeof ev, now_ms);
}

/* A firmware image in blocks: a start with its size, blocks that each say
 * how many bytes there are with them, an end. That ONT is silent until
 * the end unless something is wrong, and so is this; nothing of the image
 * is looked at or kept. Returns the length of the answer, 0 for none. */
static uint32_t dasan_image(struct dasan *c, uint32_t flag, const uint8_t *p, uint32_t plen,
			 uint8_t *out)
{
	uint32_t word, sub, n, code = 0;
	uint8_t rec[8];

	if (plen < 14)
		return 0;
	/* The flag with a list of LLIDs in front: only for those of the
	 * list. A bit a LLID, the highest first, in two words. */
	if (flag == DASAN_IMAGE) {
		uint32_t id = (uint32_t)llid_of(c);

		if (id > 0x40)
			id -= 0x40;
		if (id >= 1 && id <= 0x20) {
			if (!((oam_get32(p + 2) >> (32 - id)) & 1u))
				return 0;
		} else if (id > 0x20 && id <= 0x40) {
			if (!((oam_get32(p + 6) >> (64 - id)) & 1u))
				return 0;
		} else {
			return 0;
		}
	}
	word = oam_get32(p + 10);
	sub = word >> 28;
	n = word & 0x0fffffffu;
	switch (sub) {
	case 1:         /* the start: n is the size */
		oam_put32(rec, n);
		rec[4] = c->image_refuse;
		dasan_note(c, DASAN_NOTE_IMAGE, rec, 5);
		if (n > DASAN_IMAGE_MAX || c->image_refuse) {
			c->image_open = 0;
			code = 1;
			break;
		}
		c->image_open = 1;
		c->image_size = n;
		c->image_got = 0;
		return 0;
	case 2:         /* a block: n is the bytes there are with it */
		if (!c->image_open)
			return 0;
		if (n > DASAN_IMAGE_MAX || n < c->image_got || n - c->image_got > DASAN_IMAGE_BLOCK) {
			code = 2;
			break;
		}
		c->image_got = n;
		c->image_blocks++;
		return 0;
	case 0:         /* the end */
		oam_put32(rec, c->image_got);
		oam_put32(rec + 4, c->image_size);
		dasan_note(c, DASAN_NOTE_IMAGE_END, rec, 8);
		if (c->image_open)
			c->images++;
		c->image_open = 0;
		code = 5;
		break;
	default:
		return 0;
	}
	out[0] = 0x00;
	out[1] = 0xd0;
	out[2] = 0xcb;
	oam_put16(out + 3, flag);
	oam_put16(out + 5, (uint32_t)llid_of(c));
	out[7] = (uint8_t)(code << 4);
	zero(out + 8, 7);
	return 15;
}

uint32_t dasan_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		      uint8_t *out, uint32_t room, uint32_t now_ms)
{
	struct dasan *c = priv;
	/* A frame that goes out beside the answer: built here, not where the
	 * link builds the answer. The longest is 92 bytes. */
	uint8_t extra[128];
	const uint8_t *p;
	uint32_t plen, flag, n;

	/* That ONT answers nothing shorter than this; the longest answer
	 * here is 92 bytes. */
	if (len <= 5 || room < 128)
		return 0;
	p = data + 3;
	plen = len - 3;
	flag = oam_get16(p);
	if (flag == DASAN_IMAGE || flag == DASAN_IMAGE_ALL) {
		n = dasan_image(c, flag, p, plen, out);
		if (n)
			c->answered++;
		return n;
	}
	if (dasan_is_set(flag)) {
		/* Taken in silence. Two of them make that ONT say something
		 * of its own accord about the loop detection they change. */
		dasan_note(c, flag, p + 2, plen - 2);
		c->silent++;
		if (flag == DASAN_LOOP && plen >= 11) {
			if (!p[10] && c->loop_on)
				dasan_loop_report(c, l, 0, 6, now_ms);
			c->loop_on = p[10] != 0;
		} else if (flag == DASAN_UNBLOCK && c->loop_on) {
			dasan_loop_report(c, l, 0, 3, now_ms);
		}
		return 0;
	}
	switch (flag) {
	case DASAN_VERSION:
		/* Two frames: the version, and the firmware of the slots
		 * behind it. */
		if (l) {
			n = dasan_version_get(c, extra);
			(void)oam_link_send_org(l, extra, n, now_ms);
			n = dasan_fw_version(c, out);
		} else {
			n = dasan_version_get(c, out);
		}
		break;
	case DASAN_FW_VERSION:
		n = dasan_fw_version(c, out);
		break;
	case DASAN_GET_0A:
		out[0] = 0x00;
		out[1] = 0xd0;
		out[2] = 0xcb;
		oam_put16(out + 3, flag);
		zero(out + 5, 7);
		n = 12;
		break;
	case DASAN_ECHO:
		out[0] = 0x00;
		out[1] = 0xd0;
		out[2] = 0xcb;
		oam_put16(out + 3, flag);
		n = 5;
		break;
	case DASAN_PORTS_GET:
		n = dasan_ports_get(c, out);
		break;
	case DASAN_STATS:
		/* Three frames, the last of them the answer. */
		if (l) {
			n = dasan_stats(c, extra, 1);
			(void)oam_link_send_org(l, extra, n, now_ms);
			n = dasan_stats(c, extra, 2);
			(void)oam_link_send_org(l, extra, n, now_ms);
		}
		n = dasan_stats(c, out, 3);
		break;
	default:
		c->unknown++;
		return 0;
	}
	c->answered++;
	return n;
}

static void dasan_start(struct dasan *c)
{
	c->loop_on = 1;
	c->image_open = 0;
	c->image_size = 0;
	c->image_got = 0;
	util_forget(&c->u);
}

static void dasan_reset(struct oam_link *l, void *priv)
{
	(void)l;
	dasan_start(priv);
}

void dasan_init(struct dasan *c, const uint8_t *fw, const char *name, int image_refuse)
{
	unsigned i;

	zero((uint8_t *)c, sizeof *c);
	util_init(&c->u, "dasan", dasan_text, c->set, DASAN_SETS, UTIL_SET_MAX);
	c->fw[0] = fw ? fw[0] : 0x67;
	c->fw[1] = fw ? fw[1] : 0x16;
	for (i = 0; name && i < sizeof c->name - 1 && name[i]; i++)
		c->name[i] = name[i];
	c->image_refuse = image_refuse != 0;
	dasan_start(c);
}

void dasan_llid(struct dasan *c, int (*fn)(void *ctx), void *ctx)
{
	c->llid = fn;
	c->llid_ctx = ctx;
}

void dasan_org(struct oam_org *o, struct dasan *c)
{
	o->oui[0] = 0x00;
	o->oui[1] = 0xd0;
	o->oui[2] = 0xcb;
	o->name = "dasan";
	o->priv = c;
	o->info = 0;
	o->pdu = dasan_pdu;
	o->reset = dasan_reset;
	o->tick = 0;
}

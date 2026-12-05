/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The CTC extended OAM of one logical link. ctc.h has what it is for and
 * what this image does with what the OLT sends.
 *
 * Where a comment says "as the stock firmware does", the behaviour is what
 * that firmware shows an OLT: which requests it answers, with which bytes,
 * and which it passes over in silence. An OLT profile written for the stock
 * stick meets the same answers here. Where this differs, the comment says
 * how and why.
 */
#include "ctc.h"
#include "util_in.h"

/* ---- small things ---------------------------------------------------- */

static int c_eq(const uint8_t *a, const uint8_t *b, uint32_t n)
{
	while (n--)
		if (*a++ != *b++)
			return 0;
	return 1;
}

static uint32_t c_strlen(const char *s)
{
	uint32_t n = 0;

	while (s[n])
		n++;
	return n;
}

/* s into a field of width bytes: left-aligned and NUL-padded, or
 * right-aligned behind NUL bytes. A longer string is cut. */
static void c_field(uint8_t *dst, const char *s, uint32_t width, int right)
{
	uint32_t n = c_strlen(s), i, off;

	if (n > width)
		n = width;
	off = right ? width - n : 0;
	zero(dst, width);
	for (i = 0; i < n; i++)
		dst[off + i] = (uint8_t)s[i];
}

static void note(struct ctc *c, const char *what)
{
	if (c->env && c->env->note)
		c->env->note(c->env->ctx, what);
}

/* A setting the OLT gave that is kept and read back and not programmed:
 * told as the other extensions tell what an OLT set (util.h), a line when
 * it is new or changed, and a place in the list of the status. */
enum {
	KEPT_HOST_OFF = 1, KEPT_SLA, KEPT_POLICING, KEPT_DS_RATE, KEPT_VLAN, KEPT_CLASS,
};

static void kept(struct ctc *c, unsigned what, const uint8_t *v, uint32_t n, int always)
{
	/* One place a setting: the stick has one port, and a set for "all
	 * ports" and one for the first are the same thing kept. */
	util_set_put(&c->u, 0, 0, 0, 0, what, v, n, n, always);
}

/* The OLT took it back: off the list. */
static void unkept(struct ctc *c, unsigned what)
{
	util_set_drop(&c->u, 0, 0, 0, 0, what);
}

static void ctc_line(struct txt *x, const struct util_set *s)
{
	static const char *const name[] = {
		"setting",
		"host port off (acknowledged, not done)",
		"service SLA (the queues stay strict priority)",
		"upstream rate limit of the port (not enforced)",
		"downstream rate limit of the port (not enforced)",
		"VLAN mode of the port (the port stays transparent)",
		"classification rules of the port",
	};

	x_s(x, "CTC ");
	x_s(x, name[s->op <= KEPT_CLASS ? s->op : 0]);
	x_c(x, ':');
	x_raw(x, s, !s->len);
}

/* What a handler answers. A get returns the length of the value it wrote
 * (0 or more), R_CODE(status) for a status with no value, or R_NONE for no
 * container at all. A set returns the status (CTC_SET_*), R_NONE, or
 * R_ABORT to send no reply to the whole request. */
#define R_NONE          (-1)
#define R_ABORT         (-2)
#define R_CODE(code)    (-(int)(code))          /* -128 .. -135 */
#define R_IS_CODE(r)    ((r) <= -0x80)

#define VAL_MAX         256                     /* the largest value of a get */
#define SET_MAX         1024                    /* the largest value of a set */

/* ---- versions --------------------------------------------------------- */

/* The (OUI, version) pairs this end offers, in the order it offers them.
 * Always under 11:11:11, whatever OUI the extension is registered under. */
static const uint8_t ctc_versions[5][4] = {
	{ 0x11, 0x11, 0x11, 0x01 },
	{ 0x11, 0x11, 0x11, 0x13 },
	{ 0x11, 0x11, 0x11, 0x20 },
	{ 0x11, 0x11, 0x11, 0x21 },
	{ 0x11, 0x11, 0x11, 0x30 },
};

int ctc_version_supported(const uint8_t oui[3], uint8_t version)
{
	unsigned i;

	for (i = 0; i < 5; i++)
		if (c_eq(oui, ctc_versions[i], 3) && version == ctc_versions[i][3])
			return 1;
	return 0;
}

/* ---- alarms ----------------------------------------------------------- */

/* The slot of an alarm id, or -1 for one this end does not have. */
static int alarm_slot(uint16_t id)
{
	static const uint16_t onu[5] = { 0x0002, 0x0003, 0x0004, 0x0005, 0x0007 };
	unsigned i;

	for (i = 0; i < 5; i++)
		if (id == onu[i])
			return (int)i;
	if (id >= 0x0101 && id <= 0x0134)
		return 5 + (id - 0x0101);
	if (id >= 0x0301 && id <= 0x0327)
		return 5 + 52 + (id - 0x0301);
	return -1;
}

/* The thresholds an alarm starts with: the optical "high" ones (odd ids)
 * never reached, the "low" ones at 0, the performance ones never reached. */
static uint32_t alarm_default(uint16_t id)
{
	if (id >= 0x0101 && id <= 0x0114) {
		if (id == 0x0109 || id == 0x0113)
			return 0x00007fffu;
		return (id & 1) ? 0xffffffffu : 0;
	}
	if ((id >= 0x0115 && id <= 0x0134) || (id >= 0x0306 && id <= 0x0327))
		return 0xffffffffu;
	return 0;
}

static int alarm_enabled(const struct ctc *c, int slot)
{
	return (c->alarm_on[slot / 8] >> (slot % 8)) & 1;
}

static void alarm_enable(struct ctc *c, int slot, int on)
{
	if (on)
		c->alarm_on[slot / 8] |= (uint8_t)(1u << (slot % 8));
	else
		c->alarm_on[slot / 8] &= (uint8_t)~(1u << (slot % 8));
}

/* ---- the state a link starts with ------------------------------------- */

static void churn_draw(struct ctc *c)
{
	uint32_t r = (c->env && c->env->random) ? c->env->random(c->env->ctx) : 0x5a17c3u;

	c->churn_key[0] = (uint8_t)(r >> 16);
	c->churn_key[1] = (uint8_t)(r >> 8);
	c->churn_key[2] = (uint8_t)r;
}

/* What a new registration starts from: the version is negotiated again,
 * the OLT authenticates again, and FEC is off until the OLT turns it on,
 * as the stock firmware starts every link. What the OLT configured stays:
 * it is kept for the status, and the OLT sends it again. */
static void link_start(struct ctc *c)
{
	c->disc_state = 1;
	c->version = 0;
	if (c->auth != CTC_AUTH_NONE)
		c->auth = CTC_AUTH_WAITING;
	c->churn_idx = 0;
	c->churn_any = 0;
	churn_draw(c);
	if (c->swdl_state != 0)
		c->swdl_state = 0;
}

void ctc_init(struct ctc *c, unsigned idx, const uint8_t mac[6],
	      const struct ctc_cfg *cfg, const struct ctc_env *env)
{
	static const uint8_t power_saving[6] = { 0x00, 0x00, 0x00, 0x00, 0x03, 0xb9 };
	unsigned i;
	uint16_t id;

	zero((uint8_t *)c, sizeof *c);
	util_init(&c->u, "ctc", ctc_line, c->set, CTC_SETS, UTIL_SET_MAX);
	c->cfg = cfg;
	c->env = env;
	c->idx = (uint8_t)idx;
	copy(c->mac, mac, 6);
	c->dba_n = 2;
	c->dba[0].bitmap = 0xff;
	for (i = 0; i < 8; i++)
		c->dba[0].th[i] = 0xffff;
	copy(c->power_saving, power_saving, 6);
	c->loop_detect = 1;
	c->aging_s = 300;
	c->mc_group_max = 64;
	c->fast_leave = 1;
	c->pm_period = 900;
	for (id = 0; id < 0x0400; id++) {
		int slot = alarm_slot(id);

		if (slot >= 0) {
			c->alarm_raise[slot] = alarm_default(id);
			c->alarm_clear[slot] = alarm_default(id);
		}
	}
	link_start(c);
}

void ctc_reset(struct oam_link *l, void *priv)
{
	struct ctc *c = priv;

	(void)l;
	link_start(c);
	if (c->env && c->env->fec_set && c->env->fec_set(c->env->ctx, c->idx, 0) < 0)
		c->cnt.hw_errors++;
}

void ctc_tick(struct oam_link *l, void *priv, uint32_t now_ms)
{
	struct ctc *c = priv;

	(void)l;
	if (c->reboot_pending && now_ms - c->reboot_at_ms >= 1000u) {
		c->reboot_pending = 0;
		c->cnt.resets_done++;
		if (c->env && c->env->reboot)
			c->env->reboot(c->env->ctx);
	}
}

/* ---- extended discovery: the Information TLV -------------------------- */

/* body: OUI[3], ExtSupport[1], Version[1], then (OUI[3], Version[1])...
 *
 * Three states. Waiting: the first TLV of the OLT is answered with the list
 * of versions this end speaks. Offered: the OLT names one; it is taken if
 * it is in the list and the OLT says it supports the extension, and the
 * answer says which. Agreed: nothing is added to an Information OAMPDU any
 * more, unless the OLT sends a list again, which starts over.
 */
uint32_t ctc_info(struct oam_link *l, void *priv, const uint8_t *body, uint32_t blen,
		  uint8_t *out, uint32_t room)
{
	struct ctc *c = priv;
	uint8_t ext, ver;
	unsigned i, entries;

	(void)l;
	if (blen < 5)
		return 0;
	ext = body[3];
	ver = body[4];
	if (ext > 1)
		return 0;
	entries = (blen - 5) / 4;

	switch (c->disc_state) {
	case 1:
		if (room < 27)
			return 0;
		c->disc_state = 2;
		out[0] = OAM_TLV_ORG;
		out[1] = 27;
		copy(out + 2, body, 3);
		out[5] = ctc_version_supported(body, ver) ? 1 : 0;
		out[6] = 0;
		for (i = 0; i < 5; i++)
			copy(out + 7 + 4 * i, ctc_versions[i], 4);
		return 27;
	case 2: {
		int ok = ctc_version_supported(body, ver) && ext == 1;

		if (room < 7)
			return 0;
		if (ok) {
			c->disc_state = 3;
			c->version = ver;
			note(c, "CTC version agreed");
		} else {
			c->disc_state = 1;
		}
		out[0] = OAM_TLV_ORG;
		out[1] = 7;
		copy(out + 2, body, 3);
		out[5] = ok ? 1 : 0;
		out[6] = ver;
		return 7;
	}
	default:
		if (entries >= 1 && ext == 1) {
			c->disc_state = 1;
			c->version = 0;
		}
		return 0;
	}
}

/* ---- object instances -------------------------------------------------- */

/* The old form: one byte that is a port. */
void ctc_inst_old(struct ctc_inst *in, uint16_t leaf, uint8_t v)
{
	in->valid = 0;
	in->branch = CTC_BR_INST_OLD;
	in->leaf = leaf;
	in->raw = v;
	if (leaf != 0x0001)
		return;
	in->valid = 1;
	if (v == 0x00) {
		in->ptype = CTC_PORT_PON;
		in->port = 0;
	} else if (v <= 0x4f) {
		in->ptype = CTC_PORT_ETH;
		in->port = v;
	} else if (v <= 0x8f) {
		in->ptype = 0x02;
		in->port = (uint16_t)(v - 0x4f);
	} else if (v <= 0x9f) {
		in->ptype = 0x05;
		in->port = (uint16_t)(v - 0x90);
	} else if (v <= 0xfe) {
		in->ptype = 0x81;
		in->port = (uint16_t)(v - 0x9f);
	} else {
		in->ptype = CTC_PORT_ETH;
		in->port = CTC_PORT_ALL;
	}
}

/* The new form: four bytes, a port, an LLID or a PON interface. */
void ctc_inst_new(struct ctc_inst *in, uint16_t leaf, const uint8_t *b)
{
	in->valid = 0;
	in->branch = CTC_BR_INST_NEW;
	in->leaf = leaf;
	in->raw = oam_get32(b);
	in->ptype = 0;
	in->port = 0;
	if (leaf == 0x0001) {
		in->valid = 1;
		in->ptype = b[0];
		in->port = oam_get16(b + 2);
	} else if (leaf == 0x0003) {
		in->valid = 1;
		in->port = oam_get16(b + 2);
	} else if (leaf == 0x0004) {
		in->valid = 1;
		in->port = b[3] & 1u;
	}
}

int ctc_inst_all_ports(const struct ctc_inst *in)
{
	return in->valid && in->leaf == 0x0001 && in->ptype == CTC_PORT_ETH &&
	       in->port == CTC_PORT_ALL;
}

/* The one port every per-port variable is about: the host port, port 1. */
int ctc_inst_uni(const struct ctc_inst *in)
{
	return in->valid && in->leaf == 0x0001 && in->ptype == CTC_PORT_ETH &&
	       in->port >= 1 && in->port <= CTC_UNI_PORTS;
}

/* The instance back into the reply, for port number port. */
static void inst_echo(struct wr *w, const struct ctc_inst *in, uint16_t port)
{
	wr_b(w, in->branch);
	wr_16(w, in->leaf);
	if (in->branch == CTC_BR_INST_OLD) {
		wr_b(w, 1);
		wr_b(w, port == CTC_PORT_ALL ? 0xff : (in->port == port ? (uint8_t)in->raw :
						       (uint8_t)port));
	} else {
		uint32_t raw = in->raw;

		if (in->leaf == 0x0001)
			raw = (raw & 0xffff0000u) | port;
		wr_b(w, 4);
		wr_32(w, raw);
	}
}

/* ---- the variables: get ------------------------------------------------ */

typedef int (*get_fn)(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
		      uint8_t *v);
typedef int (*set_fn)(struct ctc *c, const struct ctc_inst *in, const uint8_t *v,
		      uint32_t n);

static int g_u32(uint8_t *v, uint32_t x)
{
	oam_put32(v, x);
	return 4;
}

/* The host port is always enabled and always negotiates: nothing the OLT
 * sends turns either off (the acPhyAdminControl and acAutoNegAdminControl
 * actions below), because the host port is the only way into the stick. */
static int g_phy_admin(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)c;
	(void)param;
	return ctc_inst_uni(in) ? g_u32(v, 2) : R_NONE;
}

/* 10BASE-T, 100BASE-TX and 1000BASE-T, as the stock firmware describes its
 * one gigabit port. */
static int g_local_ability(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			   uint8_t *v)
{
	(void)c;
	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	oam_put32(v, 3);
	oam_put32(v + 4, 0x0e);
	oam_put32(v + 8, 0x19);
	oam_put32(v + 12, 0x28);
	return 16;
}

/* 1000BASE-T full duplex: what the host port links at. */
static int g_adv_ability(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			 uint8_t *v)
{
	(void)c;
	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	oam_put32(v, 1);
	oam_put32(v + 4, 0x192);
	return 8;
}

static int g_fec_ability(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			 uint8_t *v)
{
	(void)c;
	(void)in;
	(void)param;
	return g_u32(v, 2);
}

static int g_fec_mode(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	int on;

	(void)in;
	(void)param;
	if (!c->env || !c->env->fec_get)
		return R_NONE;
	on = c->env->fec_get(c->env->ctx, c->idx);
	if (on < 0) {
		c->cnt.hw_errors++;
		return R_NONE;
	}
	return g_u32(v, on ? 2 : 3);
}

static int g_onu_sn(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)in;
	(void)param;
	c_field(v, c->cfg->vendor_id, 4, 0);
	c_field(v + 4, c->cfg->model, 4, 0);
	copy(v + 8, c->mac, 6);
	c_field(v + 14, c->cfg->hw_ver, 8, 1);
	c_field(v + 22, c->cfg->sw_ver, 16, 1);
	if (c->version != 0x30)
		return 38;
	c_field(v + 38, c->cfg->ext_model, 16, 1);
	return 54;
}

/* The stock firmware sends 39 bytes of which the last eleven are whatever
 * its buffer held. This sends the text. */
static int g_firmware_ver(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			  uint8_t *v)
{
	uint32_t n = c_strlen(c->cfg->fw_ver);

	(void)in;
	(void)param;
	if (n == 0)
		return R_NONE;
	c_field(v, c->cfg->fw_ver, n, 0);
	return (int)n;
}

static int g_chipset(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	static const uint8_t id[7] = { 0x04, 0x79, 0x96, 0x02, 0x03, 0x09, 0x08 };

	(void)in;
	(void)param;
	copy(v, id, 7);
	v[7] = c->cfg->chip_rev;
	return 8;
}

/* One gigabit port, no fast Ethernet, no POTS, no E1, eight queues each
 * way, no battery. */
static int g_caps1(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)c;
	(void)in;
	(void)param;
	zero(v, 26);
	v[0] = 0x01;
	v[1] = CTC_UNI_PORTS;
	v[9] = 0x01;
	v[21] = 8;
	v[22] = 8;
	v[23] = 8;
	v[24] = 8;
	return 26;
}

static int g_optics(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)in;
	(void)param;
	if (!c->env || !c->env->optics || c->env->optics(c->env->ctx, v) < 0) {
		c->cnt.hw_errors++;
		return R_NONE;
	}
	return 10;
}

static int g_sla(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)in;
	(void)param;
	if (!c->sla_len) {
		v[0] = 0;
		return 1;
	}
	copy(v, c->sla, c->sla_len);
	return c->sla_len;
}

/* A single-family unit with one LLID, one PON interface, no slots, and
 * five interface types of which only the gigabit one has a port. */
static int g_caps2(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	static const uint8_t types[5] = { 0, 1, 2, 7, 6 };
	unsigned i;

	(void)c;
	(void)in;
	(void)param;
	zero(v, 40);
	v[4] = 1;
	v[6] = 1;
	v[8] = 5;
	for (i = 0; i < 5; i++)
		v[9 + 6 * i + 3] = types[i];
	v[9 + 5] = CTC_UNI_PORTS;
	return 40;
}

static int g_holdover(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)in;
	(void)param;
	oam_put32(v, c->holdover_on ? 2 : 1);
	oam_put32(v + 4, c->holdover_ms);
	return 8;
}

static int g_no_resource(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			 uint8_t *v)
{
	(void)c;
	(void)in;
	(void)param;
	(void)v;
	return R_CODE(CTC_SET_NO_RESOURCE);
}

/* No IPv6, no power supply control, one service. */
static int g_caps3(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)in;
	(void)param;
	v[0] = 0;
	v[1] = 0;
	v[2] = (c->sla_len > 7 && c->sla[7] > 1) ? c->sla[7] : 1;
	return 3;
}

/* No sleep mode, no early wake-up. The stock firmware announces the
 * transmitter sleep mode and then does nothing when told to sleep; this
 * says what is true, and an OLT then never asks. */
static int g_power_caps(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			uint8_t *v)
{
	(void)c;
	(void)in;
	(void)param;
	v[0] = 0x00;
	v[1] = 0x01;
	return 2;
}

static int g_power_cfg(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)in;
	(void)param;
	v[0] = 0xff;
	copy(v + 1, c->power_saving, 6);
	return 7;
}

static int g_link_state(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			uint8_t *v)
{
	int up;

	(void)param;
	if (!ctc_inst_uni(in) || !c->env || !c->env->uni_link)
		return R_NONE;
	up = c->env->uni_link(c->env->ctx);
	if (up < 0)
		return R_NONE;
	v[0] = up ? 1 : 0;
	return 1;
}

static int g_pause(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	v[0] = c->pause;
	return 1;
}

static int g_policing(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	if (!c->policing_len) {
		v[0] = 0;
		return 1;
	}
	copy(v, c->policing, c->policing_len);
	return c->policing_len;
}

static int g_voip(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)param;
	if (!in->valid)
		return R_NONE;
	v[0] = c->voip;
	return 1;
}

static int g_ds_rate(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	if (!c->ds_rate_len) {
		v[0] = 0;
		return 1;
	}
	copy(v, c->ds_rate, c->ds_rate_len);
	return c->ds_rate_len;
}

/* Deactivated (1) until the OLT says otherwise; this image detects no loop
 * either way. The stock firmware answers two bytes of its stack here. */
static int g_loop_detect(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			 uint8_t *v)
{
	(void)param;
	return ctc_inst_uni(in) ? g_u32(v, c->loop_detect) : R_NONE;
}

static int g_aging(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)in;
	(void)param;
	return g_u32(v, c->aging_s);
}

/* Transparent: what the port is, whatever mode the OLT set (s_vlan()). */
static int g_vlan(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)c;
	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	v[0] = 0x00;
	return 1;
}

static int g_class(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	unsigned i, n = 2, rules = 0;

	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	for (i = 0; i < CTC_CLASS_RULES; i++) {
		if (!c->class_len[i])
			continue;
		copy(v + n, c->class_rule[i], c->class_len[i]);
		n += c->class_len[i];
		rules++;
	}
	v[0] = 0x03;
	v[1] = (uint8_t)rules;
	return (int)n;
}

static int g_mc_vlan(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	unsigned i;

	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	v[0] = 0x03;
	for (i = 0; i < c->mc_vlans; i++)
		oam_put16(v + 1 + 2 * i, c->mc_vlan[i]);
	return 1 + 2 * c->mc_vlans;
}

static int g_mc_tag(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	v[0] = c->mc_tag_oper;
	return 1;
}

static int g_mc_switch(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)in;
	(void)param;
	v[0] = c->mc_switch;
	return 1;
}

/* No controlled group: this end keeps none. */
static int g_mc_control(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			uint8_t *v)
{
	(void)c;
	(void)in;
	(void)param;
	v[0] = 0x03;
	v[1] = 0x00;
	v[2] = 0x00;
	return 3;
}

static int g_mc_group_max(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			  uint8_t *v)
{
	(void)param;
	if (!ctc_inst_uni(in))
		return R_NONE;
	v[0] = c->mc_group_max;
	return 1;
}

static int g_fast_leave_ability(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
				uint8_t *v)
{
	static const uint8_t modes[6] = { 0x00, 0x01, 0x10, 0x11, 0x02, 0x03 };
	unsigned i;

	(void)c;
	(void)in;
	(void)param;
	oam_put32(v, 6);
	for (i = 0; i < 6; i++)
		oam_put32(v + 4 + 4 * i, modes[i]);
	return 28;
}

static int g_fast_leave(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			uint8_t *v)
{
	(void)in;
	(void)param;
	return g_u32(v, c->fast_leave);
}

static int g_none(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)c;
	(void)in;
	(void)param;
	(void)v;
	return R_NONE;
}

/* The request names the alarm in two bytes after the descriptor. */
static int g_alarm_admin(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			 uint8_t *v)
{
	int slot;

	(void)in;
	if (!param)
		return R_NONE;
	slot = alarm_slot(oam_get16(param));
	copy(v, param, 2);
	oam_put32(v + 2, slot >= 0 && alarm_enabled(c, slot) ? 2 : 1);
	return 6;
}

/* The raise and the clear threshold. (The stock firmware sends the raise
 * threshold twice.) */
static int g_alarm_threshold(struct ctc *c, const struct ctc_inst *in, const uint8_t *param,
			     uint8_t *v)
{
	int slot;

	(void)in;
	if (!param)
		return R_NONE;
	slot = alarm_slot(oam_get16(param));
	copy(v, param, 2);
	oam_put32(v + 2, slot >= 0 ? c->alarm_raise[slot] : 0);
	oam_put32(v + 6, slot >= 0 ? c->alarm_clear[slot] : 0);
	return 10;
}

/* Performance monitoring: off, and it stays off (s_pm_status()). */
static int g_pm_status(struct ctc *c, const struct ctc_inst *in, const uint8_t *param, uint8_t *v)
{
	(void)in;
	(void)param;
	oam_put16(v, 1);
	oam_put32(v + 2, c->pm_period);
	return 6;
}

/* ---- the variables: set ------------------------------------------------ */

static int s_fec_mode(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	uint32_t x;

	(void)in;
	if (n != 4)
		return R_NONE;
	x = oam_get32(v);
	if (x != 2 && x != 3)
		return CTC_SET_BAD_PARAM;
	if (!c->env || !c->env->fec_set || c->env->fec_set(c->env->ctx, c->idx, x == 2) < 0) {
		c->cnt.hw_errors++;
		return CTC_SET_NO_RESOURCE;
	}
	note(c, x == 2 ? "the OLT turned FEC on" : "the OLT turned FEC off");
	return CTC_SET_OK;
}

/* acPhyAdminControl, acAutoNegAdminControl: 1 off, 2 on. Checked,
 * acknowledged and not done (g_phy_admin()). */
static int s_admin_1_2(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	uint32_t x;

	if (n != 4 || !ctc_inst_uni(in))
		return R_NONE;
	x = oam_get32(v);
	if (x != 1 && x != 2)
		return CTC_SET_BAD_PARAM;
	if (x == 1) {
		c->cnt.set_refused++;
		kept(c, KEPT_HOST_OFF, v, n, 1);
	} else {
		unkept(c, KEPT_HOST_OFF);
	}
	return CTC_SET_OK;
}

/* acAutoNegRestartAutoConfig: nothing to restart. */
static int s_autoneg_restart(struct ctc *c, const struct ctc_inst *in, const uint8_t *v,
			     uint32_t n)
{
	(void)c;
	(void)v;
	(void)n;
	return ctc_inst_uni(in) ? CTC_SET_OK : R_NONE;
}

static int s_sla(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	unsigned i, services;

	(void)in;
	if (n == 1 && v[0] == 0) {
		c->sla_len = 0;
		unkept(c, KEPT_SLA);
		return CTC_SET_OK;
	}
	if (n < 18 || (n - 8) % 10 || n > CTC_SLA_MAX || v[0] > 1 || v[1] >= 3)
		return CTC_SET_BAD_PARAM;
	services = v[7];
	if (services > 8 || n != 8 + 10 * services)
		return CTC_SET_BAD_PARAM;
	for (i = 0; i < services; i++)
		if (v[8 + 10 * i + 9] > 100)
			return CTC_SET_BAD_PARAM;
	if (v[0] == 0) {
		c->sla_len = 0;
		unkept(c, KEPT_SLA);
		return CTC_SET_OK;
	}
	copy(c->sla, v, n);
	c->sla_len = (uint8_t)n;
	kept(c, KEPT_SLA, v, n, 0);
	return CTC_SET_OK;
}

static int s_holdover(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	uint32_t state;

	(void)in;
	if (n != 8)
		return R_NONE;
	state = oam_get32(v);
	if (state != 1 && state != 2)
		return CTC_SET_BAD_PARAM;
	c->holdover_on = state == 2;
	c->holdover_ms = (uint16_t)oam_get32(v + 4);
	return CTC_SET_OK;
}

static int s_ok(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)c;
	(void)in;
	(void)v;
	(void)n;
	return CTC_SET_OK;
}

static int s_no_resource(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)c;
	(void)in;
	(void)v;
	(void)n;
	return CTC_SET_NO_RESOURCE;
}

static int s_power_cfg(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)in;
	if (n != 7)
		return R_NONE;
	copy(c->power_saving, v + 1, 6);
	return CTC_SET_OK;
}

static int s_pause(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	if (n != 1 || !ctc_inst_uni(in))
		return R_NONE;
	if (v[0] > 1)
		return CTC_SET_BAD_PARAM;
	c->pause = v[0];
	return CTC_SET_OK;
}

static int s_policing(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	if (!ctc_inst_uni(in))
		return R_NONE;
	if (n == 1 && v[0] == 0) {
		c->policing_len = 0;
		unkept(c, KEPT_POLICING);
		return CTC_SET_OK;
	}
	if (n != 10 || v[0] != 1)
		return CTC_SET_BAD_PARAM;
	copy(c->policing, v, 10);
	c->policing_len = 10;
	kept(c, KEPT_POLICING, v, n, 0);
	return CTC_SET_OK;
}

static int s_voip(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)in;
	if (n < 1)
		return R_NONE;
	c->voip = v[0];
	return CTC_SET_OK;
}

static int s_ds_rate(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	if (!ctc_inst_uni(in))
		return R_NONE;
	if (n == 1 && v[0] == 0) {
		c->ds_rate_len = 0;
		unkept(c, KEPT_DS_RATE);
		return CTC_SET_OK;
	}
	if (n != 7 || v[0] != 1)
		return CTC_SET_BAD_PARAM;
	copy(c->ds_rate, v, 7);
	c->ds_rate_len = 7;
	kept(c, KEPT_DS_RATE, v, n, 0);
	return CTC_SET_OK;
}

static int s_loop_detect(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)in;
	if (n == 4 && (oam_get32(v) == 1 || oam_get32(v) == 2))
		c->loop_detect = oam_get32(v);
	return CTC_SET_OK;
}

/* PortDisableLooped: a port or all of them. */
static int s_loop_disable(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)c;
	if (n != 4 || !(ctc_inst_uni(in) || ctc_inst_all_ports(in)))
		return R_NONE;
	return oam_get32(v) > 1 ? CTC_SET_BAD_PARAM : CTC_SET_OK;
}

static int s_loop_params(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)c;
	if (n < 8 || !(ctc_inst_uni(in) || ctc_inst_all_ports(in)) || oam_get16(v) == 0)
		return R_NONE;
	return CTC_SET_OK;
}

static int s_aging(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)in;
	if (n != 4)
		return R_NONE;
	c->aging_s = oam_get32(v);
	return CTC_SET_OK;
}

/* The VLAN mode of the port. Whatever the OLT asks for, the port stays
 * transparent, as on a stock stick with its factory settings; what was
 * asked is kept so that the status can show which tags the OLT expects the
 * host to send. A value that is not a VLAN configuration is not answered.
 *
 *   00                                  transparent
 *   01 tag[4]                           tag
 *   02 tag[4] (tag[4] tag[4])...        translation
 *   03 tag[4] tables[2] ...             N:1 aggregation
 *   04 tag[4] tag[4]...                 trunk
 */
static int s_vlan(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	int ok;

	if (!ctc_inst_uni(in))
		return CTC_SET_BAD_PARAM;
	if (n < 1)
		return R_NONE;
	switch (v[0]) {
	case 0:
		ok = n == 1;
		break;
	case 1:
		ok = n == 5;
		break;
	case 2:
		ok = n >= 5 && (n - 5) % 8 == 0;
		break;
	case 3:
		ok = n >= 7;
		break;
	case 4:
		ok = n >= 5 && (n - 5) % 4 == 0;
		break;
	default:
		ok = 0;
	}
	if (!ok)
		return R_NONE;
	if (n > CTC_VLAN_MAX)
		return CTC_SET_NO_RESOURCE;
	if (n != c->vlan_len || !c_eq(c->vlan, v, n)) {
		copy(c->vlan, v, n);
		c->vlan_len = (uint16_t)n;
		if (v[0] != 0)
			kept(c, KEPT_VLAN, v, n, 0);
		else
			unkept(c, KEPT_VLAN);
	}
	return CTC_SET_OK;
}

/* A classification rule: precedence, length, queue, priority, entries,
 * then per entry a field, a value of 6 bytes (16 from field 0x0c on) and
 * an operator. Its size, or 0 when it does not fit n. */
static uint32_t class_rule_len(const uint8_t *r, uint32_t n)
{
	if (n < 2 || (uint32_t)r[1] + 2 > n || r[1] < 3)
		return 0;
	return (uint32_t)r[1] + 2;
}

static int s_class(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	uint32_t off = 2, len;
	unsigned i, k, rules;

	if (!ctc_inst_uni(in))
		return CTC_SET_NO_RESOURCE;
	if (n < 1)
		return R_NONE;
	if (v[0] == 2) {
		for (i = 0; i < CTC_CLASS_RULES; i++)
			c->class_len[i] = 0;
		unkept(c, KEPT_CLASS);
		return CTC_SET_OK;
	}
	if (v[0] > 2 || n < 2)
		return CTC_SET_BAD_PARAM;
	rules = v[1];
	for (i = 0; i < rules; i++) {
		const uint8_t *r = v + off;
		unsigned slot;

		len = class_rule_len(r, n - off);
		if (!len)
			return CTC_SET_BAD_PARAM;
		off += len;
		if (r[0] < 1 || r[0] > CTC_CLASS_RULES)
			return CTC_SET_BAD_PARAM;
		slot = r[0] - 1u;
		if (v[0] == 0) {
			c->class_len[slot] = 0;
			continue;
		}
		/* One condition a rule, "equal" or "always". */
		if (r[4] >= 2 || len > CTC_CLASS_RULE_MAX)
			return CTC_SET_NO_RESOURCE;
		if (r[4] == 1) {
			uint32_t vlen = r[5] < 0x0c ? 6u : 16u;

			if (r[5] >= 0x13 || len != 5 + 1 + vlen + 1)
				return CTC_SET_BAD_PARAM;
			if (r[5 + 1 + vlen] != 0x01 && r[5 + 1 + vlen] != 0x07)
				return CTC_SET_NO_RESOURCE;
		}
		/* A rule in the way moves down with those after it. */
		if (c->class_len[slot]) {
			for (k = CTC_CLASS_RULES - 1; k > slot; k--) {
				copy(c->class_rule[k], c->class_rule[k - 1], CTC_CLASS_RULE_MAX);
				c->class_len[k] = c->class_len[k - 1];
				if (c->class_len[k])
					c->class_rule[k][0] = (uint8_t)(k + 1);
			}
		}
		copy(c->class_rule[slot], r, len);
		c->class_len[slot] = (uint8_t)len;
	}
	if (v[0] == 1 && rules) {
		kept(c, KEPT_CLASS, v, n, 0);
	} else if (v[0] == 0) {
		/* The last rule deleted: none is asked any more. */
		for (i = 0; i < CTC_CLASS_RULES && !c->class_len[i]; i++)
			;
		if (i == CTC_CLASS_RULES)
			unkept(c, KEPT_CLASS);
	}
	return CTC_SET_OK;
}

static int s_mc_vlan(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	uint32_t off;
	unsigned i, k;

	if (!ctc_inst_uni(in) || n < 1)
		return R_NONE;
	if (c->mc_switch != 0)
		return CTC_SET_NO_RESOURCE;
	if (v[0] == 2) {
		if (n != 1)
			return CTC_SET_BAD_PARAM;
		c->mc_vlans = 0;
		return CTC_SET_OK;
	}
	if (v[0] > 1 || (n - 1) % 2)
		return CTC_SET_BAD_PARAM;
	for (off = 1; off + 2 <= n; off += 2) {
		uint16_t vid = oam_get16(v + off);

		for (i = 0; i < c->mc_vlans && c->mc_vlan[i] != vid; i++)
			;
		if (v[0] == 1) {
			if (i < c->mc_vlans)
				continue;
			if (c->mc_vlans >= CTC_MC_VLANS)
				return CTC_SET_NO_RESOURCE;
			c->mc_vlan[c->mc_vlans++] = vid;
		} else if (i < c->mc_vlans) {
			for (k = i; k + 1 < c->mc_vlans; k++)
				c->mc_vlan[k] = c->mc_vlan[k + 1];
			c->mc_vlans--;
		}
	}
	return CTC_SET_OK;
}

static int s_mc_tag(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	if (!ctc_inst_uni(in) || n < 1)
		return R_NONE;
	if (v[0] > 2)
		return CTC_SET_BAD_PARAM;
	if (v[0] == 2 && (n < 2 || v[1] > 16 || n != 2 + 4u * v[1]))
		return CTC_SET_BAD_PARAM;
	c->mc_tag_oper = v[0];
	return CTC_SET_OK;
}

/* 0 IGMP snooping, 1 controlled by the OLT, 0x64 neither. This image
 * floods multicast on an EPON line in all three. */
static int s_mc_switch(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)in;
	if (n != 1 || (v[0] != 0 && v[0] != 1 && v[0] != 0x64))
		return R_NONE;
	c->mc_switch = v[0];
	return CTC_SET_OK;
}

/* Groups the OLT adds or removes for a port: acknowledged, none kept. */
static int s_mc_control(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)c;
	(void)in;
	if (n == 1 && v[0] == 2)
		return CTC_SET_OK;
	if (n < 3 || v[0] > 1)
		return CTC_SET_BAD_PARAM;
	if (v[1] == 2 || v[1] == 4)
		return CTC_SET_NO_RESOURCE;
	if (v[2] > 64 || n != 3 + 10u * v[2])
		return CTC_SET_BAD_PARAM;
	return CTC_SET_OK;
}

static int s_mc_group_max(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	if (!ctc_inst_uni(in) || n != 1)
		return R_NONE;
	c->mc_group_max = v[0];
	return CTC_SET_OK;
}

static int s_fast_leave(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)in;
	if (n != 4 || (oam_get32(v) != 1 && oam_get32(v) != 2))
		return CTC_SET_BAD_PARAM;
	c->fast_leave = (uint8_t)oam_get32(v);
	return CTC_SET_OK;
}

/* Alarm id[2], 1 disable or 2 enable. Any other value changes nothing and
 * is acknowledged all the same. */
static int s_alarm_admin(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	int slot;
	uint32_t cfg;

	(void)in;
	if (n != 6)
		return R_NONE;
	slot = alarm_slot(oam_get16(v));
	cfg = oam_get32(v + 2);
	if (slot >= 0 && (cfg == 1 || cfg == 2))
		alarm_enable(c, slot, cfg == 2);
	return CTC_SET_OK;
}

static int s_alarm_threshold(struct ctc *c, const struct ctc_inst *in, const uint8_t *v,
			     uint32_t n)
{
	int slot;

	(void)in;
	if (n != 10)
		return R_NONE;
	slot = alarm_slot(oam_get16(v));
	if (slot >= 0) {
		c->alarm_raise[slot] = oam_get32(v + 2);
		c->alarm_clear[slot] = oam_get32(v + 6);
	}
	return CTC_SET_OK;
}

/* The laser off: action[2], ONU id[6], transmitter id[4], or the action as
 * four bytes and no transmitter id. An ONU id that is neither this link's
 * address nor the broadcast one is another ONU's business: the whole
 * request goes unanswered. Transmitter 1 is the standby one of a protected
 * ONU, which this is not. Action 0 lights the laser again, 0xffff leaves
 * it off, anything else is a number of seconds. */
static int s_tx_power(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	static const uint8_t all[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	const uint8_t *id;
	uint32_t action, tx = 0;

	(void)in;
	if (n == 12) {
		action = oam_get16(v);
		id = v + 2;
		tx = oam_get32(v + 8);
	} else if (n == 10) {
		action = oam_get32(v) & 0xffffu;
		id = v + 4;
	} else {
		return R_ABORT;
	}
	if (!c_eq(id, c->mac, 6) && !c_eq(id, all, 6))
		return R_ABORT;
	if (tx == 1)
		return R_NONE;
	if (!c->env || !c->env->tx_power || c->env->tx_power(c->env->ctx, action) < 0) {
		c->cnt.hw_errors++;
		return CTC_SET_NO_RESOURCE;
	}
	note(c, action ? "the OLT turned the laser off" : "the OLT turned the laser on again");
	return CTC_SET_OK;
}

/* Status 1 off, 2 on. This image collects none of the counters the
 * monitoring would report, so it does not pretend to: on is refused. */
static int s_pm_status(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	uint16_t status;

	(void)in;
	if (n != 6)
		return R_NONE;
	status = oam_get16(v);
	if (status != 1 && status != 2)
		return R_NONE;
	if (status == 2)
		return CTC_SET_NO_RESOURCE;
	c->pm_period = oam_get32(v + 2);
	return CTC_SET_OK;
}

/* Reset ONU. EPON_ACCEPT_REBOOT decides: refused (the default), done a
 * second after the answer left, or acknowledged and not done. The stock
 * firmware reboots before it can answer. */
static int s_reset(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)in;
	(void)v;
	(void)n;
	switch (c->cfg->accept_reboot) {
	case 1:
		c->reboot_pending = 2;          /* armed by the walk, with the time */
		note(c, "the OLT reset the ONU: rebooting");
		return CTC_SET_OK;
	case 2:
		c->cnt.resets_refused++;
		note(c, "the OLT reset the ONU: acknowledged, not rebooting");
		return CTC_SET_OK;
	default:
		c->cnt.resets_refused++;
		note(c, "the OLT reset the ONU: refused");
		return CTC_SET_NO_RESOURCE;
	}
}

/* Sleep Control: this end does not sleep (g_power_caps()). */
static int s_sleep(struct ctc *c, const struct ctc_inst *in, const uint8_t *v, uint32_t n)
{
	(void)c;
	(void)in;
	if (n != 10 || oam_get32(v) > 62500000u || oam_get32(v + 4) > 62500000u)
		return R_NONE;
	return CTC_SET_NO_RESOURCE;
}

/* ---- the table --------------------------------------------------------- */

struct var {
	uint8_t branch;
	uint16_t leaf;
	get_fn get;
	set_fn set;
};

static const struct var ctc_vars[] = {
	{ 0x07, 0x0025, g_phy_admin, 0 },               /* aPhyAdminState */
	{ 0x07, 0x004f, g_phy_admin, 0 },               /* aAutoNegAdminState */
	{ 0x07, 0x0052, g_local_ability, 0 },
	{ 0x07, 0x0053, g_adv_ability, 0 },
	{ 0x07, 0x0139, g_fec_ability, 0 },
	{ 0x07, 0x013a, g_fec_mode, s_fec_mode },
	{ 0x09, 0x0005, 0, s_admin_1_2 },               /* acPhyAdminControl */
	{ 0x09, 0x000b, 0, s_autoneg_restart },
	{ 0x09, 0x000c, 0, s_admin_1_2 },               /* acAutoNegAdminControl */
	{ 0xc7, 0x0001, g_onu_sn, 0 },
	{ 0xc7, 0x0002, g_firmware_ver, 0 },
	{ 0xc7, 0x0003, g_chipset, 0 },
	{ 0xc7, 0x0004, g_caps1, 0 },
	{ 0xc7, 0x0005, g_optics, 0 },
	{ 0xc7, 0x0006, g_sla, s_sla },
	{ 0xc7, 0x0007, g_caps2, 0 },
	{ 0xc7, 0x0008, g_holdover, s_holdover },
	/* A management address on the fibre side: this image offers none. */
	{ 0xc7, 0x0009, g_no_resource, s_no_resource },
	{ 0xc7, 0x000a, g_no_resource, s_ok },          /* SNMP parameters */
	{ 0xc7, 0x000b, g_no_resource, s_no_resource }, /* active PON interface */
	{ 0xc7, 0x000c, g_caps3, 0 },
	{ 0xc7, 0x000d, g_power_caps, 0 },
	{ 0xc7, 0x000e, g_power_cfg, s_power_cfg },
	{ 0xc7, 0x000f, g_none, s_no_resource },        /* protection parameters */
	{ 0xc7, 0x0011, g_link_state, 0 },
	{ 0xc7, 0x0012, g_pause, s_pause },
	{ 0xc7, 0x0013, g_policing, s_policing },
	{ 0xc7, 0x0014, g_voip, s_voip },
	{ 0xc7, 0x0016, g_ds_rate, s_ds_rate },
	{ 0xc7, 0x0017, g_loop_detect, s_loop_detect },
	{ 0xc7, 0x0018, 0, s_loop_disable },
	{ 0xc7, 0x0019, 0, s_loop_params },
	{ 0xc7, 0x0021, g_vlan, s_vlan },
	{ 0xc7, 0x0031, g_class, s_class },
	{ 0xc7, 0x0041, g_mc_vlan, s_mc_vlan },
	{ 0xc7, 0x0042, g_mc_tag, s_mc_tag },
	{ 0xc7, 0x0043, g_mc_switch, s_mc_switch },
	{ 0xc7, 0x0044, g_mc_control, s_mc_control },
	{ 0xc7, 0x0045, g_mc_group_max, s_mc_group_max },
	{ 0xc7, 0x0046, g_fast_leave_ability, 0 },
	{ 0xc7, 0x0047, g_fast_leave, 0 },
	{ 0xc7, 0x006b, g_none, 0 },                    /* POTS status */
	{ 0xc7, 0x0081, g_alarm_admin, s_alarm_admin },
	{ 0xc7, 0x0082, g_alarm_threshold, s_alarm_threshold },
	{ 0xc7, 0x00a1, 0, s_tx_power },
	{ 0xc7, 0x00a4, g_aging, s_aging },
	{ 0xc7, 0x00b1, g_pm_status, s_pm_status },
	{ 0xc7, 0x00b2, g_no_resource, s_ok },          /* current counters */
	{ 0xc7, 0x00b3, g_no_resource, 0 },             /* history counters */
	{ 0xc9, 0x0001, 0, s_reset },
	{ 0xc9, 0x0002, 0, s_sleep },
	{ 0xc9, 0x0048, 0, s_fast_leave },
};

static const struct var *var_find(uint8_t branch, uint16_t leaf)
{
	unsigned i;

	for (i = 0; i < sizeof ctc_vars / sizeof ctc_vars[0]; i++)
		if (ctc_vars[i].branch == branch && ctc_vars[i].leaf == leaf)
			return &ctc_vars[i];
	return 0;
}

static int is_var_branch(uint8_t b)
{
	return b == CTC_BR_STD_ATTR || b == CTC_BR_STD_ACT || b == CTC_BR_EXT_ATTR ||
	       b == CTC_BR_EXT_ACT;
}

/* ---- containers --------------------------------------------------------- */

/* A value of n bytes: its width and the bytes, or in pieces of 128 (width
 * 0), each after the first under the descriptor again, the last one shorter
 * than 128. Left out whole when it does not fit. */
static void put_value(struct wr *w, uint8_t branch, uint16_t leaf, const uint8_t *v, uint32_t n)
{
	uint32_t chunks = n / 128 + 1, need = n + 4 * chunks, off = 0;

	if (n && n % 128 == 0)
		need -= 4;
	if (!wr_fits(w, need))
		return;
	for (;;) {
		uint32_t m = n - off >= 128 ? 128 : n - off;

		wr_b(w, branch);
		wr_16(w, leaf);
		wr_b(w, m == 128 ? 0 : (uint8_t)m);
		wr_bytes(w, v + off, m);
		off += m;
		if (m < 128 || off == n)
			break;
	}
}

static void put_code(struct wr *w, uint8_t branch, uint16_t leaf, uint8_t code)
{
	if (!wr_fits(w, 4))
		return;
	wr_b(w, branch);
	wr_16(w, leaf);
	wr_b(w, code);
}

static void put_result(struct wr *w, uint8_t branch, uint16_t leaf, const uint8_t *v, int r)
{
	if (r > 0)
		put_value(w, branch, leaf, v, (uint32_t)r);
	else if (R_IS_CODE(r))
		put_code(w, branch, leaf, (uint8_t)(-r));
}

/* ---- Get Request -------------------------------------------------------- */

static void get_walk(struct ctc *c, const uint8_t *d, uint32_t len, struct wr *w)
{
	struct ctc_inst cur = { 0 };
	uint8_t val[VAL_MAX];

	while (len >= 3) {
		uint8_t branch = d[0];
		uint16_t leaf = oam_get16(d + 1);
		const struct var *var;
		const uint8_t *param = 0;

		if (branch == OAM_BRANCH_END)
			break;
		d += 3;
		len -= 3;

		if (branch == CTC_BR_INST_OLD || branch == CTC_BR_INST_NEW) {
			uint32_t vlen = branch == CTC_BR_INST_OLD ? 1 : 4;

			if (len < 1 + vlen)
				break;
			if (branch == CTC_BR_INST_OLD)
				ctc_inst_old(&cur, leaf, d[1]);
			else
				ctc_inst_new(&cur, leaf, d + 1);
			d += 1 + vlen;
			len -= 1 + vlen;
			if (cur.valid && !ctc_inst_all_ports(&cur) && wr_fits(w, 4 + vlen))
				inst_echo(w, &cur, cur.port);
			continue;
		}
		if (!is_var_branch(branch))
			continue;       /* passed over, a descriptor at a time */

		c->cnt.get_vars++;
		/* The two alarm variables are asked with the alarm id behind
		 * the descriptor. */
		if (branch == CTC_BR_EXT_ATTR && (leaf == 0x0081 || leaf == 0x0082) &&
		    len >= 3 && d[0] == 2) {
			param = d + 1;
			d += 3;
			len -= 3;
		}
		var = var_find(branch, leaf);
		if (!var || !var->get) {
			c->cnt.get_unknown++;
			continue;
		}
		if (ctc_inst_all_ports(&cur)) {
			/* Every port in turn, each under its own instance. */
			struct ctc_inst one = cur;
			uint16_t port;

			for (port = 1; port <= CTC_UNI_PORTS; port++) {
				int r;

				one.port = port;
				r = var->get(c, &one, param, val);
				if (r == R_NONE)
					break;
				if (!wr_fits(w, 8))
					break;
				inst_echo(w, &cur, port);
				put_result(w, branch, leaf, val, r);
			}
			continue;
		}
		put_result(w, branch, leaf, val, var->get(c, &cur, param, val));
	}
}

/* ---- Set Request -------------------------------------------------------- */

/* An OLT that never authenticates: the third variable it sets says it
 * takes the ONU as it is. */
static void set_implies_auth(struct ctc *c)
{
	if (c->auth != CTC_AUTH_NONE)
		return;
	if (++c->sets_unauthed >= 3) {
		c->auth = CTC_AUTH_OK;
		note(c, "the OLT provisions without authenticating: taken as accepted");
	}
}

/* 1, or 0 when the whole reply is dropped. */
static int set_walk(struct ctc *c, const uint8_t *d, uint32_t len, struct wr *w,
		    uint32_t now_ms)
{
	struct ctc_inst cur = { 0 };
	static uint8_t val[SET_MAX];

	while (len >= 3) {
		uint8_t branch = d[0];
		uint16_t leaf = oam_get16(d + 1);
		const struct var *var;
		uint32_t width, n = 0;
		int too_long = 0, r;

		if (branch == OAM_BRANCH_END)
			break;
		d += 3;
		len -= 3;

		if (branch == CTC_BR_INST_OLD || branch == CTC_BR_INST_NEW) {
			uint32_t vlen = branch == CTC_BR_INST_OLD ? 1 : 4;

			if (len < 1 + vlen)
				break;
			if (branch == CTC_BR_INST_OLD)
				ctc_inst_old(&cur, leaf, d[1]);
			else
				ctc_inst_new(&cur, leaf, d + 1);
			if (cur.valid && wr_fits(w, 4 + vlen)) {
				wr_b(w, branch);
				wr_16(w, leaf);
				wr_b(w, (uint8_t)vlen);
				wr_bytes(w, d + 1, vlen);
			}
			d += 1 + vlen;
			len -= 1 + vlen;
			continue;
		}

		/* Two actions carry no width and no value. */
		if ((branch == CTC_BR_EXT_ACT && leaf == 0x0001) ||
		    (branch == CTC_BR_STD_ACT && leaf == 0x000b)) {
			width = 0;
		} else {
			if (len < 1)
				break;
			width = d[0];
			d++;
			len--;
			if (width == 0)
				width = len < 128 ? len : 128;
		}
		if (len < width)
			break;
		if (!is_var_branch(branch)) {
			d += width;
			len -= width;
			continue;
		}

		c->cnt.set_vars++;
		set_implies_auth(c);
		/* The value: here, or in pieces of 128 under the descriptor
		 * repeated, until a piece is shorter. */
		for (;;) {
			if (n + width <= sizeof val)
				copy(val + n, d, width);
			else
				too_long = 1;
			n += width;
			d += width;
			len -= width;
			if (width < 128 || len < 4 || d[0] != branch || oam_get16(d + 1) != leaf)
				break;
			width = d[3];
			if (width == 0)
				width = len - 4 < 128 ? len - 4 : 128;
			if (len - 4 < width)
				break;
			d += 4;
			len -= 4;
		}

		var = var_find(branch, leaf);
		if (!var || !var->set) {
			/* As the stock firmware does: what it does not know,
			 * it says it has set. */
			c->cnt.set_unknown++;
			put_code(w, branch, leaf, CTC_SET_OK);
			continue;
		}
		if (too_long) {
			put_code(w, branch, leaf, CTC_SET_BAD_PARAM);
			continue;
		}
		r = var->set(c, &cur, val, n);
		if (r == R_ABORT)
			return 0;
		if (r > 0)
			put_code(w, branch, leaf, (uint8_t)r);
		if (c->reboot_pending == 2) {
			c->reboot_pending = 1;
			c->reboot_at_ms = now_ms;
		}
	}
	return 1;
}

/* ---- authentication ------------------------------------------------------ */

/* code[1] length[2] data. A request for LOID and password is answered with
 * both, each at the end of its field behind NUL bytes; a request for any
 * other kind is answered with which kind this end has. */
static void auth(struct ctc *c, const uint8_t *d, uint32_t len, struct wr *w)
{
	const char *loid = c->cfg->loid, *pw = c->cfg->passwd;
	uint32_t dlen;

	if (len < 3)
		return;
	dlen = oam_get16(d + 1);
	if (dlen > len - 3)
		return;
	switch (d[0]) {
	case 0x01:
		if (dlen < 1)
			return;
		c->auth = CTC_AUTH_WAITING;
		if (d[3] != 0x01) {
			if (!wr_fits(w, 5))
				return;
			wr_b(w, 0x02);
			wr_16(w, 2);
			wr_b(w, 0x02);
			wr_b(w, 0x01);
			return;
		}
		/* A store with neither set answers what a stock stick does. */
		if (!loid[0] && !pw[0]) {
			loid = "user";
			pw = "password";
		}
		if (!wr_fits(w, 4 + CTC_LOID_MAX + CTC_PASSWD_MAX))
			return;
		wr_b(w, 0x02);
		wr_16(w, 1 + CTC_LOID_MAX + CTC_PASSWD_MAX);
		wr_b(w, 0x01);
		c_field(w->out + w->n, loid, CTC_LOID_MAX, 1);
		w->n += CTC_LOID_MAX;
		c_field(w->out + w->n, pw, CTC_PASSWD_MAX, 1);
		w->n += CTC_PASSWD_MAX;
		return;
	case 0x03:
		if (c->auth != CTC_AUTH_OK)
			note(c, "authenticated by the OLT");
		c->auth = CTC_AUTH_OK;
		return;
	case 0x04:
		if (c->auth != CTC_AUTH_FAILED)
			note(c, "the OLT refused the LOID or the password");
		c->auth = CTC_AUTH_FAILED;
		c->auth_fail_type = dlen ? d[3] : 0;
		return;
	}
}

/* ---- software download ----------------------------------------------------- */

/* data type[1] length[2] TID[2] opcode[2], length counted from the data
 * type. The image is received block by block as the OLT sends it and its
 * length checked at the end; no byte of it is kept, nothing is written to
 * flash, and "activate" and "commit" are answered as done with nothing
 * done: the stick runs what its owner put on it. With swdl_reject the OLT
 * is told so from the first request. */
#define SWDL_BLOCK      1400u

static void swdl_hdr(struct wr *w, uint8_t type, uint16_t len, const uint8_t *tid, uint16_t op)
{
	wr_b(w, type);
	wr_16(w, len);
	wr_bytes(w, tid, 2);
	wr_16(w, op);
}

static void swdl_ack(struct wr *w, const uint8_t *tid, uint16_t block)
{
	swdl_hdr(w, 0x01, 9, tid, 0x0004);
	wr_16(w, block);
}

static void swdl_error(struct wr *w, const uint8_t *tid, uint16_t code)
{
	swdl_hdr(w, 0x01, 10, tid, 0x0005);
	wr_16(w, code);
	wr_b(w, 0);
}

static void swdl(struct ctc *c, const uint8_t *d, uint32_t len, struct wr *w)
{
	const uint8_t *tid;
	uint32_t dlen;
	uint16_t op;

	if (len < 7 || !wr_fits(w, 16))
		return;
	dlen = oam_get16(d + 1);
	tid = d + 3;
	op = oam_get16(d + 5);
	if (dlen < 7 || dlen > len)
		return;

	if (d[0] == 0x01 && op == 0x0002) {             /* write request */
		if (c->cfg->swdl_reject) {
			note(c, "software download from the OLT refused");
			swdl_error(w, tid, 2);
			return;
		}
		c->swdl_state = 1;
		c->swdl_block = 0;
		c->swdl_got = 0;
		note(c, "software download from the OLT: receiving, nothing will be kept");
		swdl_ack(w, tid, 0);
	} else if (d[0] == 0x01 && op == 0x0003) {      /* a block */
		uint16_t block;
		uint32_t n;

		if (dlen < 9)
			return;
		block = oam_get16(d + 7);
		n = dlen - 9;
		if (c->swdl_state != 1 && c->swdl_state != 2) {
			swdl_error(w, tid, 4);
		} else if (block <= c->swdl_block) {
			swdl_ack(w, tid, block);        /* seen: acknowledged again */
		} else if (block != c->swdl_block + 1 || n > SWDL_BLOCK) {
			c->swdl_state = 0;
			swdl_error(w, tid, 4);
		} else {
			c->swdl_block = block;
			c->swdl_got += n;
			c->cnt.swdl_bytes += n;
			c->swdl_state = n == SWDL_BLOCK ? 2 : 4;
			swdl_ack(w, tid, block);
		}
	} else if (d[0] == 0x02 && op == 0x0006) {      /* end of the download */
		uint8_t rps;

		if (dlen < 11)
			return;
		if (c->swdl_state == 2)
			c->swdl_state = 4;
		if (c->swdl_state == 4) {
			if (oam_get32(d + 7) != c->swdl_got) {
				rps = 2;                /* the length does not match */
				c->swdl_state = 0;
			} else {
				rps = 0;
				c->swdl_state = 0x10;
				c->cnt.swdl_images++;
				note(c, "software download from the OLT: complete, discarded");
			}
		} else if (c->swdl_state == 0x10) {
			rps = 0;
		} else {
			return;
		}
		swdl_hdr(w, 0x02, 8, tid, 0x0007);
		wr_b(w, rps);
	} else if ((d[0] == 0x03 && op == 0x0008) || (d[0] == 0x04 && op == 0x000a)) {
		uint8_t ackv = 0;                       /* activate, commit */

		if (dlen < 8)
			return;
		if (d[7] != 0)
			ackv = 1;
		else if (c->cfg->swdl_reject)
			ackv = 2;
		else
			note(c, d[0] == 0x03 ? "the OLT activated its image: acknowledged, nothing done" :
			     "the OLT committed its image: acknowledged, nothing done");
		swdl_hdr(w, d[0], 8, tid, (uint16_t)(op + 1));
		wr_b(w, ackv);
	}
}

/* ---- churning ------------------------------------------------------------- */

/* code[1] key index in use[1]. Only a request for a new key is answered:
 * three random bytes for the other index, given to the MAC and sent to the
 * OLT. A request repeated for the same index gets the same key again. */
static void churning(struct ctc *c, const uint8_t *d, uint32_t len, struct wr *w)
{
	uint8_t in_use, next;

	if (len < 2 || (d[0] & 3) != 0 || !wr_fits(w, 5))
		return;
	in_use = d[1] & 1;
	if (c->churn_any && in_use != c->churn_idx)
		churn_draw(c);
	c->churn_any = 1;
	c->churn_idx = in_use;
	next = in_use ^ 1;
	if (!c->env || !c->env->churn_key ||
	    c->env->churn_key(c->env->ctx, c->idx, next, c->churn_key) < 0)
		c->cnt.hw_errors++;
	wr_b(w, 0x01);
	wr_b(w, next);
	wr_bytes(w, c->churn_key, 3);
}

/* ---- DBA thresholds ---------------------------------------------------------- */

/* The queue sets and their report thresholds: N sets announced, N-1 held,
 * each a bitmap of the queues that report and a threshold for each. Kept
 * and echoed; the MAC reports by its own defaults, as it does under the
 * stock firmware. */
static void dba_put_sets(const struct ctc *c, struct wr *w)
{
	unsigned s, q;

	for (s = 0; s + 1 < c->dba_n; s++) {
		wr_b(w, c->dba[s].bitmap);
		for (q = 0; q < 8; q++)
			if (c->dba[s].bitmap & (1u << q))
				wr_16(w, c->dba[s].th[q]);
	}
}

static void dba(struct ctc *c, const uint8_t *d, uint32_t len, struct wr *w)
{
	unsigned s, q;
	uint32_t off = 2;

	if (len < 1 || !wr_fits(w, 3 + CTC_DBA_SETS * 17))
		return;
	if ((d[0] & 3) == 0) {
		wr_b(w, 0x01);
		wr_b(w, c->dba_n);
		dba_put_sets(c, w);
		return;
	}
	if ((d[0] & 3) != 2 || len < 2 || d[1] < 2 || d[1] > CTC_DBA_SETS + 1)
		return;
	for (s = 0; s + 1 < d[1]; s++) {
		uint8_t bitmap;
		uint16_t th[8] = { 0 };

		if (off >= len)
			return;
		bitmap = d[off++];
		for (q = 0; q < 8; q++) {
			if (!(bitmap & (1u << q)))
				continue;
			if (off + 2 > len)
				return;
			th[q] = oam_get16(d + off);
			off += 2;
		}
		c->dba[s].bitmap = bitmap;
		for (q = 0; q < 8; q++)
			c->dba[s].th[q] = th[q];
	}
	c->dba_n = d[1];
	wr_b(w, 0x03);
	wr_b(w, 0x01);
	wr_b(w, c->dba_n);
	dba_put_sets(c, w);
}

/* ---- alarm settings by event OAMPDU ------------------------------------------ */

/* subtype[1] count[2], then per entry object type[2], instance[4], alarm
 * id[2] and, for a set, what to set. 1 asks and 2 sets whether an alarm is
 * on (answered with 3), 4 asks and 5 sets its thresholds (answered with 6). */
static void event(struct ctc *c, const uint8_t *d, uint32_t len, struct wr *w)
{
	uint32_t count, i, in_len, out_len, off = 3, at;
	uint8_t sub;

	if (len < 3)
		return;
	sub = d[0];
	count = oam_get16(d + 1);
	if (count > 64)
		count = 64;
	switch (sub) {
	case 0x01:
		in_len = 8;
		out_len = 12;
		break;
	case 0x02:
		in_len = 12;
		out_len = 12;
		break;
	case 0x04:
		in_len = 8;
		out_len = 16;
		break;
	case 0x05:
		in_len = 16;
		out_len = 16;
		break;
	default:
		return;
	}
	if (!wr_fits(w, 3))
		return;
	wr_b(w, sub <= 0x02 ? 0x03 : 0x06);
	at = w->n;
	wr_16(w, 0);
	for (i = 0; i < count && off + in_len <= len && wr_fits(w, out_len); i++, off += in_len) {
		const uint8_t *e = d + off;
		int slot = alarm_slot(oam_get16(e + 6));

		if (slot >= 0 && sub == 0x02 && oam_get32(e + 8) <= 1)
			alarm_enable(c, slot, (int)oam_get32(e + 8));
		if (slot >= 0 && sub == 0x05) {
			c->alarm_raise[slot] = oam_get32(e + 8);
			c->alarm_clear[slot] = oam_get32(e + 12);
		}
		wr_bytes(w, e, 8);
		if (sub <= 0x02) {
			wr_32(w, slot >= 0 ? (uint32_t)alarm_enabled(c, slot) : 0);
		} else {
			wr_32(w, slot >= 0 ? c->alarm_raise[slot] : 0);
			wr_32(w, slot >= 0 ? c->alarm_clear[slot] : 0);
		}
	}
	oam_put16(w->out + at, (uint16_t)i);
}

/* ---- the Organization Specific OAMPDU ----------------------------------------- */

/* data: OUI[3] opcode[1] body. The answer starts with the OUI as it came
 * and the opcode of the answer; a request that gets no body gets no answer
 * at all. */
uint32_t ctc_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		 uint8_t *out, uint32_t room, uint32_t now_ms)
{
	struct ctc *c = priv;
	struct wr w;
	const uint8_t *body;
	uint32_t blen;
	uint8_t reply;

	(void)l;
	if (len < 4 || room < 4)
		return 0;
	body = data + 4;
	blen = len - 4;
	w.out = out;
	w.n = 4;
	w.room = room;

	switch (data[3]) {
	case CTC_OP_GET_REQ:
		c->cnt.get_req++;
		reply = CTC_OP_GET_RESP;
		get_walk(c, body, blen, &w);
		break;
	case CTC_OP_SET_REQ:
		c->cnt.set_req++;
		reply = CTC_OP_SET_RESP;
		if (!set_walk(c, body, blen, &w, now_ms))
			return 0;
		break;
	case CTC_OP_AUTH:
		c->cnt.auth++;
		reply = CTC_OP_AUTH;
		auth(c, body, blen, &w);
		break;
	case CTC_OP_SWDL:
		c->cnt.swdl++;
		reply = CTC_OP_SWDL;
		swdl(c, body, blen, &w);
		break;
	case CTC_OP_CHURNING:
		c->cnt.churning++;
		reply = CTC_OP_CHURNING;
		churning(c, body, blen, &w);
		break;
	case CTC_OP_DBA:
		c->cnt.dba++;
		reply = CTC_OP_DBA;
		dba(c, body, blen, &w);
		break;
	case CTC_OP_EVENT:
		c->cnt.event++;
		reply = CTC_OP_EVENT;
		event(c, body, blen, &w);
		break;
	case CTC_OP_GET_RESP:
	case CTC_OP_SET_RESP:
		return 0;
	default:
		c->cnt.unknown_op++;
		return 0;
	}
	if (w.n == 4)
		return 0;
	copy(out, data, 3);
	out[3] = reply;
	/* The end of a get or a set answer, when there is room for it. */
	if ((reply == CTC_OP_GET_RESP || reply == CTC_OP_SET_RESP) && wr_fits(&w, 1))
		wr_b(&w, OAM_BRANCH_END);
	return w.n;
}

void ctc_org(struct oam_org *o, struct ctc *c)
{
	o->oui[0] = c->cfg->oui[0];
	o->oui[1] = c->cfg->oui[1];
	o->oui[2] = c->cfg->oui[2];
	o->name = "ctc";
	o->priv = c;
	o->info = ctc_info;
	o->pdu = ctc_pdu;
	o->reset = ctc_reset;
	o->tick = ctc_tick;
}

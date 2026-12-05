/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* oamd: the OAM of an EPON ONU.
 *
 * On an EPON line the OLT manages the ONU through OAM frames, as it does
 * through OMCI on a GPON one. The kernel (odi_epon.c) brings the EPON MAC
 * up, hands the OAM frames of the PON port to this daemon and says what
 * happens to the line; this daemon keeps the logical link registered,
 * answers the OLT (link.h) and takes what it provisions through the
 * organisation extensions of oui/, each a file of its own there: the CTC
 * extended OAM (oui/ctc.h), and, for an OLT that speaks them, the TK and
 * KT OAM (oui/tk.h, oui/kt.h: answered the way the ONT of a KT line
 * answers them) and four smaller ones.
 *
 * One logical link, LLID table entry 0, with the MAC address in
 * EPON_MAC_ADDR: a key of this image and not ELAN_MAC_ADDR, which the
 * stock firmware registers with, so that a line bound to another address
 * does not cost the stick the identity it was made with (pon-mode.sh has
 * the whole reason). Without the key there is no EPON boot at all.
 *
 *     oamd            run
 *     oamd -f         run, taking the OAM frames from another oamd
 *     oamd -t         run, logging every OAMPDU that is not a plain
 *                     Information exchange, both ways (the service script
 *                     passes it while /etc/config/oamd.trace exists)
 *     oamd -s         print the status the running daemon last wrote
 *
 * Its lines go to standard output, which the service script sends to the
 * services log; its state goes to /var/run/oamd.status whenever it changes.
 */
#include "sys.h"
#include "io.h"
#include "oui/tk.h"
#include "oui/kt.h"
#include "cfg.h"
#include "oui/ctc.h"
#include "drv.h"
#include "oui/gcom.h"
#include "oui/cortina.h"
#include "oui/pmc.h"
#include "oui/dasan.h"
#include "link.h"
#include "status.h"

#define OAMD_RECV_TIMEOUT_US    50000u          /* the pace of the loop */
#define OAMD_POLL_MS            1000u           /* the line asked of the kernel */
#define OAMD_STATUS_MS          5000u           /* the status file at least this often */
#define OAMD_STATUS_PATH        "/var/run/oamd.status"
#define OAMD_STATUS_TMP         "/var/run/oamd.status.tmp"
#define OAMD_VERSION_PATH       "/etc/version"
#define OAMD_LINK               0u              /* the LLID table entry */

static struct oam_link link;
static struct oam_org org;
static struct ctc ctc;
static struct tk tkx;            /* TK and KT OAM, as the ONT of a KT line answers them */
static struct kt ktx;
static struct oam_org org_tk, org_kt;
static struct gcom gcom;
static struct cortina cortina;
static struct oam_org org_gcom, org_cortina;
static struct pmc pmc;           /* the two others an ONT of a KT line answers */
static struct dasan dasan;
static struct oam_org org_pmc, org_dasan;
static int trace;                       /* -t */
static struct ctc_cfg ctc_cfg;
static uint8_t mac[6];
static int silent_mode = 1;
static int active = -1;                 /* the kernel side, as last asked */
static int status_dirty = 1;
static uint32_t now;

/* ---- time --------------------------------------------------------------- */

static uint32_t now_ms(void)
{
	long sec = 0, nsec = 0;

	if (sys_clock_gettime(CLOCK_MONOTONIC, &sec, &nsec) != 0)
		return now;
	return (uint32_t)sec * 1000u + (uint32_t)(nsec / 1000000);
}

/* The seconds since the boot, for the one attribute that tells an OLT how
 * long the ONU has been up. (now_ms() starts over after 49 days.) */
static uint32_t env_uptime(void *ctx)
{
	long sec = 0, nsec = 0;

	(void)ctx;
	if (sys_clock_gettime(CLOCK_MONOTONIC, &sec, &nsec) != 0)
		return now / 1000u;
	return (uint32_t)sec;
}

static void say(const char *what)
{
	out("oamd: ");
	out(what);
	out("\n");
	out_flush();
	status_dirty = 1;
}

/* ---- what a line this end does not fully speak leaves behind ------------- */

/* A line of the kind an OLT can cause as often as it likes: at most
 * OAMD_REPORT_MAX of them a minute, and one that says how many were left
 * out. With -t, which is asked for and temporary, ten times as many: a
 * provisioning burst is a few hundred OAMPDUs, and the trace is for
 * seeing all of it. The counters in the status file are not limited. */
#define OAMD_REPORT_MAX         40u
#define OAMD_TRACE_MAX          400u
#define OAMD_REPORT_WINDOW_MS   60000u

static uint32_t report_start, report_used, report_held;

static void report(const char *what)
{
	if (now - report_start >= OAMD_REPORT_WINDOW_MS) {
		if (report_held) {
			out_fmt("oamd: %u more such lines left out in the last minute\n",
				(unsigned)report_held);
			out_flush();
		}
		report_start = now;
		report_used = 0;
		report_held = 0;
	}
	if (report_used >= (trace ? OAMD_TRACE_MAX : OAMD_REPORT_MAX)) {
		report_held++;
		status_dirty = 1;
		return;
	}
	report_used++;
	say(what);
}

/* What a TK or KT OLT asked to be set (oui/util.h): a line the first time and
 * when a value changes, so a link that is provisioned says some sixty of
 * them in its first seconds and then none. A budget of their own, so that
 * they neither crowd the other lines out nor are lost to them. */
#define OAMD_OLT_SET_MAX        160u

static uint32_t olt_set_start, olt_set_used, olt_set_held;

static void env_olt_set(void *ctx, const char *line)
{
	(void)ctx;
	if (now - olt_set_start >= OAMD_REPORT_WINDOW_MS) {
		if (olt_set_held) {
			out_fmt("oamd: %u more settings of the OLT left out in the last minute (oamd -s has them all)\n",
				(unsigned)olt_set_held);
			out_flush();
		}
		olt_set_start = now;
		olt_set_used = 0;
		olt_set_held = 0;
	}
	if (olt_set_used >= OAMD_OLT_SET_MAX) {
		olt_set_held++;
		status_dirty = 1;
		return;
	}
	olt_set_used++;
	say(line);
}

/* What the OLT asked and got no answer to: a TK or KT request this image
 * has no answer for, or an organisation it has no extension for. This is
 * what to send in from a line that does not come up. */
static void report_unanswered(void)
{
	char line[3 * UTIL_KEEP + 64];

	if (util_unanswered_line(&tkx.u, line, sizeof line))
		report(line);
	if (util_unanswered_line(&ktx.u, line, sizeof line))
		report(line);
	if (link.unknown_fresh) {
		struct txt x = { line, 0, sizeof line };

		link.unknown_fresh = 0;
		line[0] = 0;
		x_s(&x, link.unknown_kind == 2 ? "an Information TLV of organisation " :
						 "an OAMPDU of organisation ");
		x_bytes(&x, link.unknown_oui, 3, ':');
		x_s(&x, ", which this image has no answers for");
		report(line);
	}
}

/* -t: one line an OAMPDU, either way, with its flags and the first 64
 * bytes of what follows its code. The Information OAMPDU is the keep-alive
 * of the link, one a second each way for as long as it is up, so a plain
 * one (no organisation TLV) is logged only when it differs from the last
 * one that went the same way: the handshake of discovery is all there, and
 * the keep-alive behind it is not. */
static void trace_frame(const char *dir, const uint8_t *frame, uint32_t len)
{
	static uint8_t last[2][2 + 64];
	static uint8_t last_len[2];
	char line[3 * 64 + 64];
	struct txt x = { line, 0, sizeof line };
	struct oam_pdu p;
	uint8_t fl[2];

	if (!trace || oam_parse(frame, len, &p))
		return;
	fl[0] = (uint8_t)(p.flags >> 8);
	fl[1] = (uint8_t)p.flags;
	if (p.code == OAM_CODE_INFO) {
		uint8_t *was = last[dir[0] == 't'], *was_len = &last_len[dir[0] == 't'];
		const uint8_t *body;
		uint32_t off = 0, blen, keep = p.len < 64 ? p.len : 64, i;
		uint8_t type;
		int org = 0, same;

		while (oam_tlv_next(p.data, p.len, &off, &type, &body, &blen) == 1)
			org |= type == OAM_TLV_ORG;
		same = *was_len == keep + 2 && was[0] == fl[0] && was[1] == fl[1];
		for (i = 0; same && i < keep; i++)
			same = was[2 + i] == p.data[i];
		if (!org && same)
			return;
		was[0] = fl[0];
		was[1] = fl[1];
		for (i = 0; i < keep; i++)
			was[2 + i] = p.data[i];
		*was_len = (uint8_t)(keep + 2);
	}
	line[0] = 0;
	x_s(&x, dir);
	x_s(&x, " code ");
	x_h(&x, p.code, 2);
	x_s(&x, " flags ");
	x_bytes(&x, fl, 2, 0);
	x_s(&x, ": ");
	x_bytes(&x, p.data, p.len < 64 ? p.len : 64, ' ');
	report(line);
}

/* ---- the hardware, for link.h ------------------------------------------- */

static int hw_send(void *ctx, unsigned idx, const uint8_t *frame, uint32_t len)
{
	(void)ctx;
	trace_frame("tx", frame, len);
	return drv_send_oam(idx, frame, len);
}

static int hw_reg_start(void *ctx, unsigned idx, const uint8_t m[6])
{
	(void)ctx;
	status_dirty = 1;
	return drv_register(idx, m);
}

static int hw_reg_drop(void *ctx, unsigned idx)
{
	(void)ctx;
	status_dirty = 1;
	return drv_llid_drop(idx);
}

static int hw_loopback(void *ctx, unsigned idx, int on)
{
	(void)ctx;
	say(on ? "the OLT started a loopback test" : "the loopback test is over");
	return drv_oam(idx, on ? ODI_EPON_OAM_LOOPBACK_ON : ODI_EPON_OAM_LOOPBACK_OFF);
}

/* OAM discovery completed: the port forwards, and the frame the MAC is to
 * send should the power fail is handed down (the kernel keeps it only when
 * told to, EPON_DYING_GASP). */
static int hw_oam_up(void *ctx, unsigned idx, int up)
{
	uint8_t gasp[OAM_MIN_FRAME];
	int rc;

	(void)ctx;
	say(up ? "OAM discovery complete: the OLT manages this ONU" : "the OAM link is down");
	rc = drv_oam(idx, up ? ODI_EPON_OAM_UP : ODI_EPON_OAM_DOWN);
	if (up && rc == 0)
		(void)drv_send_dying_gasp(idx, gasp, oam_link_dying_gasp(&link, gasp));
	return rc;
}

static const struct oam_hw hw_ops = {
	.send = hw_send,
	.reg_start = hw_reg_start,
	.reg_drop = hw_reg_drop,
	.loopback = hw_loopback,
	.oam_up = hw_oam_up,
};

/* ---- the rest of the system, for ctc.h ----------------------------------- */

static int env_fec_get(void *ctx, unsigned idx)
{
	int us, ds;

	(void)ctx;
	(void)idx;
	return drv_fec_get(&us, &ds) ? -1 : us;
}

static int env_fec_set(void *ctx, unsigned idx, int on)
{
	(void)ctx;
	(void)idx;
	return drv_fec_us_set(on);
}

static int env_churn_key(void *ctx, unsigned idx, unsigned key_idx, const uint8_t key[3])
{
	(void)ctx;
	return drv_churn_key(idx, key_idx, key);
}

static int env_tx_power(void *ctx, uint32_t seconds)
{
	(void)ctx;
	return drv_tx_power(seconds);
}

static int env_optics(void *ctx, uint8_t v[10])
{
	(void)ctx;
	return drv_optics(v);
}

/* EPON_DATA_HOLD=1: user frames go upstream only between the "enable
 * traffic" of a TK OLT and its "disable traffic", or the end of the link.
 * The boot closed the flows already (the epondata step); this opens and
 * closes them. */
static void env_traffic(void *ctx, int on)
{
	(void)ctx;
	if (on)
		say("the OLT enabled user traffic: upstream data flows open");
	(void)drv_oam(OAMD_LINK, on ? ODI_EPON_OAM_DATA_OPEN : ODI_EPON_OAM_DATA_HOLD);
}

/* The counters of a port for the statistics a TK or KT OLT reads: the PON
 * port or the user port of the switch, read and never written. The
 * numbers are the counter numbers of the switch (docs/SWITCH.md). */
#define SW_PORT_UNI     0u
#define SW_PORT_PON     2u

static int env_stats(void *ctx, int pon, struct port_stats *s)
{
	static const uint8_t idx[] = {
		5, 7, 8, 9, 14, 45, 46, 47, 48, 49, 50, 51, 18, 21, 22,
		0, 1, 2, 3, 13, 60, 61, 62, 63, 64, 65, 66, 35, 57, 59,
	};
	uint64_t v[sizeof idx];
	unsigned i;

	(void)ctx;
	if (drv_counters(pon ? SW_PORT_PON : SW_PORT_UNI, idx, sizeof idx, v))
		return -1;
	s->tx_octets = v[0];
	s->tx_uc = v[1];
	s->tx_mc = v[2];
	s->tx_bc = v[3];
	s->tx_pause = v[4];
	for (i = 0; i < 7; i++) {
		s->tx_size[i] = v[5 + i];
		s->rx_size[i] = v[20 + i];
	}
	s->tx_coll_single = v[12];
	s->tx_coll_late = v[13];
	s->tx_coll_excess = v[14];
	s->rx_octets = v[15];
	s->rx_uc = v[16];
	s->rx_mc = v[17];
	s->rx_bc = v[18];
	s->rx_pause = v[19];
	s->rx_fcs = v[27];
	s->rx_undersize = v[28];
	s->rx_oversize = v[29];
	return 0;
}

static int env_uni_link(void *ctx)
{
	struct odi_epon_status s;

	(void)ctx;
	return drv_status(&s) ? -1 : (int)s.uni_link;
}

/* The LLID the link is registered under, 0 while it is not. */
static int env_llid(void *ctx)
{
	struct odi_epon_llid_arg e = { 0 };

	(void)ctx;
	if (drv_llid_get(OAMD_LINK, &e) || !e.valid)
		return 0;
	return (int)(e.llid & 0xffffu);
}


/* Key material: from the kernel, never from a clock. */
static uint32_t env_random(void *ctx)
{
	static uint32_t fallback = 0x2545f491u;
	uint8_t b[4];
	long fd = sys_open("/dev/urandom", O_RDONLY);

	(void)ctx;
	if (fd >= 0) {
		long n = sys_read((int)fd, b, sizeof b);

		sys_close((int)fd);
		if (n == (long)sizeof b)
			return oam_get32(b);
	}
	fallback ^= fallback << 13;
	fallback ^= fallback >> 17;
	fallback ^= fallback << 5;
	return fallback ^ now_ms();
}

/* SIGTERM to init is what the reboot command sends: the shutdown entries
 * of the inittab run as for any reboot. */
static void env_reboot(void *ctx)
{
	(void)ctx;
	out_flush();
	sys_kill(1, 15);
}

static void env_note(void *ctx, const char *what)
{
	(void)ctx;
	say(what);
}

static const struct ctc_env env_ops = {
	.fec_get = env_fec_get,
	.fec_set = env_fec_set,
	.churn_key = env_churn_key,
	.tx_power = env_tx_power,
	.optics = env_optics,
	.uni_link = env_uni_link,
	.random = env_random,
	.reboot = env_reboot,
	.note = env_note,
};

/* ---- the config store ---------------------------------------------------- */

static void cfg_str(const char *key, char *dst, int max, const char *fallback)
{
	char v[64];
	int i = 0;
	const char *src = fallback;

	if (cfg_get(key, v, sizeof v) > 0)
		src = v;
	while (src[i] && i < max - 1) {
		dst[i] = src[i];
		i++;
	}
	dst[i] = 0;
}

static int cfg_num(const char *key, int fallback)
{
	char v[16];
	int n = 0, i;

	if (cfg_get(key, v, sizeof v) <= 0)
		return fallback;
	for (i = 0; v[i]; i++) {
		if (v[i] < '0' || v[i] > '9' || i > 6)
			return fallback;
		n = n * 10 + (v[i] - '0');
	}
	return n;
}

/* The first word of /etc/version: the release this image is. */
static void image_version(char *dst, int max)
{
	char buf[64];
	long fd = sys_open(OAMD_VERSION_PATH, O_RDONLY), n = 0;
	int i = 0;

	if (fd >= 0) {
		n = sys_read((int)fd, buf, sizeof buf - 1);
		sys_close((int)fd);
	}
	if (n < 0)
		n = 0;
	while (i < n && i < max - 1 && buf[i] > ' ' && buf[i] < 0x7f) {
		dst[i] = buf[i];
		i++;
	}
	dst[i] = 0;
	if (!i)
		str_copy(dst, "unknown", max);
}

/* What the store says about how this ONU names itself outside CTC. */
static struct {
	uint8_t oui_set, vendor_set, tk_fw_set, tk_name_set, config_set;
	uint8_t config;
	uint8_t oui[3];
	uint8_t vendor[4];
	uint8_t tk_fw[2];
	char tk_name[TK_NAME_MAX + 1];
} id;

/* 0, or -1 when the store holds no usable address for the link. */
static int config_load(void)
{
	static const uint8_t ctc_oui[3] = { 0x11, 0x11, 0x11 };
	char v[64], ver[32];
	int i;

	if (cfg_get("EPON_MAC_ADDR", v, sizeof v) <= 0 || cfg_hex_bytes(v, mac, 6) ||
	    (mac[0] & 1) || !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]))
		return -1;

	for (i = 0; i < 3; i++)
		ctc_cfg.oui[i] = ctc_oui[i];
	if (cfg_get("OUI", v, sizeof v) > 0)
		(void)cfg_hex_bytes(v, ctc_cfg.oui, 3);        /* kept on a bad value */
	cfg_str("PON_VENDOR_ID", ctc_cfg.vendor_id, sizeof ctc_cfg.vendor_id, "RTKG");
	cfg_str("EPON_ONU_MODEL", ctc_cfg.model, sizeof ctc_cfg.model, "RTKG");
	cfg_str("HW_HWVER", ctc_cfg.hw_ver, sizeof ctc_cfg.hw_ver, "RTL960x");
	cfg_str("EPON_EXTONU_MODEL", ctc_cfg.ext_model, sizeof ctc_cfg.ext_model, "RTKG");
	cfg_str("LOID", ctc_cfg.loid, sizeof ctc_cfg.loid, "");
	cfg_str("LOID_PASSWD", ctc_cfg.passwd, sizeof ctc_cfg.passwd, "");

	/* What the Information TLV of OAM discovery and the TK information
	 * answer say this ONU is, where the store says otherwise than the
	 * stock firmware would (docs/EPON.md). A value that does not parse is
	 * no value. HW_VENDOR_SPECINFO is the stock key for the vendor field;
	 * a store that never had it cannot be given it with flash set, hence
	 * the key of our own before it. */
	id.oui_set = cfg_get("EPON_OAM_OUI", v, sizeof v) > 0 && !cfg_hex_bytes(v, id.oui, 3);
	id.config_set = cfg_get("EPON_OAM_CONFIG", v, sizeof v) > 0 &&
			!cfg_hex_bytes(v, &id.config, 1);
	id.vendor_set = (cfg_get("EPON_OAM_VENDOR_INFO", v, sizeof v) > 0 &&
			 !cfg_hex_bytes(v, id.vendor, 4)) ||
			(cfg_get("HW_VENDOR_SPECINFO", v, sizeof v) > 0 &&
			 !cfg_hex_bytes(v, id.vendor, 4));
	id.tk_fw_set = cfg_get("EPON_TK_FW_VER", v, sizeof v) > 0 && !cfg_hex_bytes(v, id.tk_fw, 2);
	id.tk_name_set = cfg_get("EPON_TK_NAME", v, sizeof v) > 0;
	if (id.tk_name_set)
		str_copy(id.tk_name, v, sizeof id.tk_name);

	image_version(ver, sizeof ver);
	str_copy(ctc_cfg.sw_ver, ver, sizeof ctc_cfg.sw_ver);
	str_copy(ctc_cfg.fw_ver, "odi-oss ", sizeof ctc_cfg.fw_ver);
	str_copy(ctc_cfg.fw_ver + 8, ver, (int)sizeof ctc_cfg.fw_ver - 8);

	i = cfg_num("EPON_ACCEPT_REBOOT", 0);
	ctc_cfg.accept_reboot = (i == 1 || i == 2) ? (uint8_t)i : 0;
	ctc_cfg.swdl_reject = cfg_get("OLT_SW_DOWNLOAD", v, sizeof v) > 0 && str_eq(v, "reject");
	silent_mode = cfg_num("EPON_SILENT_MODE", 1) != 0;
	return 0;
}

/* ---- the status file ------------------------------------------------------ */

static char st_buf[24576];

static const char *state_name(void)
{
	if (active != 1)
		return "inactive";
	if (link.los)
		return "no-signal";
	if (oam_disc_done(&link.disc))
		return "up";
	if (link.silent)
		return "refused";
	if (link.disc.state == OAM_DISC_PASSIVE_WAIT)
		return "registering";
	return "discovery";
}

static void status_write(void)
{
	static struct status_in in;
	struct odi_epon_llid_arg e = { 0 };
	struct odi_epon_status st = { 0 };
	unsigned st_n;
	long fd;

	in.state = state_name();
	in.mac = mac;
	in.link = &link;
	in.ctc = &ctc;
	in.tk = &tkx;
	in.kt = &ktx;
	in.pmc = &pmc;
	in.dasan = &dasan;
	in.gcom = &gcom;
	in.cortina = &cortina;
	in.line_known = active == 1 && drv_status(&st) == 0;
	if (in.line_known) {
		in.signal = !st.los;
		in.laser = st.laser;
		in.host_link = st.uni_link;
	}
	in.llid_known = active == 1 && drv_llid_get(OAMD_LINK, &e) == 0;
	if (in.llid_known) {
		in.registered = e.valid;
		in.llid = e.llid;
	}
	st_n = status_text(&in, st_buf, sizeof st_buf);

	fd = sys_create(OAMD_STATUS_TMP, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return;
	if (sys_write((int)fd, st_buf, st_n) != (long)st_n) {
		sys_close((int)fd);
		sys_unlink(OAMD_STATUS_TMP);
		return;
	}
	sys_close((int)fd);
	if (sys_rename(OAMD_STATUS_TMP, OAMD_STATUS_PATH) < 0)
		sys_unlink(OAMD_STATUS_TMP);
}

static int status_print(void)
{
	char buf[512];
	long fd = sys_open(OAMD_STATUS_PATH, O_RDONLY), n;

	if (fd < 0) {
		out("oamd is not running (no " OAMD_STATUS_PATH ")\n");
		out_flush();
		return 1;
	}
	while ((n = sys_read((int)fd, buf, sizeof buf)) > 0)
		out_n(buf, (int)n);
	sys_close((int)fd);
	out_flush();
	return 0;
}

/* ---- the line -------------------------------------------------------------- */

/* The kernel side asked how things stand: whether the boot made the PON
 * port an EPON one yet, and the light. An event that never arrived is made
 * up for here. */
static void line_poll(void)
{
	struct odi_epon_status s;
	int rc = drv_status(&s), act = rc == 0 && s.active;

	if (act != active) {
		if (act)
			say("the PON port is an EPON port and active");
		else if (rc)
			say("the kernel does not answer the EPON calls: waiting");
		else
			say("the PON port is not active as an EPON port (the eponact boot step): waiting");
		active = act;
	}
	if (!act) {
		oam_link_los(&link, 1, now);
		return;
	}
	if ((int)s.los != link.los) {
		say(s.los ? "no signal" : "signal");
		oam_link_los(&link, (int)s.los, now);
	}
}

static void line_event(unsigned idx, unsigned ev)
{
	if (idx != OAMD_LINK)
		return;
	switch (ev) {
	case ODI_EPON_EV_LOS:
		if (!link.los)
			say("no signal");
		oam_link_los(&link, 1, now);
		break;
	case ODI_EPON_EV_SIGNAL:
		if (active == 1) {
			if (link.los)
				say("signal");
			oam_link_los(&link, 0, now);
		}
		break;
	case ODI_EPON_EV_REGISTERED:
		say("registered with the OLT");
		break;
	case ODI_EPON_EV_DEREGISTERED:
		say("deregistered by the OLT");
		oam_link_deregistered(&link, now);
		break;
	case ODI_EPON_EV_REFUSED:
		/* EPON_SILENT_MODE 0: keep asking, as the stock firmware does
		 * with that setting. */
		if (silent_mode) {
			say("registration refused by the OLT: not asking again for a minute");
			oam_link_refused(&link, now);
		} else {
			say("registration refused by the OLT");
		}
		break;
	}
}

static volatile int stop;

static void on_term(int sig)
{
	(void)sig;
	stop = 1;
}

static void usage(void)
{
	out("usage: oamd [-f] [-t]  run the OAM of the EPON port\n"
	    "       oamd -s         print the status of the running daemon\n"
	    "  -f  take the OAM frames from another oamd that is running\n"
	    "  -t  log every OAMPDU but the plain Information exchange\n");
	out_flush();
}

int main(int argc, char **argv)
{
	/* Passive, with loopback and variable retrieval, 1518-byte OAMPDUs:
	 * what a stock stick announces. The OUI and the vendor word are the
	 * two halves of the address. */
	struct oam_info local = {
		.revision = 1,
		.pdu_size = OAM_MAX_PDU_SIZE,
		.version = 0x01,
		.config = OAM_CFG_LOOPBACK | OAM_CFG_VARS,
	};
	uint32_t last_tick = 0, last_poll = 0, last_status = 0;
	int force = 0, i, first = 1;

	for (i = 1; i < argc; i++) {
		if (str_eq(argv[i], "-s"))
			return status_print();
		if (str_eq(argv[i], "-f")) {
			force = 1;
		} else if (str_eq(argv[i], "-t")) {
			trace = 1;
		} else {
			usage();
			return str_eq(argv[i], "-h") || str_eq(argv[i], "--help") ? 0 : 2;
		}
	}

	if (config_load()) {
		out("oamd: no usable EPON_MAC_ADDR in the config store: the link has no address\n");
		out_flush();
		return 1;
	}
	if (drv_open(force, OAMD_RECV_TIMEOUT_US)) {
		out_flush();
		return 1;
	}
	sys_signal(15, on_term);
	sys_signal(2, on_term);

	/* As the stock firmware fills them, from the address of the link,
	 * unless the store names them. */
	for (i = 0; i < 3; i++)
		local.oui[i] = id.oui_set ? id.oui[i] : mac[i];
	for (i = 0; i < 4; i++)
		local.vendor[i] = id.vendor_set ? id.vendor[i] : mac[2 + i];
	/* What this end says it can do in discovery: the stock firmware's
	 * (loopback and variable retrieval) unless the store names other
	 * bits. Never the active mode: this end answers, it does not start. */
	if (id.config_set)
		local.config = id.config & (uint8_t)~OAM_CFG_ACTIVE;
	now = now_ms();
	oam_link_init(&link, OAMD_LINK, mac, &local, &hw_ops);
	{
		struct odi_epon_status s = { 0 };

		if (drv_status(&s) == 0)
			ctc_cfg.chip_rev = (uint8_t)s.chip_rev;
	}
	ctc_init(&ctc, OAMD_LINK, mac, &ctc_cfg, &env_ops);
	util_note(&ctc.u, env_olt_set, 0);
	ctc_org(&org, &ctc);
	(void)oam_link_org_add(&link, &org);
	/* TK and KT, whatever the OLT is: an OLT that speaks neither never
	 * names their OUIs (tk.h, kt.h). */
	tk_init(&tkx, mac, id.tk_fw_set ? id.tk_fw : 0, id.tk_name_set ? id.tk_name : 0);
	if (cfg_num("EPON_DATA_HOLD", 0) == 1)
		tk_traffic(&tkx, env_traffic, 0);
	tk_org(&org_tk, &tkx);
	(void)oam_link_org_add(&link, &org_tk);
	kt_init(&ktx);
	kt_optics(&ktx, env_optics, 0);
	util_note(&tkx.u, env_olt_set, 0);
	util_note(&ktx.u, env_olt_set, 0);
	util_hw(&tkx.u, env_stats, env_uni_link, 0);
	util_hw(&ktx.u, env_stats, env_uni_link, 0);
	kt_uptime(&ktx, env_uptime, 0);
	kt_org(&org_kt, &ktx);
	(void)oam_link_org_add(&link, &org_kt);
	/* And the two small ones the stock firmware answers. */
	gcom_org(&org_gcom, &gcom);
	(void)oam_link_org_add(&link, &org_gcom);
	cortina_init(&cortina);
	util_note(&cortina.u, env_olt_set, 0);
	cortina_org(&org_cortina, &cortina);
	(void)oam_link_org_add(&link, &org_cortina);
	pmc_init(&pmc);
	util_note(&pmc.u, env_olt_set, 0);
	pmc_org(&org_pmc, &pmc);
	(void)oam_link_org_add(&link, &org_pmc);
	dasan_init(&dasan, id.tk_fw_set ? id.tk_fw : 0, id.tk_name_set ? id.tk_name : "4GEONU",
		   ctc_cfg.swdl_reject);
	util_note(&dasan.u, env_olt_set, 0);
	util_hw(&dasan.u, env_stats, env_uni_link, 0);
	dasan_llid(&dasan, env_llid, 0);
	dasan_org(&org_dasan, &dasan);
	(void)oam_link_org_add(&link, &org_dasan);
	out("oamd: link 0, MAC ");
	for (i = 0; i < 6; i++) {
		if (i)
			out_char(':');
		out_hex(mac[i], 2);
	}
	out(", OAM OUI ");
	for (i = 0; i < 3; i++) {
		if (i)
			out_char(':');
		out_hex(local.oui[i], 2);
	}
	out(" vendor info ");
	for (i = 0; i < 4; i++)
		out_hex(local.vendor[i], 2);
	out(" config ");
	out_hex(local.config, 2);
	out(", CTC OUI ");
	for (i = 0; i < 3; i++) {
		if (i)
			out_char(':');
		out_hex(ctc_cfg.oui[i], 2);
	}
	out_fmt(", TK, KT, PMC, Dasan, GCOM and Cortina too, version %s%s\n", ctc_cfg.sw_ver,
		trace ? ", tracing" : "");
	out_flush();

	while (!stop) {
		const uint8_t *frame = 0;
		unsigned idx = 0, ev = 0;
		uint32_t len = 0;
		int kind = drv_recv(&idx, &ev, &frame, &len);

		now = now_ms();
		if (first || now - last_poll >= OAMD_POLL_MS) {
			last_poll = now;
			line_poll();
		}
		if (kind == ODI_EPON_RX_EVENT)
			line_event(idx, ev);
		else if (kind == ODI_EPON_RX_OAM && idx == OAMD_LINK && active == 1) {
			trace_frame("rx", frame, len);
			oam_link_rx(&link, frame, len, now);
			report_unanswered();
		}
		if (first || now - last_tick >= 50u) {
			int was = oam_disc_done(&link.disc);

			last_tick = now;
			oam_link_tick(&link, now);
			if (was != oam_disc_done(&link.disc))
				status_dirty = 1;
		}
		if (status_dirty || now - last_status >= OAMD_STATUS_MS) {
			status_dirty = 0;
			last_status = now;
			status_write();
		}
		first = 0;
	}

	say("stopping: the registration is dropped");
	if (active == 1)
		(void)drv_llid_drop(OAMD_LINK);
	drv_close();
	sys_unlink(OAMD_STATUS_PATH);
	out_flush();
	return 0;
}

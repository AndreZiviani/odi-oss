/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Alarms and attribute value changes: what the ONU tells the OLT on its own.
 *
 * The stock stack sends two kinds of autonomous message (read out of
 * bin/omci_app and lib/libomci_mib.so of our image):
 *
 *   - an alarm notification (message type 16): the entity's whole 28-byte
 *     alarm bitmap, and an alarm sequence number in the last contents byte,
 *     1 to 255 and never 0 (omci_alarm_notify_xmit);
 *   - an attribute value change (type 17): one message per attribute, its
 *     one-bit mask and then its value (omci_AvcCallback).
 *
 * Both go out with transaction id 0 and no acknowledgement asked.
 *
 * What raises an alarm there, and here:
 *
 *   ANI-G 0 / 1  received power below / above the ANI-G thresholds (attributes
 *                11 and 12, in -0.5 dB steps; 0xff takes the ONU defaults
 *                17 and 18), from the DDM, once a second in O5 -- the stock
 *                threshold monitor (omci_tm_timer_init, timer interval 1).
 *   ANI-G 4 / 5  transmit power below / above 15 and 16 (signed 0.5 dB
 *                steps; 0x81 takes the defaults 19 and 20), the same way.
 *   ANI-G 2 / 3  signal fail / degrade, which the kernel evaluates from the
 *                downstream BER and lists in /proc/odi_gpon/status as
 *                "signal sf|sd <0|1> threshold <x>"; no line, no alarm.
 *   PPTP Eth UNI 0  LAN-LOS: the host link is down. The stock stack takes it
 *                from the link interrupt; here the link bit is read once a
 *                second, which also gives the right answer after a MIB reset
 *                (the stock one stays silent until the link moves again).
 *
 *   ANI-G 6      laser bias current: the module's own alarm flags for the bias
 *                current, high or low (A2h byte 112 bits 3 and 2, read with
 *                the DDM selector 7), against the limits it carries itself.
 *                G.988 gives the ANI-G no bias threshold to set. The stock
 *                firmware is believed to use a fixed one (above 50 mA, not
 *                measured on a stick); here the module is the judge, and it
 *                clears its flag with its own margin.
 *
 *   Multicast operations profile 0  lost multicast group: a group the
 *                subscriber joined from the dynamic list stopped arriving
 *                (G.988 9.3.27). igmpd decides it from the switch's counter
 *                of the group (src/igmp/meter.h: grown since the counter went
 *                in, then still for 10 s; a counter that never grew is never
 *                a loss) and says so in its meter file, read only while the
 *                policy asks for snooping. Raised on the profile of the
 *                subscriber's ME 310, the one whose attribute 9 lists the
 *                groups; an entity the OLT created, so its bitmap is made the
 *                first second that profile exists, and dropped with it.
 *
 * Not raised: ONU-G 7 (dying gasp; nothing in our kernel raises one).
 *
 * Every alarm is a level, evaluated each second against what the entity's
 * bitmap holds, so the bitmap the OLT reads with Get All Alarms is exactly
 * what it was told. A change is notified unless the stock stack would
 * suppress it: the ONU-G or the circuit pack of the entity is locked, or (PPTP)
 * the port itself is locked. Such a change is not told later either. The
 * bitmap changes either way.
 *
 * Alarm reporting control (G.988 A.1.4.3) only delays a notification. ARC on
 * an entity covers it and what depends on it (arc_covers()): nothing of them
 * is sent while it is on, and once it is off each bitmap that differs from
 * what the OLT last had, in a notification or in a Get All Alarms upload, is
 * sent. The OLT turns ARC off, or it ends by itself (arc_tick()).
 *
 * A value that sits on its threshold must not flap. An optical power counts
 * as back in range only 0.5 dB inside its threshold, and the alarms made
 * from a measurement (ANI-G 0, 1, 4, 5 and 6) are held both ways, see
 * RAISE_HOLD_S. The others are not held: SF and SD are what the kernel made
 * of its own window of bit errors, LAN-LOS is a link that is down, the
 * lost multicast group has the 10 s of igmpd, and a threshold crossing
 * alert stays up to the end of its interval anyway.
 *
 * AVCs are change-driven: once a second, every attribute the model flags as
 * raising an AVC, of every entity the ONU creates itself, is compared with
 * the value last seen, and a change the OLT did not write itself is sent:
 * the PPTP port's operational state as the link moves, the VEIP's and the
 * circuit pack's as the OLT locks and unlocks them, the software image flags
 * after a download, an activate or a commit, an ARC that expired, an
 * identity reread on SIGHUP. Not sent: an attribute the OLT wrote (G.988
 * gives no AVC for those; the stock stack sends one), the AVC per attribute
 * of every entity the stock stack sends right after a MIB reset (the same
 * values are in the MIB upload the OLT does next), and the operational state
 * of an entity the OLT has just created.
 *
 * Bounded: nothing is sent outside O5, and at most NOTIFY_PER_S messages a
 * second; what does not fit waits for the next second (alarms are levels, an
 * AVC compares against what was last sent, so nothing is lost but a value
 * that came and went).
 */
#include "omcid.h"

#define NOTIFY_PER_S     8
#define ALM_MAX          ALARM_ENT_MAX
#define ALM_BYTES        ALARM_BITMAP_BYTES
#define AVC_MAX          96
#define AVC_VAL_MAX      25          /* the contents after the mask, less one */
#define ARC_MAX          16
#define OPT_HYST         250         /* 0.5 dB in 0.002 dB steps */

/* The hold of the measured alarms, in evaluations, which come once a second:
 * how long a condition must stay before it is raised, and be gone before it
 * is cleared. G.988 clause 7.2 has the ONU do this, names 2.5 +/- 0.5 s and
 * 10.5 +/- 0.5 s as typical and leaves the times to the vendor.
 *
 * Raise: 3 s, the typical value. The first second of O5 can still read the
 * powers and the bias current of a laser that was off, and that is not told
 * to the OLT.
 *
 * Clear: 300 s, because 10 s does not stop a flap. On a line with the
 * transmit power at its limit the alarm went up 651 times in 22 hours, for
 * 24 s in the median, and came back within 194 s nine times out of ten. The
 * same 22 hours with these holds are 33 messages instead of 1301; with 10 s
 * to clear they are 1087, with 60 s 583. An alarm that is over is told up to
 * 5 minutes late. A 60 s hold before the raise would make the 33
 * messages 31. The Makefile gives omcid-drvtrace, a test build, a shorter
 * clear hold: no suite can wait for this one. */
#define RAISE_HOLD_S     3
#ifndef CLEAR_HOLD_S
#define CLEAR_HOLD_S     300
#endif
#define HELD_BITS        8           /* the held alarms are in bitmap byte 0 */

/* What a measurement says of its alarm, besides 1 (over the limit) and 0
 * (back in range). */
#define LVL_BAND         (-1)        /* inside the limit by less than 0.5 dB */
#define LVL_UNREAD       (-2)

#define ALM_ANIG_LOW_RX   0
#define ALM_ANIG_HIGH_RX  1
#define ALM_ANIG_SF       2
#define ALM_ANIG_SD       3
#define ALM_ANIG_LOW_TX   4
#define ALM_ANIG_HIGH_TX  5
#define ALM_ANIG_BIAS     6
#define ALM_UNI_LAN_LOS   0
#define ALM_MCAST_LOST    0

#define ANIG_ARC          8
#define ANIG_LOW_RX_THR   11
#define ANIG_UPP_RX_THR   12
#define ANIG_LOW_TX_THR   15
#define ANIG_UPP_TX_THR   16
#define ANIG_LOW_RX_DFL   17         /* the ONU default each one selects */
#define ANIG_RX_THR_DEFAULT 0xff
#define ANIG_TX_THR_DEFAULT 0x81
#define UNI_ADMIN         5
#define UNI_ARC           12
#define CP_ADMIN          6
#define CLS_CARDHOLDER    5
#define ONUG_ADMIN        7
#define ADMIN_LOCKED      1

struct alm {
	uint16_t cls, inst;
	uint8_t bits[ALM_BYTES];
	uint8_t pending;             /* changed, not yet notified */
	uint16_t run[HELD_BITS];     /* bit_hold(): evaluations against the bit */
	uint8_t told;                /* bitmap byte 0 as the OLT was last told */
	uint8_t held;                /* a change is withheld under ARC */
	uint8_t known[ALM_BYTES];    /* the bitmap the OLT last had */
};

struct avc {
	uint16_t cls, inst;
	uint8_t attr, len;
	uint8_t val[AVC_VAL_MAX];
};

struct arc {
	uint16_t cls, inst;
	uint8_t attr;                /* the ARC attribute; the interval follows */
	uint8_t clear;               /* free of trouble since `since_s` */
	long since_s;
};

static struct alm alm[ALM_MAX];
static unsigned alm_n;
static struct avc avc[AVC_MAX];
static unsigned avc_n;
static struct arc arc[ARC_MAX];
static unsigned arc_n;
static uint8_t alarm_seq = 1;
/* A bitmap or the sequence number moved since the snapshot was last written. */
static int alm_dirty;
static int was_o5;
static unsigned sent_this_s;
static uint8_t ntxbuf[2048];
static uint8_t nframe[OMCI_FRAME_LEN];

/* Get All Alarms: the entities that had an alarm when the OLT asked. */
static struct {
	uint16_t cls, inst;
	uint8_t bits[ALM_BYTES];
	uint8_t stale;               /* a notification has since gone out */
} snap[ALM_MAX];
static unsigned snap_n;

unsigned long notify_sent;

/* One autonomous message: transaction id 0, no AR, the baseline device id.
 * Printed to the log as "=> <frame>" too, the way a reply without a line
 * side is printed as "-> ". */
static void notify_send(uint8_t mt, uint16_t cls, uint16_t inst,
			const uint8_t *contents)
{
	for (unsigned i = 0; i < OMCI_FRAME_LEN; i++)
		nframe[i] = 0;
	nframe[2] = mt;
	nframe[3] = OMCI_DEVICE_ID;
	nl_put16(nframe + 4, cls);
	nl_put16(nframe + 6, inst);
	for (unsigned i = 0; i < 32; i++)
		nframe[8 + i] = contents[i];
	nl_put32(nframe + 40, OMCI_TRAILER);
	nl_put32(nframe + 44, omci_crc(nframe, 44));
	sent_this_s++;
	notify_sent++;
	/* Logged either way: these are rare, and omcid.log is where anyone
	 * checks what the OLT was told. */
	out("=> ");
	for (unsigned i = 0; i < OMCI_FRAME_LEN; i++)
		out_hex(nframe[i], 2);
	out_char('\n');
	frames_note(FRAME_TX, nframe, OMCI_FRAME_LEN);
	if (nl_fd >= 0)
		nl_send_frame(nl_fd, nl_tid, ntxbuf, nframe, OMCI_FRAME_LEN);
}

static uint8_t attr_u8(uint16_t cls, uint16_t inst, unsigned k)
{
	const struct omci_class *c = find_class(cls);
	uint8_t b[32];

	if (!c || attr_width(c, k) != 1)
		return 0;
	attr_value(c, inst, k, b);
	return b[0];
}

/* The stock omci_is_notify_suppressed_by_circuitpack: the ONU-G locked, or
 * the circuit pack of the slot locked (`slot` 0: the ONU-G alone). */
static int suppressed_by_lock(uint8_t slot)
{
	if (attr_u8(OMCI_ME_ONU_G, 0, ONUG_ADMIN) == ADMIN_LOCKED)
		return 1;
	if (slot && mib_find(OMCI_ME_CIRCUIT_PACK, (uint16_t)(0x0100 | slot)) &&
	    attr_u8(OMCI_ME_CIRCUIT_PACK, (uint16_t)(0x0100 | slot), CP_ADMIN) ==
	    ADMIN_LOCKED)
		return 1;
	return 0;
}

/* A class whose bitmap is made by pm.c: the threshold crossing alerts of the
 * Ethernet PM history data (24, 296, 321, 322, 334, 425). */
static int alm_is_pm(uint16_t cls)
{
	return cls == 24 || cls == 296 || cls == 321 || cls == 322 || cls == 334 ||
	       cls == 425;
}

static int alarm_locked(const struct alm *a)
{
	/* A profile's instance is the OLT's number, not a slot: only the
	 * ONU-G's lock silences it. */
	if (suppressed_by_lock(a->cls == CLS_MCAST_OPER_PROFILE || alm_is_pm(a->cls) ?
			       0 : (uint8_t)(a->inst >> 8)))
		return 1;
	return a->cls == OMCI_ME_PPTP_ETH_UNI &&
	       attr_u8(a->cls, a->inst, UNI_ADMIN) == ADMIN_LOCKED;
}

/* Whether the ARC of entity (cls, inst) covers the bitmap `a`: its own, for a
 * PPTP Ethernet UNI the alerts of the PM entities that count it, and for a
 * cardholder (0x01ss) everything of slot ss, the ANI-G of that slot included.
 * A multicast profile is no part of a port or a card. */
static int arc_covers(uint16_t cls, uint16_t inst, const struct alm *a)
{
	int uni = -1;

	if (a->cls == cls && a->inst == inst)
		return 1;
	if (a->cls == OMCI_ME_PPTP_ETH_UNI)
		uni = a->inst;
	else if (alm_is_pm(a->cls))
		uni = pm_alarm_uni(a->cls, a->inst);
	if (cls == OMCI_ME_PPTP_ETH_UNI)
		return uni == inst;
	if (cls != CLS_CARDHOLDER)
		return 0;
	if (a->cls == OMCI_ME_ANI_G)
		uni = a->inst;
	return uni >= 0 && inst == (uint16_t)(0x0100 | (uni >> 8));
}

static int alarm_under_arc(const struct alm *a)
{
	for (unsigned i = 0; i < arc_n; i++)
		if (arc_covers(arc[i].cls, arc[i].inst, a) &&
		    attr_u8(arc[i].cls, arc[i].inst, arc[i].attr) == 1)
			return 1;
	return 0;
}

static int alarm_standing(const struct alm *a)
{
	for (unsigned b = 0; b < ALM_BYTES; b++)
		if (a->bits[b])
			return 1;
	return 0;
}

static int alarm_unknown_to_olt(const struct alm *a)
{
	for (unsigned b = 0; b < ALM_BYTES; b++)
		if (a->bits[b] != a->known[b])
			return 1;
	return 0;
}

/* A bitmap that starts clear, with nothing owed to the OLT. */
static void alm_reset(struct alm *a)
{
	for (unsigned b = 0; b < ALM_BYTES; b++)
		a->bits[b] = a->known[b] = 0;
	a->pending = 0;
	a->told = 0;
	a->held = 0;
}

static int bit_get(const struct alm *a, unsigned n)
{
	return (a->bits[n / 8] >> (7 - n % 8)) & 1;
}

static void bit_put(struct alm *a, unsigned n, int on)
{
	uint8_t m = (uint8_t)(0x80u >> (n % 8));

	if (on < 0 || bit_get(a, n) == !!on)
		return;
	if (on)
		a->bits[n / 8] |= m;
	else
		a->bits[n / 8] &= (uint8_t)~m;
	a->pending = 1;
	alm_dirty = 1;
}

/* bit_put() for a measured alarm, after its hold. Any reading over the limit
 * starts the clear hold again. In the 0.5 dB band the alarm is neither over
 * nor back: that ends a raise hold, and a clear hold that has begun goes on.
 * A failed read says nothing, so either hold starts again. */
static void bit_hold(struct alm *a, unsigned n, int lvl)
{
	int up = bit_get(a, n);

	if (lvl == LVL_BAND && up && a->run[n])
		lvl = 0;
	if (lvl < 0 || lvl == up) {
		a->run[n] = 0;
		return;
	}
	/* The first of them starts the hold: N seconds are N + 1 readings. */
	if (++a->run[n] <= (up ? CLEAR_HOLD_S : RAISE_HOLD_S))
		return;
	a->run[n] = 0;
	bit_put(a, n, lvl);
}

/* The names the held alarms have in the log; the others have none there. */
static const char *const held_names[HELD_BITS] = {
	[ALM_ANIG_LOW_RX] = "low_rx_power",
	[ALM_ANIG_HIGH_RX] = "high_rx_power",
	[ALM_ANIG_LOW_TX] = "low_tx_power",
	[ALM_ANIG_HIGH_TX] = "high_tx_power",
	[ALM_ANIG_BIAS] = "laser_bias",
};

/* One line per held alarm the notification just sent has changed. The hold
 * is the limit on them: one alarm makes two lines in 5 minutes at most, but
 * for a MIB reset, after which a standing one is raised again. */
static void log_told(struct alm *a)
{
	uint8_t moved = (uint8_t)(a->told ^ a->bits[0]);

	a->told = a->bits[0];
	if (a->cls != OMCI_ME_ANI_G)
		return;
	for (unsigned n = 0; n < HELD_BITS; n++)
		if (held_names[n] && (moved & (0x80u >> n)))
			ev_alarm(a->cls, a->inst, held_names[n], bit_get(a, n));
}

/* Every hold starts again: out of O5, and when the bitmaps are made anew. */
static void holds_restart(void)
{
	for (unsigned i = 0; i < alm_n; i++)
		for (unsigned n = 0; n < HELD_BITS; n++)
			alm[i].run[n] = 0;
}

/* ------------------------------------------------------------- the inputs */

/* The SFF-8472 word of a DDM type, as omcimsg.c reads it, through the call
 * the driver-call trace does not log (the poll runs every second). */
static int ddm_poll_dbm(unsigned type, int32_t *out)
{
	uint8_t buf[36];
	uint32_t w;
	int32_t v;

	for (unsigned i = 0; i < sizeof buf; i++)
		buf[i] = 0;
	buf[3] = (uint8_t)type;
	if (omci_drv_call_quiet(10, buf, sizeof buf) != 0)
		return -1;
	w = ((uint32_t)buf[4] << 8) | buf[5];
	v = db_x500_of(w) - 20000;           /* 0.1 uW to dBm */
	*out = v < -32768 ? -32768 : v;
	return 0;
}

/* The module's laser bias alarm: 1 when A2h byte 112 says the bias current
 * is above its high alarm limit (bit 3) or under its low one (bit 2), 0 when
 * neither, LVL_UNREAD when the flags cannot be read (nothing then changes). The
 * answer of DDM selector 7 holds A2h 110-117 from buffer byte 4, so byte
 * 112 is byte 6. */
#define DDM_ALARM_STATUS      7
#define A2_ALARM_BYTE         6
#define A2_ALARM_BIAS_HIGH    0x08
#define A2_ALARM_BIAS_LOW     0x04

static int ddm_poll_bias_alarm(void)
{
	uint8_t buf[36];

	for (unsigned i = 0; i < sizeof buf; i++)
		buf[i] = 0;
	buf[3] = DDM_ALARM_STATUS;
	if (omci_drv_call_quiet(10, buf, sizeof buf) != 0)
		return LVL_UNREAD;
	return (buf[A2_ALARM_BYTE] & (A2_ALARM_BIAS_HIGH | A2_ALARM_BIAS_LOW)) != 0;
}

/* "signal sf <0|1> threshold <x>" in /proc/odi_gpon/status: 1 set, 0
 * clear, -1 no such line (a kernel without the evaluation). */
static int signal_state(const char *buf, int n, char which)
{
	static const char key[] = "signal s";

	for (int i = 0; i + 11 <= n; i++) {
		int j = 0;

		if (i && buf[i - 1] != '\n')
			continue;
		while (key[j] && buf[i + j] == key[j])
			j++;
		if (key[j] || buf[i + j] != which || buf[i + j + 1] != ' ')
			continue;
		if (buf[i + j + 2] == '1')
			return 1;
		if (buf[i + j + 2] == '0')
			return 0;
	}
	return -1;
}

/* A power against its limit, in 0.002 dB: under a low one, over a high one. */
static int lvl_low(int32_t v, int32_t limit)
{
	return v < limit ? 1 : v >= limit + OPT_HYST ? 0 : LVL_BAND;
}

static int lvl_high(int32_t v, int32_t limit)
{
	return v > limit ? 1 : v <= limit - OPT_HYST ? 0 : LVL_BAND;
}

/* ANI-G: the optical thresholds as stock evaluates them, in 0.002 dB. */
static void eval_anig(struct alm *a, const char *proc, int pn)
{
	int32_t rx = 0, tx = 0;
	int rx_ok, tx_ok;
	uint8_t lo = attr_u8(a->cls, a->inst, ANIG_LOW_RX_THR);
	uint8_t hi = attr_u8(a->cls, a->inst, ANIG_UPP_RX_THR);
	uint8_t tlo = attr_u8(a->cls, a->inst, ANIG_LOW_TX_THR);
	uint8_t thi = attr_u8(a->cls, a->inst, ANIG_UPP_TX_THR);

	if (lo == ANIG_RX_THR_DEFAULT)
		lo = attr_u8(a->cls, a->inst, ANIG_LOW_RX_DFL);
	if (hi == ANIG_RX_THR_DEFAULT)
		hi = attr_u8(a->cls, a->inst, ANIG_LOW_RX_DFL + 1);
	if (tlo == ANIG_TX_THR_DEFAULT)
		tlo = attr_u8(a->cls, a->inst, ANIG_LOW_RX_DFL + 2);
	if (thi == ANIG_TX_THR_DEFAULT)
		thi = attr_u8(a->cls, a->inst, ANIG_LOW_RX_DFL + 3);
	rx_ok = ddm_poll_dbm(6, &rx) == 0;
	tx_ok = ddm_poll_dbm(5, &tx) == 0;
	bit_hold(a, ALM_ANIG_LOW_RX, rx_ok ? lvl_low(rx, -(int32_t)lo * 250) : LVL_UNREAD);
	bit_hold(a, ALM_ANIG_HIGH_RX, rx_ok ? lvl_high(rx, -(int32_t)hi * 250) : LVL_UNREAD);
	bit_hold(a, ALM_ANIG_LOW_TX, tx_ok ? lvl_low(tx, (int32_t)(int8_t)tlo * 250) : LVL_UNREAD);
	bit_hold(a, ALM_ANIG_HIGH_TX, tx_ok ? lvl_high(tx, (int32_t)(int8_t)thi * 250) : LVL_UNREAD);
	bit_hold(a, ALM_ANIG_BIAS, ddm_poll_bias_alarm());
	bit_put(a, ALM_ANIG_SF, signal_state(proc, pn, 'f'));
	bit_put(a, ALM_ANIG_SD, signal_state(proc, pn, 'd'));
}

static void eval_uni(struct alm *a)
{
	/* A reported-only port has no link: raised once, as for a host link
	 * that is down, and it never clears. */
	int link = eth_fake_uni(a->inst) ? 0 : uni_link_state();

	if (link >= 0)
		bit_put(a, ALM_UNI_LAN_LOS, !link);
}

/* The subscriber's multicast profile: its bitmap follows the profile the
 * subscriber points at, made when there is one and dropped when there is
 * none (an entity that is gone has no alarm to clear), and moved, cleared,
 * when the pointer moves. Then bit 0 is whether igmpd has a group lost. */
static void mcast_alm_follow(void)
{
	uint16_t inst = 0;
	int lost = mcast_lost_alarm(&inst);
	unsigned i;

	for (i = 0; i < alm_n && alm[i].cls != CLS_MCAST_OPER_PROFILE; i++)
		;
	if (lost < 0) {
		if (i < alm_n)
			alm[i] = alm[--alm_n];
		return;
	}
	if (i == alm_n) {
		if (alm_n >= ALM_MAX)
			return;
		alm_n++;
		alm[i].cls = CLS_MCAST_OPER_PROFILE;
		alm[i].inst = (uint16_t)~inst;
	}
	if (alm[i].inst != inst) {
		alm[i].inst = inst;
		alm_reset(&alm[i]);
	}
	bit_put(&alm[i], ALM_MCAST_LOST, lost);
}

/* ------------------------------------------------------------------ ARC */

/* Each entity whose class has an ARC (alarm reporting control) attribute,
 * followed by its interval in minutes. */
static const struct { uint16_t cls; uint8_t attr; } arc_attrs[] = {
	{ OMCI_ME_ANI_G, ANIG_ARC },
	{ OMCI_ME_PPTP_ETH_UNI, UNI_ARC },
	{ CLS_CARDHOLDER, 8 },
};

static int arc_trouble(uint16_t cls, uint16_t inst)
{
	for (unsigned i = 0; i < alm_n; i++)
		if (alarm_standing(&alm[i]) && arc_covers(cls, inst, &alm[i]))
			return 1;
	return 0;
}

static void arc_restart(void)
{
	for (unsigned i = 0; i < arc_n; i++)
		arc[i].clear = 0;
}

/* ARC ends by itself once the entity and what it covers have had no alarm for
 * the interval, in minutes (G.988 A.1.4.3): an alarm that stands or comes
 * back starts the time again, 0 ends it at the first evaluation without one,
 * 255 never ends it. ARC goes off and an AVC says so; the alarm loop after
 * this one then sends what was withheld. The time counts only what this
 * process saw in O5: it starts again out of O5, on a respawn and on a MIB
 * reset. The stock stack runs a single timer from the moment ARC is set,
 * alarms or not, and counts 255 as minutes. */
static void arc_tick(long t)
{
	for (unsigned i = 0; i < arc_n; i++) {
		struct arc *x = &arc[i];
		const struct omci_class *c = find_class(x->cls);
		struct mib_row *r = mib_find(x->cls, x->inst);
		uint8_t on = attr_u8(x->cls, x->inst, x->attr);
		uint8_t iv = attr_u8(x->cls, x->inst, (unsigned)x->attr + 1);
		uint8_t body[32];
		int off;

		if (!on || iv == 255 || arc_trouble(x->cls, x->inst)) {
			x->clear = 0;
			continue;
		}
		if (!x->clear) {
			x->clear = 1;
			x->since_s = t;
		}
		if (t - x->since_s < (long)iv * 60 || !c || !r ||
		    (off = attr_offset(c, x->attr)) < 0 || off >= MIB_ROW_MAX)
			continue;
		if (sent_this_s >= NOTIFY_PER_S)
			return;
		r->data[off] = 0;
		x->clear = 0;
		for (unsigned b = 0; b < sizeof body; b++)
			body[b] = 0;
		nl_put16(body, (uint16_t)(1u << (16 - x->attr)));
		notify_send(17, x->cls, x->inst, body);
		snapshot_save();
		out_fmt("   ARC interval over: class %d inst %04x, ARC off\n",
			(long)x->cls, (long)x->inst);
	}
}

/* ------------------------------------------------------------------ AVC */

/* The current value of one AVC attribute into v; its width, 0 if none. */
static uint8_t avc_value(const struct avc *e, uint8_t *v)
{
	const struct omci_class *c = find_class(e->cls);
	uint8_t b[64];
	uint16_t w;

	if (!c)
		return 0;
	w = attr_width(c, e->attr);
	if (!w || w > AVC_VAL_MAX)
		return 0;
	attr_value(c, e->inst, e->attr, b);
	for (uint16_t i = 0; i < w; i++)
		v[i] = b[i];
	return (uint8_t)w;
}

/* The slot whose circuit pack can silence an entity: the cardholder and
 * circuit pack are their own (0x01ss), a port entity is in slot ss of its
 * id ss01, and the ONU-wide entities have none (the ONU-G alone). */
static uint8_t avc_slot(const struct avc *e)
{
	if (e->cls == 5 || e->cls == OMCI_ME_CIRCUIT_PACK)
		return (uint8_t)e->inst;
	if (e->cls == OMCI_ME_SOFTWARE_IMAGE || e->cls == OMCI_ME_ONU_G ||
	    e->cls == OMCI_ME_ONU2_G || (e->inst >> 8) == 0)
		return 0;
	return (uint8_t)(e->inst >> 8);
}

static int avc_olt_written(const struct avc *e)
{
	const struct mib_row *r = mib_find(e->cls, e->inst);

	return r && (r->written & (1u << (16 - e->attr)));
}

/* Take every value as it stands, sending nothing: at start, on reaching O5
 * and after a MIB reset. */
static void avc_baseline(void)
{
	for (unsigned i = 0; i < avc_n; i++)
		avc[i].len = avc_value(&avc[i], avc[i].val);
}

static void avc_tick(void)
{
	for (unsigned i = 0; i < avc_n; i++) {
		struct avc *e = &avc[i];
		uint8_t v[AVC_VAL_MAX], body[32];
		uint8_t n = avc_value(e, v);
		int same = n == e->len;

		for (uint8_t b = 0; same && b < n; b++)
			same = v[b] == e->val[b];
		if (same)
			continue;
		/* The OLT's own write, or a change nobody may hear about:
		 * remembered, not sent. */
		if (!avc_olt_written(e) &&
		    !suppressed_by_lock(avc_slot(e)) &&
		    !(e->cls == OMCI_ME_PPTP_ETH_UNI &&
		      attr_u8(e->cls, e->inst, UNI_ADMIN) == ADMIN_LOCKED)) {
			if (sent_this_s >= NOTIFY_PER_S)
				return;
			for (unsigned b = 0; b < sizeof body; b++)
				body[b] = 0;
			nl_put16(body, (uint16_t)(1u << (16 - e->attr)));
			for (uint8_t b = 0; b < n; b++)
				body[2 + b] = v[b];
			notify_send(17, e->cls, e->inst, body);
		}
		e->len = n;
		for (uint8_t b = 0; b < n; b++)
			e->val[b] = v[b];
	}
}

/* --------------------------------------------------------------- the API */

void alarm_init(void)
{
	alm_n = avc_n = arc_n = 0;
	for (unsigned i = 0; i < aut_count; i++) {
		uint16_t cls = aut[i].classId, inst = aut[i].inst;
		const struct omci_class *c = find_class(cls);

		if ((cls == OMCI_ME_ANI_G || cls == OMCI_ME_PPTP_ETH_UNI) &&
		    alm_n < ALM_MAX) {
			struct alm *a = &alm[alm_n++];

			a->cls = cls;
			a->inst = inst;
			alm_reset(a);
		}
		for (unsigned k = 0; k < sizeof arc_attrs / sizeof arc_attrs[0]; k++)
			if (arc_attrs[k].cls == cls && arc_n < ARC_MAX) {
				arc[arc_n].cls = cls;
				arc[arc_n].inst = inst;
				arc[arc_n].attr = arc_attrs[k].attr;
				arc[arc_n].clear = 0;
				arc_n++;
			}
		for (unsigned k = 1; c && k < c->nattr && k <= 16; k++)
			if (c->attrs[k].avc && avc_n < AVC_MAX) {
				avc[avc_n].cls = cls;
				avc[avc_n].inst = inst;
				avc[avc_n].attr = (uint8_t)k;
				avc_n++;
			}
	}
	holds_restart();
	avc_baseline();
	was_o5 = 0;
}

/* The threshold crossing alerts of the PM entities (pm.c). The instance of
 * a PM entity is a number the OLT chose, so only the ONU-G lock silences it. A
 * bitmap exists from the first alarm up and stays (all clear) until the
 * entity goes; with no room (ALM_MAX) an alert is not raised. */
static struct alm *alm_find(uint16_t cls, uint16_t inst)
{
	for (unsigned i = 0; i < alm_n; i++)
		if (alm[i].cls == cls && alm[i].inst == inst)
			return &alm[i];
	return 0;
}

void alarm_pm_set(uint16_t cls, uint16_t inst, unsigned num, int on)
{
	struct alm *a = alm_find(cls, inst);

	if (num >= ALM_BYTES * 8)
		return;
	if (!a) {
		if (!on || alm_n >= ALARM_ENT_BASE + (unsigned)(eth_ports - 1))
			return;
		a = &alm[alm_n++];
		a->cls = cls;
		a->inst = inst;
		alm_reset(a);
	}
	bit_put(a, num, on);
}

void alarm_pm_clear(uint16_t cls, uint16_t inst)
{
	struct alm *a = alm_find(cls, inst);

	if (!a)
		return;
	for (unsigned n = 0; n < ALM_BYTES * 8; n++)
		bit_put(a, n, 0);
}

void alarm_pm_forget(uint16_t cls, uint16_t inst)
{
	struct alm *a = alm_find(cls, inst);

	if (!a)
		return;
	*a = alm[--alm_n];
	alm_dirty = 1;
}

/* MIB reset: every alarm bitmap starts clear, as the stock stack recreates
 * the tables, and the sequence number starts again at 1 (G.988; the stock
 * stack resets it on Get All Alarms only). The conditions that still hold
 * are declared again at the next evaluation, the measured ones after their
 * hold. The AVC values are taken as
 * they now stand, without the stock flood. The kernel's SF/SD thresholds go
 * back to their defaults with the ANI-G's, as the stock ANI-G create sends
 * them (AnigDrvCfg). */
void alarm_mib_reset(void)
{
	/* The PM entities are gone with the MIB: their bitmaps with them. */
	for (unsigned i = 0; i < alm_n;)
		if (alm_is_pm(alm[i].cls))
			alm[i] = alm[--alm_n];
		else
			i++;
	for (unsigned i = 0; i < alm_n; i++)
		alm_reset(&alm[i]);
	holds_restart();
	arc_restart();
	snap_n = 0;
	alarm_snapshot = 0;
	alarm_seq = 1;
	avc_baseline();
	anig_signal_thresholds(5, 9);
}

/* Driver command 11: {4, SF exponent} and {5, SD exponent}. */
void anig_signal_thresholds(int sf, int sd)
{
	if (!apply_hw)
		return;
	if (sf >= 0)
		out_fmt("   [hw] signal fail threshold %d -> %d\n", (long)sf,
			(long)omci_setSignalParameter(pair(4, (uint32_t)sf)));
	if (sd >= 0)
		out_fmt("   [hw] signal degrade threshold %d -> %d\n", (long)sd,
			(long)omci_setSignalParameter(pair(5, (uint32_t)sd)));
}

void alarm_tick(void)
{
	char proc[2048];
	long fd, n = 0;
	int st = onu_state_now();
	long t = pm_now();

	sent_this_s = 0;
	if (st != 5) {
		was_o5 = 0;
		holds_restart();
		arc_restart();
		return;
	}
	if (!was_o5) {
		was_o5 = 1;
		avc_baseline();
	}
	fd = sys_open(gpon_proc_path, O_RDONLY);
	if (fd >= 0) {
		n = sys_read((int)fd, proc, sizeof proc);
		sys_close((int)fd);
		if (n < 0)
			n = 0;
	}
	mcast_alm_follow();
	/* Every bitmap first: ARC is judged against this second. */
	for (unsigned i = 0; i < alm_n; i++) {
		if (alm[i].cls == OMCI_ME_ANI_G)
			eval_anig(&alm[i], proc, (int)n);
		else if (alm[i].cls == OMCI_ME_PPTP_ETH_UNI)
			eval_uni(&alm[i]);
	}
	/* AVCs before alarms: the end of an ARC before what it withheld, and,
	 * as the stock stack does, the operational state of a port before the
	 * LAN-LOS it goes with (MIB_Set of the handler runs the AVC callback
	 * before the notification goes out). */
	arc_tick(t);
	avc_tick();
	for (unsigned i = 0; i < alm_n; i++) {
		struct alm *a = &alm[i];
		int arced = alarm_under_arc(a);
		uint8_t body[32];

		if (arced && a->pending && !a->held) {
			a->held = 1;
			alm_dirty = 1;
		}
		if (alarm_locked(a) || arced) {
			a->pending = 0;
			/* Locked with no ARC to wait for: dropped for good. */
			if (!arced)
				a->held = 0;
			continue;
		}
		if (a->held) {
			a->pending = (uint8_t)alarm_unknown_to_olt(a);
			if (!a->pending) {
				a->held = 0;
				alm_dirty = 1;
			}
		}
		if (!a->pending || sent_this_s >= NOTIFY_PER_S)
			continue;
		for (unsigned b = 0; b < sizeof body; b++)
			body[b] = b < ALM_BYTES ? a->bits[b] : 0;
		body[31] = alarm_seq;
		alarm_seq = (uint8_t)(alarm_seq == 255 ? 1 : alarm_seq + 1);
		a->pending = 0;
		a->held = 0;
		for (unsigned b = 0; b < ALM_BYTES; b++)
			a->known[b] = a->bits[b];
		alm_dirty = 1;
		for (unsigned k = 0; k < snap_n; k++)
			if (snap[k].cls == a->cls && snap[k].inst == a->inst)
				snap[k].stale = 1;
		notify_send(16, a->cls, a->inst, body);
		log_told(a);
	}
	/* The bitmaps and the sequence number are part of what a respawned
	 * omcid resumes (snapshot.c); written after the notification, so one
	 * that died between the two declares the change again. */
	if (alm_dirty) {
		alm_dirty = 0;
		snapshot_save();
	}
}

/* The alarm state for the snapshot, and back from it. A hold is not part of
 * it: the bitmap is what the OLT was told, and a hold starts again. An entity the
 * snapshot names that this omcid has not created yet (the multicast profile
 * is made at the first evaluation) is added, as long as there is room. */
void alarm_state_get(struct alarm_state *s)
{
	s->seq = alarm_seq;
	s->nalm = (uint8_t)alm_n;
	s->nsnap = (uint8_t)snap_n;
	for (unsigned i = 0; i < alm_n; i++) {
		s->alm[i].cls = alm[i].cls;
		s->alm[i].inst = alm[i].inst;
		for (unsigned b = 0; b < ALM_BYTES; b++) {
			s->alm[i].bits[b] = alm[i].bits[b];
			s->known[i][b] = alm[i].known[b];
		}
		s->held[i] = alm[i].held;
	}
	for (unsigned i = 0; i < snap_n; i++) {
		s->snap[i].cls = snap[i].cls;
		s->snap[i].inst = snap[i].inst;
		for (unsigned b = 0; b < ALM_BYTES; b++)
			s->snap[i].bits[b] = snap[i].bits[b];
	}
}

void alarm_prune_uni(void)
{
	for (unsigned i = 0; i < alm_n;) {
		if (alm[i].cls == OMCI_ME_PPTP_ETH_UNI &&
		    !instance_is_autonomous(alm[i].cls, alm[i].inst))
			alm[i] = alm[--alm_n];
		else
			i++;
	}
}

void alarm_state_put(const struct alarm_state *s)
{
	alarm_seq = s->seq ? s->seq : 1;
	for (unsigned k = 0; k < s->nalm && k < ALM_MAX; k++) {
		unsigned i;

		for (i = 0; i < alm_n; i++)
			if (alm[i].cls == s->alm[k].cls && alm[i].inst == s->alm[k].inst)
				break;
		if (i == alm_n) {
			if (alm_n >= ALM_MAX)
				continue;
			alm_n++;
			alm[i].cls = s->alm[k].cls;
			alm[i].inst = s->alm[k].inst;
		}
		for (unsigned b = 0; b < ALM_BYTES; b++) {
			alm[i].bits[b] = s->alm[k].bits[b];
			alm[i].known[b] = s->known[k][b];
		}
		alm[i].held = s->held[k];
		alm[i].pending = 0;
		alm[i].told = alm[i].bits[0];
	}
	holds_restart();
	snap_n = s->nsnap < ALM_MAX ? s->nsnap : ALM_MAX;
	for (unsigned i = 0; i < snap_n; i++) {
		snap[i].cls = s->snap[i].cls;
		snap[i].inst = s->snap[i].inst;
		for (unsigned b = 0; b < ALM_BYTES; b++)
			snap[i].bits[b] = s->snap[i].bits[b];
		snap[i].stale = 0;
	}
	alarm_snapshot = (uint16_t)snap_n;
	alm_dirty = 0;
}

/* The OLT now has `bits` of the entity (all clear for NULL). */
static void alarm_told_by_upload(struct alm *a, const uint8_t *bits)
{
	for (unsigned b = 0; b < ALM_BYTES; b++) {
		uint8_t v = bits ? bits[b] : 0;

		if (a->held && a->known[b] != v)
			alm_dirty = 1;
		a->known[b] = v;
	}
}

/* Get All Alarms: the sequence number back to 1, and a snapshot of every
 * entity with an alarm. The alarm retrieval mode (G.988 A.1.4.2): `hide_arc`
 * leaves out what is under ARC, otherwise ARC is not looked at. The stock
 * stack ignores the mode and always answers all; we follow the standard.
 * Returns the count. A new Get All Alarms replaces the snapshot; the stock
 * stack refuses one for 60 s instead. */
uint16_t alarm_get_all(int hide_arc)
{
	snap_n = 0;
	for (unsigned i = 0; i < alm_n; i++) {
		if (hide_arc && alarm_under_arc(&alm[i]))
			continue;
		/* Not listed is clear, as far as the OLT can tell. */
		if (!alarm_standing(&alm[i])) {
			alarm_told_by_upload(&alm[i], 0);
			continue;
		}
		snap[snap_n].cls = alm[i].cls;
		snap[snap_n].inst = alm[i].inst;
		for (unsigned b = 0; b < ALM_BYTES; b++)
			snap[snap_n].bits[b] = alm[i].bits[b];
		snap[snap_n].stale = 0;
		snap_n++;
	}
	alarm_seq = 1;
	alarm_snapshot = (uint16_t)snap_n;
	return (uint16_t)snap_n;
}

/* Get All Alarms Next `seq`: class, instance and bitmap into body (32
 * bytes); -1 past the end of the snapshot. */
int alarm_get_next(uint16_t seq, uint8_t *body)
{
	struct alm *a;

	if (seq >= snap_n)
		return -1;
	nl_put16(body, snap[seq].cls);
	nl_put16(body + 2, snap[seq].inst);
	for (unsigned b = 0; b < ALM_BYTES; b++)
		body[4 + b] = snap[seq].bits[b];
	/* A notification sent since the copy was made is newer than it. */
	a = alm_find(snap[seq].cls, snap[seq].inst);
	if (a && !snap[seq].stale)
		alarm_told_by_upload(a, snap[seq].bits);
	return 0;
}

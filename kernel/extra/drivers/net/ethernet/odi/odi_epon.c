// SPDX-FileCopyrightText: 2026 The odi-oss contributors
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * odi_epon.c -- the PON port as an EPON ONU: what the kernel does between
 * the EPON MAC of the chip and oamd (src/epon).
 *
 * The MAC does MPCP by itself (odi_epon_hw.h). This file
 *
 *   - brings the MAC up as an EPON one: the epon verb replays the mode set
 *     and the MAC init of epon_init.bin, the eponsw verb the switch
 *     settings and the data path (odi_epon_init.h, odi_switch.c);
 *   - services the EPON interrupt source and watches the line: when the
 *     signal goes, every LLID entry is dropped before anyone is told, and
 *     when the MAC says a registration completed, the upstream data flows
 *     of that link are turned on;
 *   - takes the OAM frames the switch traps from the PON port and hands
 *     them to oamd, sends the ones oamd answers with, on the flow of their
 *     logical link, and tells oamd what happens to the line (uapi/epon.h);
 *   - reads the REGISTER frames of the OLT that reach the CPU: one with
 *     the Deregister flag drops LLID entry 0, one with the Nack flag is
 *     passed on, so that oamd stops asking for a while;
 *   - makes the driver calls oamd needs: an LLID entry, the registration
 *     request, FEC, a churning key, the OAM settings of the port, the
 *     laser off for a time.
 *
 * Every register sequence is the stock kernel's for the same job
 * (odi_epon_hw.h), and which event leads to which is the stock order. What
 * is ours: the interrupt is serviced in a work item, because the service
 * takes odi_switch_lock; and the work item also runs once a second and
 * looks at the line and at the LLID entries itself, so that a signal
 * change or a completed registration whose interrupt never arrived is
 * still acted on. No part of this has run on an EPON line
 * (docs/SWITCH.md, "EPON bring-up").
 *
 * The dying gasp. The stock daemon hands the kernel an Information OAMPDU
 * with the Dying Gasp flag once OAM discovery completes, and the kernel
 * queues it on a flow of its own (31). Whether the MAC holds that frame
 * until the power fails or sends it at once could not be read from the
 * firmware, and an OLT that is told an ONU is dying may take it off the
 * line. So a frame oamd hands down for that queue is dropped unless
 * epondg 1 was written (EPON_DYING_GASP=1, docs/SETTINGS.md).
 *
 * Locking. odi_switch_lock (odi_switch.c) covers every register sequence
 * and the state below, except the counters and the two flags the receive
 * hooks read. The receive hooks run in the NAPI poll of odi_nic and take
 * no lock: they copy a frame to the netlink socket or set a bit for the
 * work item.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/atomic.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/jiffies.h>
#include <linux/mutex.h>
#include <linux/printk.h>
#include <linux/proc_fs.h>
#include <linux/random.h>
#include <linux/ktime.h>
#include <linux/log2.h>
#include <linux/math64.h>
#include <linux/ratelimit.h>
#include <linux/seq_file.h>
#include <linux/skbuff.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>

#include "odi_board.h"
#include "odi_epon.h"
#include "odi_epon_hw.h"
#include "odi_epon_init.h"
#include "odi_gpon.h"
#include "odi_gpon_drv.h"
#include "odi_nic.h"
#include "odi_nic_hw.h"
#include "odi_replay_blob.h"
#include "odi_switch_api.h"
#include "odi_switch_dal.h"
#include "odi_switch_hw.h"
#include "odi_switch_reg.h"
#include "uapi/epon.h"

#define DRV_NAME "odi_epon"

#define ODI_EPON_PON_PORT	2U
/* Below the OMCI, IGMP and probe hooks of odi_omci.c: there is no place
 * above the first. The OMCI hook would take every frame of these two
 * kinds, because the chip traps them with the reason of an OMCI frame; it
 * asks odi_epon_boot() and lets them through on an EPON boot. The IGMP
 * hook is there only with igmpd, which an EPON boot never starts, and the
 * probe hook takes nothing.
 */
#define ODI_EPON_OAM_RXHOOK_PRIO	(INT_MAX - 4)
#define ODI_EPON_MPCP_RXHOOK_PRIO	(INT_MAX - 5)
#define ODI_EPON_WATCH_JIFFIES		HZ

/* ---- State, under odi_switch_lock ------------------------------------- */

static bool odi_epon_mode;	/* the epon verb ran */
static bool odi_epon_sw;	/* the eponsw verb ran; the hooks read it */
static bool odi_epon_on;	/* eponact; the hooks read it */
static bool odi_epon_dg;	/* epondg 1 */
static int odi_epon_los = -1;	/* the line as oamd was last told, -1 not yet */
static u8 odi_epon_flows;	/* bit n: the data flows of entry n are on */
static bool odi_epon_tx_held;	/* the laser is off for the OLT */
static bool odi_epon_data_hold;	/* epondata 0: data flows closed until opened */
static struct odi_epon_cdr_watch odi_epon_cdr;	/* light without sync, and since when */
static u32 odi_epon_reg_ts, odi_epon_dereg_ts;	/* MPCP time of the last REGISTER of each kind */
static u32 odi_epon_reg_ms, odi_epon_dereg_ms;	/* and when the CPU saw it, on its own clock */
static u64 odi_epon_req_ns;			/* the last registration request */

/* What the hooks and the interrupt leave for the work item. */
enum {
	ODI_EPON_PEND_IRQ,
	ODI_EPON_PEND_DEREGISTER,
	ODI_EPON_PEND_NACK,
	ODI_EPON_PEND_REC_FULL,
};
static unsigned long odi_epon_pending;

static void odi_epon_work_fn(struct work_struct *work);
static DECLARE_DELAYED_WORK(odi_epon_work, odi_epon_work_fn);

#define ODI_EPON_REC_GATE	'G'
#define ODI_EPON_REC_DISCOVERY	'D'
#define ODI_EPON_REC_REGISTER	'R'
#define ODI_EPON_REC_OAM_RX	'O'
#define ODI_EPON_REC_OAM_TX	'T'
#define ODI_EPON_REC_PROBE	'P'
#define ODI_EPON_REC_NOTE	'N'

enum {
	ODI_EPON_NOTE_REQUEST = 1,	/* a registration request to the MAC */
	ODI_EPON_NOTE_REGISTERED,	/* the driver saw the link registered */
	ODI_EPON_NOTE_DEREGISTERED,	/* the driver dropped the link */
	ODI_EPON_NOTE_LOS,
	ODI_EPON_NOTE_SIGNAL,
	ODI_EPON_NOTE_DRAINED,		/* the queues of the link emptied: how long it took */
};

static void odi_epon_rec_note(u8 which, u16 value);
static void odi_epon_tx_power_fn(struct work_struct *work);
static DECLARE_DELAYED_WORK(odi_epon_tx_power_work, odi_epon_tx_power_fn);

static atomic_t odi_epon_cnt_irq = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_oam_rx = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_oam_rx_drop = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_oam_tx = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_oam_tx_drop = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_dg_queued = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_dg_dropped = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_gate = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_register = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_register_other = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_mpcp_other = ATOMIC_INIT(0);
static atomic_t odi_epon_cnt_rx_other = ATOMIC_INIT(0);
static u16 odi_epon_rx_other_type;	/* the EtherType of the last of them */
static u8 odi_epon_register_flags;	/* of the last REGISTER that reached the CPU */
static u32 odi_epon_cnt_reg_req;
static u32 odi_epon_cnt_reg_done;
static u32 odi_epon_cnt_reg_failed;
static u32 odi_epon_cnt_los;
static u32 odi_epon_cnt_deregister;
static u32 odi_epon_cnt_nack;
static u32 odi_epon_cnt_polled;	/* found by the watch, not by the interrupt */
static u32 odi_epon_cnt_drain_failed;	/* queue drains that did not finish */
static u32 odi_epon_cnt_events;
static u32 odi_epon_cnt_event_drop;

/* A line on the serial console holds the CPU for as long as its
 * characters take to leave, some tens of milliseconds, and it holds it
 * wherever the line was written, the receive path included. The OLT does
 * not wait: what is said while a link comes up or goes goes to the kernel
 * log alone (dmesg), at the level the console does not print.
 */
#define epon_quiet(fmt, ...)	printk(KERN_DEBUG DRV_NAME ": " fmt, ##__VA_ARGS__)

bool odi_epon_boot(void)
{
	return READ_ONCE(odi_epon_sw);
}

static void odi_epon_udelay(uint32_t usecs)
{
	udelay(usecs);
}

/* The waits of the mode set are tens of milliseconds: slept. */
static void odi_epon_init_delay(uint32_t usecs)
{
	if (usecs < 1000U)
		udelay(usecs);
	else
		usleep_range(usecs, usecs + usecs / 4U);
}

static bool odi_epon_laser_on(void)
{
	struct odi_board_laser l;

	odi_board_laser_get(&l);
	return l.laser_on && !l.emergency_stop;
}

/* ---- Events to oamd ---------------------------------------------------- */

struct odi_epon_evq {
	u8 ev[2U * ODI_EPON_LLIDS + 4U][2];	/* event, LLID index */
	unsigned int n;
};

static void odi_epon_evq_push(struct odi_epon_evq *q, u8 ev, u8 idx)
{
	if (q->n < ARRAY_SIZE(q->ev)) {
		q->ev[q->n][0] = ev;
		q->ev[q->n][1] = idx;
		q->n++;
	}
}

/* Without odi_switch_lock: a full socket must not hold the switch. */
static void odi_epon_evq_send(const struct odi_epon_evq *q)
{
	unsigned int i;

	for (i = 0; i < q->n; i++) {
		const u8 prefix[ODI_EPON_RX_PREFIX] = {
			ODI_EPON_RX_EVENT, q->ev[i][1], q->ev[i][0], 0,
		};
		int rc = odi_omci_deliver(ODI_EPON_REDIRECT_TYPE, prefix, NULL, 0, GFP_KERNEL);

		/* Counted without the lock: one work item, one writer. */
		if (rc)
			odi_epon_cnt_event_drop++;
		else
			odi_epon_cnt_events++;
	}
}

/* ---- The line, under odi_switch_lock ---------------------------------- */

/* What the receiver state word says, for a log line: which of the two
 * kinds of no signal this is decides where to look (docs/EPON.md).
 */
static const char *odi_epon_rx_text(const struct odi_epon_rx_state *rx)
{
	if (rx->detect)
		return rx->sync ? "light, in sync" : "light, not in sync";
	return rx->sync ? "in sync without signal detect" : "no signal detect";
}

static void odi_epon_line_los(struct odi_epon_evq *q, int los)
{
	if (los) {
		odi_epon_flows = 0;
		odi_epon_cnt_los++;
	}
	if (odi_epon_los != los) {
		struct odi_epon_rx_state rx;

		odi_epon_rec_note(los ? ODI_EPON_NOTE_LOS : ODI_EPON_NOTE_SIGNAL, 0);
		odi_epon_hw_rx_state(&rx);
		pr_info(DRV_NAME ": %s (receiver state 0x%03x: %s)\n",
			los ? "loss of signal, every LLID entry dropped" : "signal",
			rx.state, odi_epon_rx_text(&rx));
	}
	odi_epon_los = los;
	odi_epon_evq_push(q, los ? ODI_EPON_EV_LOS : ODI_EPON_EV_SIGNAL, 0);
}

/* A receiver that sees light and does not sync is reset, every 2 s for as
 * long as that lasts (odi_epon_hw.h). Logged at the first reset and then
 * at every doubling of their number: a stick on a fibre that carries
 * something else than EPON resets for ever, and the log is a ring.
 */
static void odi_epon_line_cdr(void)
{
	struct odi_epon_rx_state rx;

	if (!odi_epon_hw_cdr_watch(&odi_epon_cdr, (u32)ktime_to_ms(ktime_get()),
				   odi_epon_init_delay, &rx))
		return;
	if (is_power_of_2(odi_epon_cdr.resets))
		pr_info(DRV_NAME ": light and no sync for %u s (receiver state 0x%03x): clock recovery reset, %u so far\n",
			ODI_EPON_CDR_PERIOD_MS / 1000U, rx.state, odi_epon_cdr.resets);
}

/* The MAC's own counters of link 0 and of discovery (odi_epon_hw.h), read
 * at a registration and again when the link goes: what the MAC did in
 * between is the difference, and on a line where the OLT lets go of the
 * ONU it is the only account there is of the MPCP side.
 */
struct odi_epon_mac_snap {
	u32 llid[3];
	u32 mpcp[3];
	u32 irq;
	u32 qtx[ODI_EPON_CNT_QTX_WORDS];	/* frames sent upstream, a queue */
	u32 reg_req, reg_ack;			/* REGISTER_REQ, REGISTER_ACK sent */
	u32 sync_time, laser_time, drift, err2;
};

static struct odi_epon_mac_snap odi_epon_snap_reg;

static void odi_epon_mac_snap(struct odi_epon_mac_snap *m)
{
	m->llid[0] = odi_reg_read(ODI_EPON_CNT_LLID_A(0));
	m->llid[1] = odi_reg_read(ODI_EPON_CNT_LLID_B(0));
	m->llid[2] = odi_reg_read(ODI_EPON_CNT_LLID_C(0));
	m->mpcp[0] = odi_reg_read(ODI_EPON_CNT_MPCP0_OFF);
	m->mpcp[1] = odi_reg_read(ODI_EPON_CNT_MPCP1_OFF);
	m->mpcp[2] = odi_reg_read(ODI_EPON_CNT_MPCP2_OFF);
	m->irq = odi_reg_read(ODI_EPON_IRQ_OFF);
	{
		unsigned int i;

		for (i = 0; i < ODI_EPON_CNT_QTX_WORDS; i++)
			m->qtx[i] = odi_reg_read(ODI_EPON_CNT_QTX_OFF + 4U * i);
	}
	m->reg_req = odi_reg_read(ODI_EPON_CNT_REG_REQ_OFF);
	m->reg_ack = odi_reg_read(ODI_EPON_CNT_REG_ACK_OFF);
	m->sync_time = odi_reg_read(ODI_EPON_SYNC_TIME_OFF);
	m->laser_time = odi_reg_read(ODI_EPON_LASER_TIME_OFF);
	m->drift = odi_reg_read(ODI_EPON_DRIFT_DBG_OFF);
	m->err2 = odi_reg_read(ODI_EPON_ERR2_OFF);
}

static void odi_epon_mac_snap_log(const char *when)
{
	struct odi_epon_mac_snap now;

	odi_epon_mac_snap(&now);
	epon_quiet("MAC counters %s: link 0 %u %u %u (at the registration %u %u %u), discovery %u %u %u (%u %u %u), interrupt word 0x%08x (0x%08x)\n",
		   when, now.llid[0], now.llid[1], now.llid[2],
		odi_epon_snap_reg.llid[0], odi_epon_snap_reg.llid[1], odi_epon_snap_reg.llid[2],
		now.mpcp[0], now.mpcp[1], now.mpcp[2],
		odi_epon_snap_reg.mpcp[0], odi_epon_snap_reg.mpcp[1], odi_epon_snap_reg.mpcp[2],
		now.irq, odi_epon_snap_reg.irq);
	epon_quiet("MAC counters %s: frames sent upstream by queue %u %u %u %u %u %u %u %u %u %u (at the registration %u %u %u %u %u %u %u %u %u %u), REGISTER_REQ %u (%u), REGISTER_ACK %u (%u), sync time 0x%08x, laser time 0x%08x, drift 0x%08x, errors 0x%08x\n",
		when, now.qtx[0], now.qtx[1], now.qtx[2], now.qtx[3], now.qtx[4], now.qtx[5],
		now.qtx[6], now.qtx[7], now.qtx[8], now.qtx[9],
		odi_epon_snap_reg.qtx[0], odi_epon_snap_reg.qtx[1], odi_epon_snap_reg.qtx[2],
		odi_epon_snap_reg.qtx[3], odi_epon_snap_reg.qtx[4], odi_epon_snap_reg.qtx[5],
		odi_epon_snap_reg.qtx[6], odi_epon_snap_reg.qtx[7], odi_epon_snap_reg.qtx[8],
		odi_epon_snap_reg.qtx[9],
		now.reg_req, odi_epon_snap_reg.reg_req, now.reg_ack, odi_epon_snap_reg.reg_ack,
		now.sync_time, now.laser_time, now.drift, now.err2);
}

/* ---- The record of the line -------------------------------------------- */

/* What went over the line, in the order the CPU saw it: every GATE (the MAC
 * hands the CPU a copy of each while the record has room), every REGISTER,
 * every OAMPDU in either direction, and what this driver made of them. It
 * is what tells why an OLT lets go of this ONU: what it granted and when,
 * whether its grants followed what this ONU had to send, and what the last
 * thing was before it deregistered. /proc/odi_epon/gates shows it.
 *
 * The record is the first ODI_EPON_RECS things after the activation, or
 * after a write to that file: a link that fails does so in its first
 * second, and one that works should not pay for a copy of every GATE for
 * longer than that. Full, the copies stop. An ONU nobody registers would
 * fill it with the discovery GATE of every second and the request that
 * answers it, so of those only the first few in a row are kept.
 */
#define ODI_EPON_RECS		448U
#define ODI_EPON_REC_IDLE_RUN	6U

struct odi_epon_rec {
	u32 us;		/* since the first record */
	u32 local;	/* the MPCP time of the MAC when the CPU got here */
	u32 ts;		/* GATE, REGISTER: the timestamp of the frame */
	u32 start[4];	/* GATE: the grants. OAM: the first four bytes of the PDU */
	u16 len[4];
	u16 reports;	/* REPORTs the MAC sent on link 0 so far */
	u16 sent;	/* frames it sent upstream from its queues so far */
	u8 acks;	/* REGISTER_ACKs it sent so far */
	u16 a;		/* sync time; OAM: the frame length; note: a value */
	u16 b;		/* REGISTER: the LLID; OAM: the flags */
	u8 kind;
	u8 flags;	/* GATE: grants and flags; REGISTER: the flags */
	u8 c;		/* GATE: grants read; REGISTER: pending grants; OAM: the code; note: which */
};

static struct odi_epon_rec odi_epon_recs[ODI_EPON_RECS];
static unsigned int odi_epon_rec_n;
static unsigned int odi_epon_rec_idle;	/* discovery GATEs and requests in a row */
static u64 odi_epon_rec_t0;
static bool odi_epon_rec_trap;		/* the MAC copies GATEs to the CPU */
static DEFINE_SPINLOCK(odi_epon_rec_lock);

/* From the receive hooks, the transmit path and the work item alike. A
 * dozen register reads and a copy; never waits.
 */
static void odi_epon_rec_put(struct odi_epon_rec *r)
{
	bool idle = r->kind == ODI_EPON_REC_DISCOVERY ||
		    (r->kind == ODI_EPON_REC_NOTE && r->c == ODI_EPON_NOTE_REQUEST);
	bool full = false;
	unsigned long fl;
	u32 i, sent;
	u64 now;

	if (READ_ONCE(odi_epon_rec_n) >= ODI_EPON_RECS)
		return;
	r->local = odi_reg_read(ODI_EPON_LOCAL_TIME_OFF);
	r->reports = (u16)odi_reg_read(ODI_EPON_CNT_LLID_A(0));
	r->acks = (u8)odi_reg_read(ODI_EPON_CNT_REG_ACK_OFF);
	for (i = 0, sent = 0; i < ODI_EPON_CNT_QTX_WORDS; i++)
		sent += odi_reg_read(ODI_EPON_CNT_QTX_OFF + 4U * i);
	r->sent = (u16)sent;
	now = ktime_get_ns();
	spin_lock_irqsave(&odi_epon_rec_lock, fl);
	if (odi_epon_rec_n < ODI_EPON_RECS && (!idle || odi_epon_rec_idle < ODI_EPON_REC_IDLE_RUN)) {
		if (!odi_epon_rec_n)
			odi_epon_rec_t0 = now;
		r->us = (u32)div_u64(now - odi_epon_rec_t0, 1000U);
		odi_epon_recs[odi_epon_rec_n] = *r;
		WRITE_ONCE(odi_epon_rec_n, odi_epon_rec_n + 1U);
		odi_epon_rec_idle = idle ? odi_epon_rec_idle + 1U : 0U;
		full = odi_epon_rec_n == ODI_EPON_RECS;
	}
	spin_unlock_irqrestore(&odi_epon_rec_lock, fl);
	if (full) {
		/* The copies stop where the lock of the registers is held. */
		set_bit(ODI_EPON_PEND_REC_FULL, &odi_epon_pending);
		mod_delayed_work(system_wq, &odi_epon_work, 0);
	}
}

static void odi_epon_rec_note(u8 which, u16 value)
{
	struct odi_epon_rec r = { .kind = ODI_EPON_REC_NOTE, .c = which, .a = value };

	odi_epon_rec_put(&r);
}

/* A GATE: the timestamp, a byte of flags (2:0 the number of grants, bit 3
 * discovery, bit 4 and up a REPORT asked for in grant 1 and up), then a
 * start time and a length a grant, and behind the one grant of a discovery
 * GATE the sync time.
 */
static void odi_epon_rec_gate(const u8 *d, unsigned int len)
{
	struct odi_epon_rec r = { 0 };
	unsigned int i, n, off = 21;

	if (len < 21U)
		return;
	r.ts = get_unaligned_be32(d + 16);
	r.flags = d[20];
	r.kind = (d[20] & 0x08U) ? ODI_EPON_REC_DISCOVERY : ODI_EPON_REC_GATE;
	n = min_t(unsigned int, d[20] & 7U, 4U);
	for (i = 0; i < n && off + 6U <= len; i++, off += 6U) {
		r.start[i] = get_unaligned_be32(d + off);
		r.len[i] = get_unaligned_be16(d + off + 4U);
	}
	r.c = (u8)i;
	if (r.kind == ODI_EPON_REC_DISCOVERY && off + 2U <= len)
		r.a = get_unaligned_be16(d + off);
	odi_epon_rec_put(&r);
}

static void odi_epon_rec_oam(u8 kind, const u8 *d, unsigned int len)
{
	struct odi_epon_rec r = { .kind = kind, .a = (u16)len };

	if (len < 18U)
		return;
	r.b = get_unaligned_be16(d + 15);
	r.c = d[17];
	if (len >= 22U)
		r.start[0] = get_unaligned_be32(d + 18);
	odi_epon_rec_put(&r);
}

/* Under odi_switch_lock. */
static void odi_epon_rec_trap_set(bool on)
{
	odi_epon_hw_gate_trap(on);
	odi_epon_rec_trap = on;
}

/* What waits in the upstream queues of a link that is not registered is
 * not for the OLT. Seen on a line: a frame was added to the first queue for
 * every discovery GATE that came while no registration was asked for, and
 * the first grant with room carried them all to the OLT in front of
 * everything else, two or three on a stick that registers at once, eighteen
 * on one left waiting for twenty seconds; and an OAMPDU the OLT never
 * granted left in the discovery window after the deregistration. The OLT
 * of that line let go of the link a tenth of a second later. So the queues
 * are emptied when a registration is asked for and again when it is done,
 * before the first REPORT can announce what they hold.
 *
 * Under odi_switch_lock. Bounded: a drain that does not finish is given up
 * on by odi_sw_ponq_queue_drain().
 */
static void odi_epon_queues_empty(unsigned int idx)
{
	u32 first = odi_epon_llid_data_flow(idx), i;
	u64 t0 = ktime_get_ns();
	unsigned int failed = 0;

	if (idx & 1U)
		return;
	for (i = 0; i < ODI_EPON_LLID_DATA_FLOWS + 2U; i++)
		if (odi_sw_ponq_queue_drain(first + i))
			failed++;
	odi_epon_rec_note(ODI_EPON_NOTE_DRAINED,
			  (u16)min_t(u64, div_u64(ktime_get_ns() - t0, 1000U), 0xffffU));
	if (failed)
		odi_epon_cnt_drain_failed += failed;
}

static void odi_epon_line_registered(struct odi_epon_evq *q, unsigned int idx)
{
	struct odi_epon_llid e = { .idx = (u8)idx };

	odi_epon_hw_llid_get(&e);
	odi_epon_flows |= (u8)(1U << idx);
	odi_epon_cnt_reg_done++;
	odi_epon_mac_snap(&odi_epon_snap_reg);
	epon_quiet("registered, LLID entry %u, LLID 0x%04x\n", idx, e.llid);
	odi_epon_rec_note(ODI_EPON_NOTE_REGISTERED, e.llid);
	odi_epon_evq_push(q, ODI_EPON_EV_REGISTERED, (u8)idx);
}

/* What the interrupt would have said, read from the hardware instead: the
 * signal, and for every even LLID entry whether the MAC holds it
 * registered against whether its flows are on.
 */
static void odi_epon_line_watch(struct odi_epon_evq *q)
{
	unsigned int idx;
	int los = odi_epon_hw_los();

	if (los != odi_epon_los) {
		los = odi_epon_hw_los_debounced(odi_epon_udelay);
		if (los != odi_epon_los) {
			if (odi_epon_los >= 0)
				odi_epon_cnt_polled++;
			if (los)
				odi_epon_hw_los_drop();
			odi_epon_line_los(q, los);
		}
	}
	odi_epon_line_cdr();
	if (los)
		return;
	for (idx = 0; idx < ODI_EPON_LLIDS; idx += 2U) {
		struct odi_epon_llid e = { .idx = (u8)idx };
		u8 bit = (u8)(1U << idx);

		odi_epon_hw_llid_get(&e);
		if (e.valid && !(odi_epon_flows & bit)) {
			odi_epon_cnt_polled++;
			if (!odi_epon_data_hold)
				odi_epon_hw_llid_flows(idx, 1);
			odi_epon_line_registered(q, idx);
		} else if (!e.valid && (odi_epon_flows & bit)) {
			/* The MAC dropped the link by itself. */
			odi_epon_cnt_polled++;
			odi_epon_hw_llid_flows(idx, 0);
			odi_epon_flows &= (u8)~bit;
			pr_info(DRV_NAME ": LLID entry %u no longer registered\n", idx);
			odi_epon_evq_push(q, ODI_EPON_EV_DEREGISTERED, (u8)idx);
		}
	}
}

static void odi_epon_work_fn(struct work_struct *work)
{
	struct odi_epon_evq q = { .n = 0 };
	unsigned long bits = xchg(&odi_epon_pending, 0);
	bool irq = bits & BIT(ODI_EPON_PEND_IRQ);
	bool on;

	(void)work;
	mutex_lock(&odi_switch_lock);
	on = odi_epon_on;
	if (on) {
		if (irq) {
			struct odi_epon_irq_events ev;

			/* Held, the data flows of the link stay closed when
			 * it registers. Opened and closed again a moment
			 * later they let through what the host had sent
			 * while there was no link: seen on a line, three
			 * frames in the first grants.
			 */
			odi_epon_hw_irq_service(&ev, !odi_epon_data_hold, odi_epon_udelay);
			if (ev.registered)
				odi_epon_queues_empty(ev.reg_idx);
			if (ev.reg_failed)
				odi_epon_cnt_reg_failed++;
			if (ev.registered && !(ev.reg_idx & 1U))
				odi_epon_line_registered(&q, ev.reg_idx);
			if (ev.los_changed)
				odi_epon_line_los(&q, ev.los);
		}
		if (bits & BIT(ODI_EPON_PEND_DEREGISTER)) {
			struct odi_epon_llid e = { .idx = 0 };

			odi_epon_mac_snap_log("at the deregistration");
			odi_epon_rec_note(ODI_EPON_NOTE_DEREGISTERED, 0);
			epon_quiet("the record of the line holds %u entries (cat /proc/odi_epon/gates)\n",
				   READ_ONCE(odi_epon_rec_n));
			odi_epon_hw_llid_get(&e);
			e.valid = 0;
			e.llid = ODI_EPON_LLID_NONE;
			(void)odi_epon_hw_llid_set(&e);
			odi_epon_flows &= (u8)~1U;
			odi_epon_cnt_deregister++;
			pr_info(DRV_NAME ": deregistered by the OLT %u ms after it registered the link, LLID entry 0 dropped\n",
				odi_epon_hw_span_ms(READ_ONCE(odi_epon_reg_ts),
						    READ_ONCE(odi_epon_dereg_ts),
						    READ_ONCE(odi_epon_dereg_ms) -
						    READ_ONCE(odi_epon_reg_ms)));
			odi_epon_evq_push(&q, ODI_EPON_EV_DEREGISTERED, 0);
		}
		if ((bits & BIT(ODI_EPON_PEND_REC_FULL)) && odi_epon_rec_trap)
			odi_epon_rec_trap_set(false);
		if (bits & BIT(ODI_EPON_PEND_NACK)) {
			odi_epon_cnt_nack++;
			pr_info(DRV_NAME ": registration refused by the OLT\n");
			odi_epon_evq_push(&q, ODI_EPON_EV_REFUSED, 0);
		}
		odi_epon_line_watch(&q);
	}
	mutex_unlock(&odi_switch_lock);

	odi_epon_evq_send(&q);

	if (irq) {
		/* Serviced: the latched status cleared, then the source
		 * unmasked, the order of the stock handler. A source masked
		 * by epondeact stays masked.
		 */
		odi_gpon_chip_irq_ack(ODI_SW_CHIP_IRQ_ENABLE_EPON);
		if (on)
			odi_gpon_chip_irq_source(ODI_SW_CHIP_IRQ_ENABLE_EPON, true);
	}
	if (on)
		schedule_delayed_work(&odi_epon_work, ODI_EPON_WATCH_JIFFIES);
}

void odi_epon_irq(void)
{
	odi_gpon_chip_irq_source(ODI_SW_CHIP_IRQ_ENABLE_EPON, false);
	atomic_inc(&odi_epon_cnt_irq);
	set_bit(ODI_EPON_PEND_IRQ, &odi_epon_pending);
	mod_delayed_work(system_wq, &odi_epon_work, 0);
}

/* ---- RX: OAM from the PON port to oamd -------------------------------- */

static DEFINE_RATELIMIT_STATE(odi_epon_rx_rl, 5 * HZ, 3);
static DEFINE_RATELIMIT_STATE(odi_epon_register_rl, 10 * HZ, 8);

static int odi_epon_oam_rxhook(struct sk_buff *skb, const struct odi_rx_words *rx)
{
	const u8 *d = skb->data;
	u8 prefix[ODI_EPON_RX_PREFIX] = { ODI_EPON_RX_OAM, 0, 0, 0 };
	unsigned int idx;
	int rc;

	if (!READ_ONCE(odi_epon_sw))
		return ODI_RXHOOK_CONTINUE;
	/* The slow protocols EtherType and the OAM subtype. No tag: an
	 * OAMPDU has none.
	 */
	if (skb->len < 18U || d[12] != 0x88 || d[13] != 0x09 || d[14] != 0x03)
		return ODI_RXHOOK_CONTINUE;
	if (skb->len > ODI_EPON_FRAME_MAX) {
		atomic_inc(&odi_epon_cnt_oam_rx_drop);
		return ODI_RXHOOK_STOP;
	}
	/* The low four bits of the stream field name the LLID entry the
	 * frame matched. The stock driver hands 8, 10 and 11 to entry 0; so
	 * does this, with every other value past the table.
	 */
	idx = (rx->opts2 >> ODI_RXD_GEM_SHIFT) & 0xfU;
	if (idx >= ODI_EPON_LLIDS)
		idx = 0;
	prefix[1] = (u8)idx;

	rc = odi_omci_deliver(ODI_EPON_REDIRECT_TYPE, prefix, d, skb->len, GFP_ATOMIC);
	if (rc) {
		atomic_inc(&odi_epon_cnt_oam_rx_drop);
		if (__ratelimit(&odi_epon_rx_rl))
			pr_info(DRV_NAME ": OAM frame not delivered (%d)%s\n", rc,
				rc == -ENOENT ? ": oamd is not registered" : "");
	} else {
		atomic_inc(&odi_epon_cnt_oam_rx);
	}
	odi_epon_rec_oam(ODI_EPON_REC_OAM_RX, d, skb->len);
	return ODI_RXHOOK_STOP;
}

/* ---- RX: MPCP frames that reach the CPU -------------------------------- */

static int odi_epon_mpcp_rxhook(struct sk_buff *skb, const struct odi_rx_words *rx)
{
	static const u8 mac_control[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x01 };
	const u8 *d = skb->data;
	struct odi_epon_llid e = { .idx = 0 };

	(void)rx;
	if (!READ_ONCE(odi_epon_sw))
		return ODI_RXHOOK_CONTINUE;
	/* MAC Control, opcode in bytes 14 and 15. Anything else that got
	 * this far is no frame this driver knows: the NIC drops it, as it
	 * drops everything from the PON port nobody took, and what kind it
	 * was is kept for the status, because on a line that does not come
	 * up the frames nobody expected are worth knowing.
	 */
	if (skb->len < 16U || d[12] != 0x88 || d[13] != 0x08 || d[14] != 0x00) {
		atomic_inc(&odi_epon_cnt_rx_other);
		if (skb->len >= 14U)
			WRITE_ONCE(odi_epon_rx_other_type, (u16)((d[12] << 8) | d[13]));
		return ODI_RXHOOK_CONTINUE;
	}
	if (d[15] == 0x02) {		/* GATE: the MAC answered it already */
		atomic_inc(&odi_epon_cnt_gate);
		odi_epon_rec_gate(d, skb->len);
		return ODI_RXHOOK_STOP;
	}
	if (d[15] != 0x05) {		/* not a REGISTER either */
		atomic_inc(&odi_epon_cnt_mpcp_other);
		return ODI_RXHOOK_CONTINUE;
	}
	atomic_inc(&odi_epon_cnt_register);
	if (skb->len >= 26U) {
		struct odi_epon_rec r = {
			.kind = ODI_EPON_REC_REGISTER, .ts = get_unaligned_be32(d + 16),
			.b = get_unaligned_be16(d + 20), .flags = d[22],
			.a = get_unaligned_be16(d + 23), .c = d[25],
		};

		odi_epon_rec_put(&r);
		WRITE_ONCE(odi_epon_register_flags, d[22]);
		/* A handful a boot: each is worth a line. */
		if (__ratelimit(&odi_epon_register_rl))
			epon_quiet("REGISTER to %pM: LLID 0x%04x, flags %u (1 again, 2 deregister, 3 registered, 4 refused), sync time %u, pending grants %u\n",
				   d, (d[20] << 8) | d[21], d[22], (d[23] << 8) | d[24], d[25]);
		/* How long the link lasted is counted on the clock of the
		 * OLT, between its two frames: the CPU sees them late. That
		 * clock goes round in 68.7 s, so the clock of the CPU is
		 * kept too, for the turns.
		 */
		if (d[22] == 0x03) {
			WRITE_ONCE(odi_epon_reg_ts, r.ts);
			WRITE_ONCE(odi_epon_reg_ms, (u32)ktime_to_ms(ktime_get()));
		} else if (d[22] == 0x02) {
			WRITE_ONCE(odi_epon_dereg_ts, r.ts);
			WRITE_ONCE(odi_epon_dereg_ms, (u32)ktime_to_ms(ktime_get()));
		}
	}
	if (skb->len < 23U || !READ_ONCE(odi_epon_on))
		return ODI_RXHOOK_STOP;
	/* For this ONU: sent to the MAC Control address or to the address
	 * of LLID entry 0. Three register reads, no sequence: no lock.
	 */
	odi_epon_hw_llid_get(&e);
	if (memcmp(d, mac_control, 6) && memcmp(d, e.mac, 6)) {
		atomic_inc(&odi_epon_cnt_register_other);
		return ODI_RXHOOK_STOP;
	}
	/* The flags byte: 2 Deregister, 4 Nack. The MAC handles the rest. */
	if (d[22] == 0x02)
		set_bit(ODI_EPON_PEND_DEREGISTER, &odi_epon_pending);
	else if (d[22] == 0x04)
		set_bit(ODI_EPON_PEND_NACK, &odi_epon_pending);
	else
		return ODI_RXHOOK_STOP;
	mod_delayed_work(system_wq, &odi_epon_work, 0);
	return ODI_RXHOOK_STOP;
}

/* ---- TX: oamd to the PON port ------------------------------------------ */

/* The descriptor words of a stock OAM frame: the port mask honoured and
 * the frame kept as it is, CPU priority 7, the PON port, the OAM flow of
 * the link. The dying gasp frame has neither the keep bit nor a priority,
 * and its own flow. Both carry bit 1 of the third word, as every stock
 * transmit with a port mask does.
 */
#define ODI_EPON_TX_OAM_OPTS1	(ODI_TXD_BIT25 | ODI_TXD_PORT_SEL)
#define ODI_EPON_TX_OAM_OPTS2	(ODI_TXD_TAGGED | ODI_TXD_SET_PRI | (7U << ODI_TXD_TPRI_SHIFT))
#define ODI_EPON_TX_DG_OPTS1	ODI_TXD_PORT_SEL
#define ODI_EPON_TX_DG_OPTS2	ODI_TXD_TAGGED
#define ODI_EPON_TX_OPTS3_KEEP	(1U << 1)

static u32 odi_epon_tx_opts3(u32 flow)
{
	return ((1U << ODI_EPON_PON_PORT) << ODI_TXD_PORTS_SHIFT) |
	       ((flow & ODI_TXD_GEM_MASK) << ODI_TXD_GEM_SHIFT) | ODI_EPON_TX_OPTS3_KEEP;
}

static DEFINE_RATELIMIT_STATE(odi_epon_tx_rl, 5 * HZ, 3);

/* ---- A probe of the upstream path. "probe <count> <ms>" written to
 * /proc/odi_epon/gates makes the driver send the first OAMPDU oamd sends on
 * the next link <count> times more, <ms> apart. An OAMPDU repeated says
 * nothing new to the OLT; in the record of the line it shows whether a
 * frame queued at that moment is granted and leaves, which is the question
 * when frames of a link stop leaving and nothing says why.
 */
static void odi_epon_probe_fn(struct work_struct *work);
static DECLARE_DELAYED_WORK(odi_epon_probe_work, odi_epon_probe_fn);
static DEFINE_SPINLOCK(odi_epon_probe_lock);
static u8 odi_epon_probe_frame[ODI_EPON_FRAME_MAX];
static u32 odi_epon_probe_len;
static u8 odi_epon_probe_idx;
static u32 odi_epon_probe_count, odi_epon_probe_ms;	/* as asked for */
static u32 odi_epon_probe_left;

static int odi_epon_tx_oam(const u8 *frame, u32 flen, u8 idx)
{
	struct odi_tx_words ti = {
		.opts1 = ODI_EPON_TX_OAM_OPTS1,
		.opts2 = ODI_EPON_TX_OAM_OPTS2,
		.opts3 = odi_epon_tx_opts3(odi_epon_llid_oam_flow(idx)),
	};

	return odi_nic_tx_words(frame, (unsigned short)flen, &ti);
}

static void odi_epon_probe_fn(struct work_struct *work)
{
	/* The work item is the only one that sends from here: no stack for
	 * a frame.
	 */
	static u8 frame[ODI_EPON_FRAME_MAX];
	unsigned long fl;
	u32 len, left, ms;
	u8 idx;

	(void)work;
	spin_lock_irqsave(&odi_epon_probe_lock, fl);
	len = odi_epon_probe_len;
	idx = odi_epon_probe_idx;
	left = odi_epon_probe_left;
	ms = odi_epon_probe_ms;
	if (left)
		odi_epon_probe_left = left - 1U;
	memcpy(frame, odi_epon_probe_frame, len);
	spin_unlock_irqrestore(&odi_epon_probe_lock, fl);
	if (!left || !len || !READ_ONCE(odi_epon_on))
		return;
	if (!odi_epon_tx_oam(frame, len, idx))
		odi_epon_rec_oam(ODI_EPON_REC_PROBE, frame, len);
	if (left > 1U)
		schedule_delayed_work(&odi_epon_probe_work, msecs_to_jiffies(ms));
}

/* The first OAMPDU of a link, kept for the probe, which starts with it. */
static void odi_epon_probe_first(const u8 *frame, u32 flen, u8 idx)
{
	unsigned long fl;
	bool start = false;

	spin_lock_irqsave(&odi_epon_probe_lock, fl);
	if (odi_epon_probe_count && !odi_epon_probe_len) {
		memcpy(odi_epon_probe_frame, frame, flen);
		odi_epon_probe_len = flen;
		odi_epon_probe_idx = idx;
		odi_epon_probe_left = odi_epon_probe_count;
		start = true;
	}
	spin_unlock_irqrestore(&odi_epon_probe_lock, fl);
	if (start)
		schedule_delayed_work(&odi_epon_probe_work,
				      msecs_to_jiffies(READ_ONCE(odi_epon_probe_ms)));
}

void odi_epon_nl_send(const u8 *p, u32 len)
{
	const u8 *frame;
	u32 flen;
	int rc;

	if (len < ODI_EPON_TX_PREFIX + 18U || len > ODI_EPON_TX_PREFIX + ODI_EPON_FRAME_MAX ||
	    !READ_ONCE(odi_epon_on)) {
		atomic_inc(&odi_epon_cnt_oam_tx_drop);
		return;
	}
	frame = p + ODI_EPON_TX_PREFIX;
	flen = len - ODI_EPON_TX_PREFIX;
	/* Nothing but an OAMPDU leaves by this door. */
	if (frame[12] != 0x88 || frame[13] != 0x09 || frame[14] != 0x03 ||
	    p[1] >= ODI_EPON_LLIDS) {
		atomic_inc(&odi_epon_cnt_oam_tx_drop);
		return;
	}

	if (p[0] == ODI_EPON_TX_OAM) {
		rc = odi_epon_tx_oam(frame, flen, p[1]);
	} else if (p[0] == ODI_EPON_TX_DYING_GASP) {
		struct odi_tx_words ti = {
			.opts1 = ODI_EPON_TX_DG_OPTS1,
			.opts2 = ODI_EPON_TX_DG_OPTS2,
			.opts3 = odi_epon_tx_opts3(ODI_EPON_DYING_GASP_FLOW),
		};

		if (!READ_ONCE(odi_epon_dg)) {
			atomic_inc(&odi_epon_cnt_dg_dropped);
			return;
		}
		rc = odi_nic_tx_words(frame, (unsigned short)flen, &ti);
	} else {
		atomic_inc(&odi_epon_cnt_oam_tx_drop);
		return;
	}

	if (rc) {
		atomic_inc(&odi_epon_cnt_oam_tx_drop);
		if (__ratelimit(&odi_epon_tx_rl))
			pr_info(DRV_NAME ": OAM frame, odi_nic_tx_words failed\n");
	} else if (p[0] == ODI_EPON_TX_DYING_GASP) {
		atomic_inc(&odi_epon_cnt_dg_queued);
	} else {
		atomic_inc(&odi_epon_cnt_oam_tx);
		odi_epon_rec_oam(ODI_EPON_REC_OAM_TX, frame, flen);
		odi_epon_probe_first(frame, flen, p[1]);
	}
}

/* ---- The laser off for the OLT ---------------------------------------- */

static void odi_epon_tx_power_fn(struct work_struct *work)
{
	(void)work;
	mutex_lock(&odi_switch_lock);
	if (odi_epon_tx_held) {
		odi_epon_tx_held = false;
		odi_board_tx_disable(0);
		pr_info(DRV_NAME ": laser on again, the time the OLT asked for is over\n");
	}
	mutex_unlock(&odi_switch_lock);
}

/* 0: on again; 0xffff: off until a 0; else off for that many seconds.
 * odi_board_tx_disable() touches the line only once the laser verb lit
 * the laser, so this can never light one the boot left off.
 */
static int odi_epon_tx_power(u32 seconds)
{
	if (seconds > 0xffffU)
		return -EINVAL;
	/* Not cancel_delayed_work_sync(): its function takes the lock held
	 * here. A run that slips through finds the flag as this leaves it.
	 */
	cancel_delayed_work(&odi_epon_tx_power_work);
	if (seconds == 0) {
		if (odi_epon_tx_held) {
			odi_epon_tx_held = false;
			odi_board_tx_disable(0);
			pr_info(DRV_NAME ": laser on again, by the OLT\n");
		}
		return 0;
	}
	odi_epon_tx_held = true;
	odi_board_tx_disable(1);
	if (seconds == 0xffffU) {
		pr_info(DRV_NAME ": laser off until the OLT says otherwise\n");
	} else {
		pr_info(DRV_NAME ": laser off for %u s, by the OLT\n", seconds);
		schedule_delayed_work(&odi_epon_tx_power_work, (unsigned long)seconds * HZ);
	}
	return 0;
}

/* ---- Driver calls from oamd (uapi/epon.h) ------------------------------ */

static int odi_epon_cmd_locked(u32 cmd, void *arg, u32 len)
{
	switch (cmd) {
	case ODI_EPON_CMD_STATUS: {
		struct odi_epon_status *s = arg;
		struct odi_board_laser l;

		if (len != sizeof(*s))
			return -EINVAL;
		odi_board_laser_get(&l);
		s->active = odi_epon_mode && odi_epon_on;
		s->los = odi_epon_mode ? (u32)odi_epon_hw_los() : 1U;
		s->laser = l.laser_on && !l.emergency_stop;
		s->chip_id = odi_reg_read(ODI_SW_CHIP_ID_WORD_OFF);
		s->chip_rev = (odi_reg_read(ODI_EPON_CHIP_VER_OFF) >> ODI_EPON_CHIP_VER_REV_SHIFT) &
			      ODI_EPON_CHIP_VER_REV_MASK;
		s->uni_link = odi_sw_host_link_up();
		return 0;
	}
	case ODI_EPON_CMD_LLID_GET: {
		struct odi_epon_llid_arg *a = arg;
		struct odi_epon_llid e;

		if (len != sizeof(*a) || a->idx >= ODI_EPON_LLIDS)
			return -EINVAL;
		if (!odi_epon_mode)
			return -ENETDOWN;
		e.idx = (u8)a->idx;
		odi_epon_hw_llid_get(&e);
		a->valid = e.valid;
		a->llid = e.llid;
		memcpy(a->mac, e.mac, 6);
		a->pad[0] = 0;
		a->pad[1] = 0;
		return 0;
	}
	case ODI_EPON_CMD_LLID_SET: {
		const struct odi_epon_llid_arg *a = arg;
		struct odi_epon_llid e;

		if (len != sizeof(*a) || a->idx >= ODI_EPON_LLIDS || a->valid > 1U ||
		    a->llid > ODI_EPON_LLID_NONE)
			return -EINVAL;
		if (!odi_epon_on)
			return -ENETDOWN;
		e.idx = (u8)a->idx;
		e.valid = (u8)a->valid;
		e.llid = (u16)a->llid;
		memcpy(e.mac, a->mac, 6);
		if (!e.valid)
			odi_epon_flows &= (u8)~(1U << e.idx);
		return odi_epon_hw_llid_set(&e);
	}
	case ODI_EPON_CMD_REGISTER: {
		const struct odi_epon_register_arg *a = arg;
		struct odi_epon_llid e;
		u8 rnd;
		int rc;

		if (len != sizeof(*a) || a->idx >= ODI_EPON_LLIDS)
			return -EINVAL;
		/* An address the OLT could not answer is not announced. */
		if ((a->mac[0] & 1U) || !(a->mac[0] | a->mac[1] | a->mac[2] | a->mac[3] |
					   a->mac[4] | a->mac[5]))
			return -EADDRNOTAVAIL;
		if (!odi_epon_on)
			return -ENETDOWN;
		if (!odi_epon_laser_on())
			return -EPERM;
		e.idx = (u8)a->idx;
		e.valid = 0;
		e.llid = ODI_EPON_LLID_NONE;
		memcpy(e.mac, a->mac, 6);
		odi_epon_flows &= (u8)~(1U << e.idx);
		rc = odi_epon_hw_llid_set(&e);
		if (rc)
			return rc;
		get_random_bytes(&rnd, 1);
		if (!odi_epon_hw_any_llid())
			odi_epon_queues_empty(e.idx);
		odi_epon_hw_register(e.idx, rnd, get_random_u16(), odi_epon_udelay);
		odi_epon_rec_note(ODI_EPON_NOTE_REQUEST, e.idx);
		odi_epon_cnt_reg_req++;
		WRITE_ONCE(odi_epon_req_ns, ktime_get_ns());
		return 0;
	}
	case ODI_EPON_CMD_FEC_GET: {
		struct odi_epon_fec_arg *a = arg;
		int us, ds;

		if (len != sizeof(*a))
			return -EINVAL;
		if (!odi_epon_mode)
			return -ENETDOWN;
		odi_epon_hw_fec_get(&us, &ds);
		a->us = (u32)us;
		a->ds = (u32)ds;
		return 0;
	}
	case ODI_EPON_CMD_FEC_SET: {
		const struct odi_epon_fec_arg *a = arg;
		int us, ds;

		if (len != sizeof(*a) || a->us > 1U || a->ds > 1U)
			return -EINVAL;
		if (!odi_epon_on)
			return -ENETDOWN;
		/* Only what changes: the downstream set resets the receive
		 * path.
		 */
		odi_epon_hw_fec_get(&us, &ds);
		if ((u32)us != a->us)
			odi_epon_hw_fec_us_set((int)a->us);
		if ((u32)ds != a->ds)
			odi_epon_hw_fec_ds_set((int)a->ds);
		if ((u32)us != a->us || (u32)ds != a->ds)
			pr_info(DRV_NAME ": FEC upstream %s, downstream %s\n",
				a->us ? "on" : "off", a->ds ? "on" : "off");
		return 0;
	}
	case ODI_EPON_CMD_CHURN_KEY: {
		const struct odi_epon_churn_arg *a = arg;

		if (len != sizeof(*a))
			return -EINVAL;
		if (!odi_epon_on)
			return -ENETDOWN;
		return odi_epon_hw_churn_key_set(a->idx, a->key_idx, a->key);
	}
	case ODI_EPON_CMD_OAM: {
		const struct odi_epon_oam_arg *a = arg;

		if (len != sizeof(*a) || a->idx >= ODI_EPON_LLIDS)
			return -EINVAL;
		if (!odi_epon_on)
			return -ENETDOWN;
		switch (a->what) {
		case ODI_EPON_OAM_UP:
			odi_epon_hw_oam_up();
			return 0;
		case ODI_EPON_OAM_DOWN:
			/* The stock firmware writes nothing here either:
			 * the multiplexer keeps forwarding, and the flows of
			 * the link stop when its LLID entry is dropped.
			 */
			return 0;
		case ODI_EPON_OAM_DATA_HOLD:
		case ODI_EPON_OAM_DATA_OPEN: {
			struct odi_epon_llid e = { .idx = (u8)a->idx };
			bool hold = a->what == ODI_EPON_OAM_DATA_HOLD;

			if (hold != odi_epon_data_hold)
				pr_info(DRV_NAME ": upstream data flows %s\n",
					hold ? "held closed" : "open");
			odi_epon_data_hold = hold;
			odi_epon_hw_llid_get(&e);
			if (e.valid)
				odi_epon_hw_llid_flows(a->idx, !hold);
			return 0;
		}
		case ODI_EPON_OAM_LOOPBACK_ON:
			odi_epon_hw_oam_loopback(1);
			return 0;
		case ODI_EPON_OAM_LOOPBACK_OFF:
			odi_epon_hw_oam_loopback(0);
			return 0;
		}
		return -EINVAL;
	}
	case ODI_EPON_CMD_TX_POWER: {
		const struct odi_epon_tx_power_arg *a = arg;

		if (len != sizeof(*a))
			return -EINVAL;
		if (!odi_epon_on)
			return -ENETDOWN;
		return odi_epon_tx_power(a->seconds);
	}
	}
	return -EOPNOTSUPP;
}

int odi_epon_cmd(u32 cmd, void *arg, u32 len)
{
	int rc;

	mutex_lock(&odi_switch_lock);
	rc = odi_epon_cmd_locked(cmd, arg, len);
	mutex_unlock(&odi_switch_lock);
	return rc;
}

/* ---- The verbs, under odi_switch_lock ---------------------------------- */

static int odi_epon_verb_epon(void)
{
	static const enum odi_epon_init_phase phases[] = {
		ODI_EPON_INIT_MODESET, ODI_EPON_INIT_PINS, ODI_EPON_INIT_MAC,
	};
	struct odi_replay_fw fw;
	unsigned int i, n;
	int rc;

	if (odi_epon_mode)
		return -EBUSY;
	rc = odi_replay_fw_load(ODI_REPLAY_TABLE_EPON_INIT, &fw);
	if (rc)
		return rc;
	pr_info(DRV_NAME ": chip id 0x%08x, PON MAC mode set to EPON\n",
		odi_reg_read(ODI_SW_CHIP_ID_WORD_OFF));
	for (i = 0; i < ARRAY_SIZE(phases) && !rc; i++) {
		n = odi_epon_init_phase(&fw.blob, phases[i], odi_epon_init_delay);
		pr_info(DRV_NAME ": %s: %u records\n", odi_epon_init_phase_names[phases[i]], n);
		if (!n)
			rc = -ENOENT;
	}
	odi_replay_fw_release(&fw);
	if (rc)
		return rc;
	odi_epon_mode = true;
	return 0;
}

static int odi_epon_verb_sw(void)
{
	static bool oam_hooked, mpcp_hooked;
	struct odi_replay_fw fw;
	int rc;

	if (!odi_epon_mode)
		return -ENETDOWN;
	if (odi_epon_sw)
		return -EBUSY;
	rc = odi_replay_fw_load(ODI_REPLAY_TABLE_EPON_INIT, &fw);
	if (rc)
		return rc;
	rc = odi_switch_epon_boot_init(&fw.blob);
	odi_replay_fw_release(&fw);
	if (rc)
		return rc;
	/* The hooks before the flag they read: no frame is taken half way.
	 * The hook table has no unregister, so each is registered once
	 * whatever becomes of the other.
	 */
	if (!oam_hooked && !odi_nic_rxhook_register(1 << ODI_EPON_PON_PORT,
						    ODI_EPON_OAM_RXHOOK_PRIO,
						    odi_epon_oam_rxhook))
		oam_hooked = true;
	if (!mpcp_hooked && !odi_nic_rxhook_register(1 << ODI_EPON_PON_PORT,
						     ODI_EPON_MPCP_RXHOOK_PRIO,
						     odi_epon_mpcp_rxhook))
		mpcp_hooked = true;
	if (!oam_hooked || !mpcp_hooked) {
		pr_err(DRV_NAME ": the receive hook table is full\n");
		return -ENOSPC;
	}
	WRITE_ONCE(odi_epon_sw, true);
	return 0;
}

static int odi_epon_verb_act(void)
{
	if (!odi_epon_mode || !odi_epon_sw)
		return -ENETDOWN;
	if (odi_epon_on)
		return 0;
	if (!odi_epon_laser_on()) {
		pr_info(DRV_NAME ": eponact refused: the laser is off\n");
		return -EPERM;
	}
	odi_epon_los = -1;
	odi_epon_flows = 0;
	odi_epon_cdr.waiting = 0;
	odi_epon_rec_trap_set(READ_ONCE(odi_epon_rec_n) < ODI_EPON_RECS);
	WRITE_ONCE(odi_epon_on, true);
	/* The first run of the work item is a service of the interrupt: it
	 * takes whatever the EPON sources latched while nobody listened,
	 * looks at the line itself, and ends as every service does, by
	 * clearing the switch-level status and unmasking the source.
	 */
	set_bit(ODI_EPON_PEND_IRQ, &odi_epon_pending);
	mod_delayed_work(system_wq, &odi_epon_work, 0);
	pr_info(DRV_NAME ": active: the EPON interrupt source is unmasked, the line watched\n");
	return 0;
}

static int odi_epon_verb_deact(void)
{
	if (!odi_epon_on)
		return 0;
	WRITE_ONCE(odi_epon_on, false);
	odi_gpon_chip_irq_source(ODI_SW_CHIP_IRQ_ENABLE_EPON, false);
	/* The work item finds the flag clear and does not re-arm. */
	cancel_delayed_work(&odi_epon_work);
	odi_epon_hw_los_drop();
	odi_epon_rec_trap_set(false);
	odi_epon_flows = 0;
	odi_epon_los = -1;
	pr_info(DRV_NAME ": inactive: every LLID entry dropped\n");
	return 0;
}

static void odi_epon_status_line(void)
{
	struct odi_epon_llid e = { .idx = 0 };
	struct odi_epon_rx_state rx;

	if (!odi_epon_mode) {
		pr_info(DRV_NAME ": the PON MAC is not in EPON mode\n");
		return;
	}
	odi_epon_hw_llid_get(&e);
	odi_epon_hw_rx_state(&rx);
	pr_info(DRV_NAME ": %s, %s (receiver state 0x%03x: %s, %u clock recovery resets), LLID entry 0 %s LLID 0x%04x MAC %pM\n",
		odi_epon_on ? "active" : "inactive",
		odi_epon_hw_los() ? "no signal" : "signal",
		rx.state, odi_epon_rx_text(&rx), odi_epon_cdr.resets,
		e.valid ? "registered" : "not registered", e.llid, e.mac);
}

int odi_epon_verb(const char *verb, const char *arg)
{
	if (!strcmp(verb, "epon"))
		return odi_epon_verb_epon();
	if (!strcmp(verb, "eponsw"))
		return odi_epon_verb_sw();
	if (!strcmp(verb, "eponact"))
		return odi_epon_verb_act();
	if (!strcmp(verb, "epondeact"))
		return odi_epon_verb_deact();
	if (!strcmp(verb, "epondg")) {
		if (!arg || (strcmp(arg, "0") && strcmp(arg, "1")))
			return -EINVAL;
		WRITE_ONCE(odi_epon_dg, arg[0] == '1');
		pr_info(DRV_NAME ": dying gasp frame %s\n",
			odi_epon_dg ? "queued when oamd hands one down" : "not queued");
		return 0;
	}
	if (!strcmp(verb, "epondata")) {
		if (!arg || (strcmp(arg, "0") && strcmp(arg, "1")))
			return -EINVAL;
		odi_epon_data_hold = arg[0] == '0';
		pr_info(DRV_NAME ": upstream data flows of a link %s\n",
			odi_epon_data_hold ? "stay closed when it registers, until oamd opens them" :
			"open when it registers");
		return 0;
	}
	if (!strcmp(verb, "eponstat")) {
		odi_epon_status_line();
		return 0;
	}
	return -ENOSYS;
}

/* ---- /proc/odi_epon/status --------------------------------------------- */

static int odi_epon_proc_show(struct seq_file *seq, void *v)
{
	struct odi_epon_llid e[ODI_EPON_LLIDS] = { { 0 } };
	struct odi_epon_rx_state rx = { 0 };
	struct odi_board_laser l;
	u32 mac_cnt[3 + ODI_EPON_CNT_FILTER_WORDS + 1 + 3] = { 0 };
	u32 mac_reg[4] = { 0 };
	unsigned int i;
	int us = 0, ds = 0, los = 1;
	bool mode, sw, on, dg, held;
	u32 cdr_resets;
	u8 flows;

	(void)v;
	mutex_lock(&odi_switch_lock);
	mode = odi_epon_mode;
	sw = odi_epon_sw;
	on = odi_epon_on;
	dg = odi_epon_dg;
	held = odi_epon_tx_held;
	flows = odi_epon_flows;
	cdr_resets = odi_epon_cdr.resets;
	if (mode) {
		los = odi_epon_hw_los();
		odi_epon_hw_rx_state(&rx);
		odi_epon_hw_fec_get(&us, &ds);
		for (i = 0; i < ODI_EPON_LLIDS; i++) {
			e[i].idx = (u8)i;
			odi_epon_hw_llid_get(&e[i]);
		}
		mac_cnt[0] = odi_reg_read(ODI_EPON_CNT_MPCP0_OFF);
		mac_cnt[1] = odi_reg_read(ODI_EPON_CNT_MPCP1_OFF);
		mac_cnt[2] = odi_reg_read(ODI_EPON_CNT_MPCP2_OFF);
		for (i = 0; i < ODI_EPON_CNT_FILTER_WORDS; i++)
			mac_cnt[3 + i] = odi_reg_read(ODI_EPON_CNT_FILTER_OFF + 4U * i);
		mac_cnt[7] = odi_reg_read(ODI_EPON_CNT_FILTER4_OFF);
		mac_cnt[8] = odi_reg_read(ODI_EPON_CNT_LLID_A(0));
		mac_cnt[9] = odi_reg_read(ODI_EPON_CNT_LLID_B(0));
		mac_cnt[10] = odi_reg_read(ODI_EPON_CNT_LLID_C(0));
		mac_reg[0] = odi_reg_read(ODI_EPON_REG_LLID_IDX_OFF);
		mac_reg[1] = odi_reg_read(ODI_EPON_REG_REQUEST_OFF);
		mac_reg[2] = odi_reg_read(ODI_EPON_MPCP_CTL_OFF);
		mac_reg[3] = odi_reg_read(ODI_EPON_IRQ_OFF);
	}
	mutex_unlock(&odi_switch_lock);
	odi_board_laser_get(&l);

	seq_printf(seq, "mode %s\n", mode ? "epon" : "none");
	seq_printf(seq, "switch_init %d\n", sw);
	seq_printf(seq, "active %d\n", on);
	seq_printf(seq, "laser %d\n", l.laser_on && !l.emergency_stop);
	seq_printf(seq, "laser_held_off %d\n", held);
	seq_printf(seq, "dying_gasp %d\n", dg);
	seq_printf(seq, "data_hold %d\n", READ_ONCE(odi_epon_data_hold));
	if (mode) {
		seq_printf(seq, "signal %d\n", !los);
		seq_printf(seq, "signal_detect %d\n", rx.detect);
		seq_printf(seq, "rx_sync %d\n", rx.sync);
		seq_printf(seq, "rx_state 0x%03x\n", rx.state);
		seq_printf(seq, "fec_us %d\n", us);
		seq_printf(seq, "fec_ds %d\n", ds);
		for (i = 0; i < ODI_EPON_LLIDS; i++)
			seq_printf(seq, "llid %u valid %u llid 0x%04x mac %pM flows %d\n", i,
				   e[i].valid, e[i].llid, e[i].mac, !!(flows & (1U << i)));
	}
	if (mode) {
		/* The MAC's own counters, by register (odi_epon_hw.h). */
		seq_printf(seq, "mac_discovery_gates_rx %u\n", mac_cnt[0]);
		seq_printf(seq, "mac_register_req_tx %u\n", odi_reg_read(ODI_EPON_CNT_REG_REQ_OFF));
		seq_printf(seq, "mac_register_ack_tx %u\n", odi_reg_read(ODI_EPON_CNT_REG_ACK_OFF));
		seq_printf(seq, "mac_fec 0x032904 %u 0x032908 %u\n", mac_cnt[1], mac_cnt[2]);
		seq_printf(seq, "mac_filter other_llid %u 0x032914 %u 0x032918 %u crc8_errors %u\n",
			   mac_cnt[3], mac_cnt[4], mac_cnt[5], mac_cnt[6]);
		seq_printf(seq, "mac_llid0 reports_tx %u gates_rx %u frames_rx %u\n",
			   mac_cnt[8], mac_cnt[9], mac_cnt[10]);
		seq_puts(seq, "mac_llid0_frames_tx_by_queue");
		for (i = 0; i < ODI_EPON_CNT_QTX_WORDS; i++)
			seq_printf(seq, " %u", odi_reg_read(ODI_EPON_CNT_QTX_OFF + 4U * i));
		seq_puts(seq, "\n");
		seq_printf(seq, "mac_sync_time 0x%08x laser_time 0x%08x drift 0x%08x errors 0x%08x\n",
			   odi_reg_read(ODI_EPON_SYNC_TIME_OFF), odi_reg_read(ODI_EPON_LASER_TIME_OFF),
			   odi_reg_read(ODI_EPON_DRIFT_DBG_OFF), odi_reg_read(ODI_EPON_ERR2_OFF));
		/* The registration request (bit 0: asked), and the
		 * interrupt word, where a status bit reads 0 while its
		 * source is pending whether it is enabled or not: bit 1 a
		 * timestamp drift, bit 0 an MPCP timeout with the links
		 * it hit in 16:9, bit 2 a registration, bit 3 the signal.
		 */
		seq_printf(seq, "mac_regs 0x03600c 0x%08x 0x036010 0x%08x 0x036014 0x%08x 0x036020 0x%08x\n",
			   mac_reg[0], mac_reg[1], mac_reg[2], mac_reg[3]);
		/* Whether anything holds the laser on or off by force. */
		seq_printf(seq, "mac_laser tx_ctl 0x%08x sds 0x%08x force_ben 0x%08x\n",
			   odi_reg_read(ODI_EPON_TX_CTL_OFF), odi_reg_read(ODI_EPON_SDS_BEN_OFF),
			   odi_reg_read(ODI_EPON_FORCE_BEN_OFF));
	}
	seq_printf(seq, "irq %u\n", (u32)atomic_read(&odi_epon_cnt_irq));
	seq_printf(seq, "found_by_watch %u\n", odi_epon_cnt_polled);
	seq_printf(seq, "los %u\n", odi_epon_cnt_los);
	seq_printf(seq, "cdr_resets %u\n", cdr_resets);
	seq_printf(seq, "register_requests %u\n", odi_epon_cnt_reg_req);
	seq_printf(seq, "registrations %u\n", odi_epon_cnt_reg_done);
	seq_printf(seq, "registrations_failed %u\n", odi_epon_cnt_reg_failed);
	seq_printf(seq, "deregistered %u\n", odi_epon_cnt_deregister);
	seq_printf(seq, "refused %u\n", odi_epon_cnt_nack);
	seq_printf(seq, "gate_frames %u\n", (u32)atomic_read(&odi_epon_cnt_gate));
	seq_printf(seq, "register_frames %u\n", (u32)atomic_read(&odi_epon_cnt_register));
	seq_printf(seq, "register_frames_not_ours %u\n",
		   (u32)atomic_read(&odi_epon_cnt_register_other));
	seq_printf(seq, "register_last_flags 0x%02x\n", READ_ONCE(odi_epon_register_flags));
	seq_printf(seq, "mpcp_other_frames %u\n", (u32)atomic_read(&odi_epon_cnt_mpcp_other));
	seq_printf(seq, "pon_rx_not_taken %u\n", (u32)atomic_read(&odi_epon_cnt_rx_other));
	seq_printf(seq, "pon_rx_not_taken_last_type 0x%04x\n", READ_ONCE(odi_epon_rx_other_type));
	seq_printf(seq, "oam_rx %u\n", (u32)atomic_read(&odi_epon_cnt_oam_rx));
	seq_printf(seq, "oam_rx_dropped %u\n", (u32)atomic_read(&odi_epon_cnt_oam_rx_drop));
	seq_printf(seq, "oam_tx %u\n", (u32)atomic_read(&odi_epon_cnt_oam_tx));
	seq_printf(seq, "oam_tx_dropped %u\n", (u32)atomic_read(&odi_epon_cnt_oam_tx_drop));
	seq_printf(seq, "dying_gasp_queued %u\n", (u32)atomic_read(&odi_epon_cnt_dg_queued));
	seq_printf(seq, "dying_gasp_not_queued %u\n", (u32)atomic_read(&odi_epon_cnt_dg_dropped));
	seq_printf(seq, "queue_drains_failed %u\n", odi_epon_cnt_drain_failed);
	seq_printf(seq, "events %u\n", odi_epon_cnt_events);
	seq_printf(seq, "events_dropped %u\n", odi_epon_cnt_event_drop);
	return 0;
}

/* ---- /proc/odi_epon/gates ---------------------------------------------- */

/* The record of the line, an entry a line: its number, the milliseconds
 * since the first, the kind, the MPCP time of the MAC when the CPU saw it,
 * what the MAC had sent by then (REPORTs, REGISTER_ACKs, frames from its
 * queues), and then by kind
 *
 *   D, G  a discovery GATE, a GATE: its timestamp, how far the MAC's time
 *         was past it by then (the way to the CPU, in time quanta of 16 ns),
 *         the flags byte, and a grant as "+start length", the start counted
 *         from the timestamp, with an r where the grant asks for a REPORT
 *   R     a REGISTER: timestamp, flags, LLID, sync time, pending grants
 *   O, T  an OAMPDU received, sent: length, flags, code, its first bytes
 *   P     the last OAMPDU sent once more by the probe below
 *   N     what the driver did: a registration request, the link seen
 *         registered, the link dropped, the signal lost or back
 *
 * Writing anything to the file forgets the record and starts a new one;
 * "probe <count> <ms>" asks for the probe above as well.
 */
static const char *odi_epon_note_text(u8 which)
{
	switch (which) {
	case ODI_EPON_NOTE_REQUEST:		return "registration request";
	case ODI_EPON_NOTE_REGISTERED:		return "registered";
	case ODI_EPON_NOTE_DEREGISTERED:	return "deregistered";
	case ODI_EPON_NOTE_LOS:			return "loss of signal";
	case ODI_EPON_NOTE_SIGNAL:		return "signal";
	case ODI_EPON_NOTE_DRAINED:		return "queues emptied, microseconds";
	default:				return "?";
	}
}

static int odi_epon_gates_show(struct seq_file *seq, void *v)
{
	unsigned int i, k, n = READ_ONCE(odi_epon_rec_n);

	(void)v;
	seq_printf(seq, "%u of %u entries, GATEs to the CPU %s, MAC GATE debug word 0x%08x\n",
		   n, ODI_EPON_RECS, READ_ONCE(odi_epon_rec_trap) ? "on" : "off",
		   READ_ONCE(odi_epon_mode) ? odi_reg_read(ODI_EPON_GATE_DEBUG_OFF) : 0U);
	for (i = 0; i < n; i++) {
		struct odi_epon_rec r;
		unsigned long fl;

		spin_lock_irqsave(&odi_epon_rec_lock, fl);
		r = odi_epon_recs[i];
		spin_unlock_irqrestore(&odi_epon_rec_lock, fl);
		seq_printf(seq, "%3u %7u.%03u %c 0x%08x rpt %u ack %u sent %u", i, r.us / 1000U,
			   r.us % 1000U, r.kind, r.local, r.reports, r.acks, r.sent);
		switch (r.kind) {
		case ODI_EPON_REC_GATE:
		case ODI_EPON_REC_DISCOVERY:
			seq_printf(seq, " ts 0x%08x seen +%d flags 0x%02x", r.ts,
				   (s32)(r.local - r.ts), r.flags);
			for (k = 0; k < r.c; k++)
				seq_printf(seq, " | +%d %u%s", (s32)(r.start[k] - r.ts), r.len[k],
					   (r.flags & (0x10U << k)) ? " r" : "");
			if (r.kind == ODI_EPON_REC_DISCOVERY)
				seq_printf(seq, " | sync %u", r.a);
			break;
		case ODI_EPON_REC_REGISTER:
			seq_printf(seq, " ts 0x%08x seen +%d flags %u llid 0x%04x sync %u pending %u",
				   r.ts, (s32)(r.local - r.ts), r.flags, r.b, r.a, r.c);
			break;
		case ODI_EPON_REC_OAM_RX:
		case ODI_EPON_REC_OAM_TX:
		case ODI_EPON_REC_PROBE:
			seq_printf(seq, " len %u flags 0x%04x code 0x%02x first 0x%08x",
				   r.a, r.b, r.c, r.start[0]);
			break;
		default:
			seq_printf(seq, " %s 0x%04x", odi_epon_note_text(r.c), r.a);
			break;
		}
		seq_putc(seq, '\n');
	}
	return 0;
}

static int odi_epon_gates_open(struct inode *inode, struct file *file)
{
	(void)inode;
	return single_open(file, odi_epon_gates_show, NULL);
}

static ssize_t odi_epon_gates_write(struct file *file, const char __user *buf, size_t len,
				    loff_t *off)
{
	char cmd[32] = { 0 };
	unsigned int count = 0, ms = 0;
	unsigned long fl;

	(void)file; (void)off;
	if (copy_from_user(cmd, buf, min_t(size_t, len, sizeof(cmd) - 1U)))
		return -EFAULT;
	/* A probe is asked for with the record it is to be read in; any
	 * other write asks for none.
	 */
	if (sscanf(cmd, "probe %u %u", &count, &ms) != 2 || count > 64U || ms < 1U || ms > 1000U)
		count = 0;
	cancel_delayed_work_sync(&odi_epon_probe_work);
	spin_lock_irqsave(&odi_epon_probe_lock, fl);
	odi_epon_probe_count = count;
	odi_epon_probe_ms = ms;
	odi_epon_probe_len = 0;
	odi_epon_probe_left = 0;
	spin_unlock_irqrestore(&odi_epon_probe_lock, fl);
	mutex_lock(&odi_switch_lock);
	spin_lock_irqsave(&odi_epon_rec_lock, fl);
	WRITE_ONCE(odi_epon_rec_n, 0);
	odi_epon_rec_idle = 0;
	spin_unlock_irqrestore(&odi_epon_rec_lock, fl);
	if (odi_epon_on)
		odi_epon_rec_trap_set(true);
	mutex_unlock(&odi_switch_lock);
	return (ssize_t)len;
}

static const struct proc_ops odi_epon_gates_fops = {
	.proc_open = odi_epon_gates_open,
	.proc_read = seq_read,
	.proc_write = odi_epon_gates_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* ---- /proc/odi_epon/reg ------------------------------------------------ */

/* A window on the registers, for bringing the port up on a line nobody has
 * seen it on: "echo 0x036010 > reg" names a word and a read shows sixteen
 * from there on; "echo 0x036010 0x00000009 > reg" writes one. Reads reach
 * the register space of the switch and the PON queues. Writes reach the EPON MAC and
 * nothing else, and not the word that forces the laser: a laser forced on
 * takes every other subscriber of the fibre down with it.
 */
#define ODI_EPON_REG_SPACE_END	0x040000U
#define ODI_EPON_REG_PONQ_FIRST	0xf00000U	/* the PON queues and their scheduler */
#define ODI_EPON_REG_PONQ_END	0xf10000U
#define ODI_EPON_REG_MAC_FIRST	0x036000U
#define ODI_EPON_REG_MAC_END	0x036200U

static u32 odi_epon_reg_at = ODI_EPON_REG_MAC_FIRST;

static bool odi_epon_reg_readable(u32 at)
{
	return at < ODI_EPON_REG_SPACE_END ||
	       (at >= ODI_EPON_REG_PONQ_FIRST && at < ODI_EPON_REG_PONQ_END);
}

static int odi_epon_reg_show(struct seq_file *seq, void *v)
{
	u32 at, i;

	(void)v;
	mutex_lock(&odi_switch_lock);
	at = odi_epon_reg_at;
	for (i = 0; i < 16U && odi_epon_reg_readable(at + 4U * i); i++)
		seq_printf(seq, "0x%06x 0x%08x\n", at + 4U * i, odi_reg_read(at + 4U * i));
	mutex_unlock(&odi_switch_lock);
	return 0;
}

static int odi_epon_reg_open(struct inode *inode, struct file *file)
{
	(void)inode;
	return single_open(file, odi_epon_reg_show, NULL);
}

static ssize_t odi_epon_reg_write(struct file *file, const char __user *buf, size_t len,
				  loff_t *off)
{
	char cmd[40] = { 0 };
	u32 at, val;
	int n;

	(void)file; (void)off;
	if (len >= sizeof(cmd) || copy_from_user(cmd, buf, len))
		return -EINVAL;
	n = sscanf(cmd, "%x %x", &at, &val);
	if (n < 1 || (at & 3U) || !odi_epon_reg_readable(at))
		return -EINVAL;
	mutex_lock(&odi_switch_lock);
	if (n == 2) {
		if (!READ_ONCE(odi_epon_mode) || at < ODI_EPON_REG_MAC_FIRST ||
		    at >= ODI_EPON_REG_MAC_END || at == ODI_EPON_TX_CTL_OFF) {
			mutex_unlock(&odi_switch_lock);
			return -EPERM;
		}
		pr_info(DRV_NAME ": register 0x%06x: 0x%08x written over 0x%08x (/proc/odi_epon/reg)\n",
			at, val, odi_reg_read(at));
		odi_reg_write(at, val);
	}
	odi_epon_reg_at = at;
	mutex_unlock(&odi_switch_lock);
	return (ssize_t)len;
}

static const struct proc_ops odi_epon_reg_fops = {
	.proc_open = odi_epon_reg_open,
	.proc_read = seq_read,
	.proc_write = odi_epon_reg_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* ---- /proc/odi_epon/clock ---------------------------------------------- */

/* Which clock the MPCP counter of the MAC runs on. An ONU has to send with
 * the clock it recovers from the OLT; a MAC that counts time on its own
 * crystal instead drifts between two GATEs by the difference of the two
 * crystals, and an OLT that watches the round trip time lets go of such an
 * ONU. So: the counter is read six times, 200 ms apart, against the
 * kernel's clock, which runs on this stick's crystal. A window that shows
 * no difference is a counter on that crystal; a window that shows the same
 * few tens of ppm every time is a counter on the recovered clock (the
 * difference is then the one between the two crystals); and a window in
 * which a GATE set the counter anew stands out by itself.
 *
 * That last kind is the measurement proper. Without a link the OLT's
 * discovery GATE sets the counter once a second: a counter on the stick's
 * own crystal has drifted by then, and jumps by what the two crystals
 * differ in a second; a counter on the recovered clock does not jump at
 * all. One thing spoils it: a registration request resets the receive path
 * and the counter with it, and the GATE after it sets it from nothing, a
 * jump of seconds. oamd asks every three seconds while there is no link,
 * so such a window is marked, and for a clean reading oamd is stopped
 * (/etc/init.d/services stop oamd). Takes 3 s and no lock: sixteen reads
 * of one register.
 */
#define ODI_EPON_CLOCK_WINDOWS	15
#define ODI_EPON_CLOCK_WINDOW_MS	200
/* A window that differs by more than this had the counter set in it. */
#define ODI_EPON_CLOCK_JUMP_NS	20000

static int odi_epon_clock_show(struct seq_file *seq, void *v)
{
	u64 t[ODI_EPON_CLOCK_WINDOWS + 1];
	u32 l[ODI_EPON_CLOCK_WINDOWS + 1];
	unsigned int i;

	(void)v;
	if (!READ_ONCE(odi_epon_mode)) {
		seq_puts(seq, "mode none\n");
		return 0;
	}
	for (i = 0; i <= ODI_EPON_CLOCK_WINDOWS; i++) {
		u64 a, b;

		if (i)
			msleep(ODI_EPON_CLOCK_WINDOW_MS);
		a = ktime_get_ns();
		l[i] = odi_reg_read(ODI_EPON_LOCAL_TIME_OFF);
		b = ktime_get_ns();
		t[i] = a + (b - a) / 2U;
	}
	seq_printf(seq, "local_time 0x%08x\n", l[ODI_EPON_CLOCK_WINDOWS]);
	seq_printf(seq, "registration_requests %u, the last %lld ms before the first read\n",
		   odi_epon_cnt_reg_req,
		   odi_epon_req_ns ? div64_s64((s64)t[0] - (s64)odi_epon_req_ns, 1000000) : -1LL);
	for (i = 0; i < ODI_EPON_CLOCK_WINDOWS; i++) {
		u64 ns = t[i + 1] - t[i];
		/* The counter wraps every 68.7 s: the signed difference of
		 * two reads is right for a jump of up to half of that
		 * either way.
		 */
		s64 counted = (s64)(s32)(l[i + 1] - l[i]) * ODI_EPON_TQ_NS;
		s64 diff = counted - (s64)ns;
		s64 since_req = (s64)t[i + 1] - (s64)odi_epon_req_ns;
		const char *what = "";

		if (diff > ODI_EPON_CLOCK_JUMP_NS || diff < -ODI_EPON_CLOCK_JUMP_NS)
			what = (odi_epon_req_ns && since_req >= 0 && since_req < 1500000000LL) ?
			       ": the counter was set, after a registration request (not a measure)" :
			       ": the counter was set by a GATE (this is the difference of the two clocks since the last)";
		seq_printf(seq, "window %2u: %llu ns by the kernel, %lld ns apart, %lld ppm%s\n",
			   i, ns, diff, div64_s64(diff * 1000000LL, (s64)ns), what);
	}
	return 0;
}

static int odi_epon_clock_open(struct inode *inode, struct file *file)
{
	(void)inode;
	return single_open(file, odi_epon_clock_show, NULL);
}

static const struct proc_ops odi_epon_clock_fops = {
	.proc_open = odi_epon_clock_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static int odi_epon_proc_open(struct inode *inode, struct file *file)
{
	(void)inode;
	return single_open(file, odi_epon_proc_show, NULL);
}

static const struct proc_ops odi_epon_proc_fops = {
	.proc_open = odi_epon_proc_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static int __init odi_epon_init(void)
{
	struct proc_dir_entry *dir = proc_mkdir("odi_epon", NULL);

	if (!dir || !proc_create("status", 0444, dir, &odi_epon_proc_fops))
		pr_warn(DRV_NAME ": /proc/odi_epon/status create failed (non-fatal)\n");
	if (dir && !proc_create("gates", 0644, dir, &odi_epon_gates_fops))
		pr_warn(DRV_NAME ": /proc/odi_epon/gates create failed (non-fatal)\n");
	if (dir && !proc_create("reg", 0600, dir, &odi_epon_reg_fops))
		pr_warn(DRV_NAME ": /proc/odi_epon/reg create failed (non-fatal)\n");
	if (dir && !proc_create("clock", 0444, dir, &odi_epon_clock_fops))
		pr_warn(DRV_NAME ": /proc/odi_epon/clock create failed (non-fatal)\n");
	return 0;
}

module_init(odi_epon_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("odi-oss EPON side of the PON port");

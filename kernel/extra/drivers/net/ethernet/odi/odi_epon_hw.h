/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_epon_hw.h -- the EPON MAC of the RTL9602C after its bring-up
 * (odi_epon_init.h): the LLID table, the registration request, the EPON
 * interrupt sources, loss of signal, FEC, the churning keys and the OAM
 * settings of the PON port.
 *
 * MPCP runs in the MAC. It answers the discovery GATE of the OLT with a
 * REGISTER_REQ when software has asked for a registration, takes the LLID
 * from the REGISTER, acknowledges it, and from then on answers its grants
 * and writes its reports by itself. Software owns three things: the MAC
 * address of an LLID table entry, the request, and turning the upstream
 * data flows of a link on when the MAC says a registration completed and
 * off when the link is dropped.
 *
 * Each sequence here is the one the stock kernel makes for the same job,
 * write for write, as recorded under the emulator the bring-up table comes
 * from (docs/EPON.md, "Where the bring-up comes from");
 * test/odi_epon_hw_test.c holds each against that record. None of it has
 * run on an EPON line.
 *
 * Register names are ours. Offsets are from the switch-core window, as in
 * odi_switch_hw.h. Pure C: the kernel build and the host unity build
 * share every line.
 */
#ifndef ODI_EPON_HW_H
#define ODI_EPON_HW_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#include "uapi/epon.h"	/* ODI_EPON_LLIDS, ODI_EPON_LLID_NONE */

/* ---- The chip version word: the revision above the model number. */
#define ODI_EPON_CHIP_VER_OFF		0x010004U
#define ODI_EPON_CHIP_VER_REV_SHIFT	16U
#define ODI_EPON_CHIP_VER_REV_MASK	0xffU

/* ---- The LLID table: eight entries of 96 bits, three words each, the
 * most significant first.
 *
 *   word 0  15:0   the first two bytes of the MAC address
 *   word 1         the other four
 *   word 2  14:0   the LLID (0x7fff: none)
 *           15     VALID: the link is registered
 *           21:16  the report timer, left as found
 *
 * The MAC answers a discovery GATE with the address of the entry the
 * request names, and writes LLID and VALID itself when the REGISTER
 * arrives.
 */
#define ODI_EPON_LLID_ENTRY_BASE	0x03603cU
#define ODI_EPON_LLID_ENTRY_WORDS	3U
#define ODI_EPON_LLID_ENTRY(n)		(ODI_EPON_LLID_ENTRY_BASE + 12U * (uint32_t)(n))
#define ODI_EPON_LLID_W0_MAC_HI		0x0000ffffU
#define ODI_EPON_LLID_W2_LLID		0x00007fffU
#define ODI_EPON_LLID_W2_VALID		(1U << 15)

/* ---- The registration request.
 *
 * REG_LLID_IDX names the entry to register. REG_REQUEST holds the pending
 * grants the REGISTER_REQ announces (8:1; the MAC init writes 4) and the
 * request itself (bit 0): set, the MAC answers the next discovery GATE.
 */
#define ODI_EPON_REG_LLID_IDX_OFF	0x03600cU
#define ODI_EPON_REG_LLID_IDX_MASK	0x00000007U
#define ODI_EPON_REG_REQUEST_OFF	0x036010U
#define ODI_EPON_REG_REQUEST_GO		(1U << 0)
#define ODI_EPON_REG_REQUEST_PENDING_GRANTS	0x000001feU

/* What the stock request does first when no entry is registered: a short
 * random wait, a reset pulse of the EPON receive path, a new seed for the
 * random delay of the REGISTER_REQ inside the discovery window, and two
 * pulses the register table gives no name to.
 */
#define ODI_EPON_RX_RESET_OFF		0x022800U	/* bit 4, held around the pulse */
#define ODI_EPON_RX_RESET_HOLD		(1U << 4)
#define ODI_EPON_RX_RESET_PULSE_OFF	0x022030U	/* bit 9: low, then high */
#define ODI_EPON_RX_RESET_PULSE		(1U << 9)
#define ODI_EPON_DISCOVERY_SEED_OFF	0x036180U	/* 15:0 */
#define ODI_EPON_DISCOVERY_SEED_MASK	0x0000ffffU
#define ODI_EPON_MPCP_CTL_OFF		0x036014U
#define ODI_EPON_MPCP_CTL_BIT13		(1U << 13)	/* low, then high */
#define ODI_EPON_MPCP_SYNC_OFF		0x03614cU
#define ODI_EPON_MPCP_SYNC_BIT1		(1U << 1)	/* high, then low */
#define ODI_EPON_REG_BACKOFF_MASK	0x3fU		/* microseconds, from a random byte */

/* ---- The EPON interrupt register: six sources, a status and an enable
 * bit each. A status bit reads 0 while its source is pending and is
 * acknowledged by writing 1; an enable bit is 1 for enabled.
 *
 *   REGISTER   a registration completed; REGISTER_OK says it succeeded and
 *              REG_LLID_IDX still names the entry
 *   LOS        the loss-of-signal state changed
 *   LLID       a per-LLID condition, one bit a link in LLID_FLAGS, which
 *              the stock handler counts and clears
 *   the other three the stock handler only counts.
 */
#define ODI_EPON_IRQ_OFF		0x036020U
enum odi_epon_irq_src {
	ODI_EPON_IRQ_SRC0 = 0,
	ODI_EPON_IRQ_LLID = 1,
	ODI_EPON_IRQ_REGISTER = 2,
	ODI_EPON_IRQ_LOS = 3,
	ODI_EPON_IRQ_SRC4 = 4,
	ODI_EPON_IRQ_SRC5 = 5,
	ODI_EPON_IRQ_SRC_COUNT
};
#define ODI_EPON_IRQ_REGISTER_OK	(1U << 8)
#define ODI_EPON_IRQ_LLID_FLAGS		0x0001fe00U	/* 16:9 */
#define ODI_EPON_IRQ_LLID_FLAGS_SHIFT	9U

/* The status and the enable bit of a source. */
static inline uint32_t odi_epon_irq_status_bit(enum odi_epon_irq_src src)
{
	static const uint8_t bit[ODI_EPON_IRQ_SRC_COUNT] = { 1, 0, 2, 3, 19, 17 };

	return 1U << bit[src];
}

static inline uint32_t odi_epon_irq_enable_bit(enum odi_epon_irq_src src)
{
	static const uint8_t bit[ODI_EPON_IRQ_SRC_COUNT] = { 5, 4, 6, 7, 20, 18 };

	return 1U << bit[src];
}

/* ---- The receiver state word. Loss of signal: field 7:4 reads 1 while
 * the receiver is in sync with the OLT, anything else is no signal. Bit 8
 * is the signal detect of the optics as the receiver sees it: light, in
 * sync or not. What the stock firmware calls sync when it decides whether
 * to reset the clock recovery is bit 4 alone.
 */
#define ODI_EPON_SIGNAL_OFF		0x022a74U
#define ODI_EPON_SIGNAL_SHIFT		4U
#define ODI_EPON_SIGNAL_MASK		0xfU
#define ODI_EPON_SIGNAL_SYNC		1U
#define ODI_EPON_SIGNAL_DETECT		(1U << 8)
#define ODI_EPON_SIGNAL_SYNC_BIT	(1U << 4)
#define ODI_EPON_SIGNAL_STATE_MASK	0x000001ffU	/* what a log line shows */
/* The stock handler samples the state 2 us apart until 50 samples in a row
 * agree, 1000 samples at most.
 */
#define ODI_EPON_LOS_SAMPLE_US		2U
#define ODI_EPON_LOS_STABLE_SAMPLES	50U
#define ODI_EPON_LOS_MAX_SAMPLES	1000U

/* ---- The clock and data recovery of the receiver, reset: its hold bit
 * low, 1 ms, the reset bit low, 10 ms, the reset bit high, 1 ms, the hold
 * bit high. The stock firmware does this every 2 s for as long as the
 * receiver sees light and is not in sync, from a daemon of its own: a
 * receiver that locked on nothing, or on the wrong thing, while the fibre
 * was dark or the mode was being set does not let go by itself.
 */
#define ODI_EPON_CDR_HOLD_OFF		0x0220a4U
#define ODI_EPON_CDR_HOLD		(1U << 15)
#define ODI_EPON_CDR_RESET_OFF		0x022800U
#define ODI_EPON_CDR_RESET		(1U << 1)
#define ODI_EPON_CDR_HOLD_US		1000U
#define ODI_EPON_CDR_RESET_US		10000U
#define ODI_EPON_CDR_PERIOD_MS		2000U

/* ---- Counters of the EPON MAC, the ones the stock firmware reads for
 * its own counter call. What each counts was settled on a line: the first
 * goes up once a second without a registration and so do the requests that
 * answer it, the three of a link go up together every couple of
 * milliseconds while it is registered, and one counts the frames of every
 * other ONU on the fibre. Read as they are, never cleared: on a line where
 * the OLT lets go of the ONU they are the only account of the MPCP side.
 */
#define ODI_EPON_CNT_MPCP0_OFF		0x032900U	/* discovery GATEs received */
#define ODI_EPON_CNT_MPCP1_OFF		0x032904U	/* FEC: blocks corrected */
#define ODI_EPON_CNT_MPCP2_OFF		0x032908U	/* FEC: blocks not corrected */
#define ODI_EPON_CNT_FILTER_OFF		0x032910U	/* four words: frames of another LLID,
							 * two more, preamble CRC-8 errors */
#define ODI_EPON_CNT_FILTER_WORDS	4U
#define ODI_EPON_CNT_REG_ACK_OFF	0x032928U	/* REGISTER_ACK sent */
#define ODI_EPON_CNT_REG_REQ_OFF	0x0329b4U	/* REGISTER_REQ sent */
#define ODI_EPON_CNT_FILTER4_OFF	ODI_EPON_CNT_REG_REQ_OFF
#define ODI_EPON_CNT_LLID_A(n)		(0x03292cU + 4U * (uint32_t)(n))	/* REPORTs sent */
#define ODI_EPON_CNT_LLID_B(n)		(0x03294cU + 4U * (uint32_t)(n))	/* GATEs received */
#define ODI_EPON_CNT_LLID_C(n)		(0x032974U + 4U * (uint32_t)(n))	/* frames received */
#define ODI_EPON_CNT_QTX_OFF		0x032800U	/* frames sent upstream, a queue of link 0 */
#define ODI_EPON_CNT_QTX_WORDS		10U
/* Read only, for the same account: the sync time the OLT assigned (as the
 * MAC took it from the GATE and the REGISTER), the laser on and off times,
 * what the MAC keeps about the drift of its clock, and its second word of
 * error conditions.
 */
#define ODI_EPON_SYNC_TIME_OFF		0x036024U
#define ODI_EPON_LASER_TIME_OFF		0x036028U
#define ODI_EPON_DRIFT_DBG_OFF		0x036138U
#define ODI_EPON_ERR2_OFF		0x036144U
/* The MPCP clock of the MAC: a counter of time quanta (16 ns), set from the
 * timestamp of every GATE. And the three places that can hold the laser
 * on or off whatever the grants say: the transmit control word (bit 3
 * forces, the SerDes word below gives the level in bit 2) and the burst
 * enable override.
 */
/* ---- GATEs to the CPU, a debug aid. The MAC answers every GATE by
 * itself and keeps them to itself. With this bit of the MPCP action word it
 * still answers them and hands the CPU a copy of each, which is the only
 * record there is of what the OLT asks this ONU to do: when a grant starts,
 * how long it is, whether it wants a REPORT.
 *
 * The word next to it holds three counts of GATEs the MAC keeps for
 * debugging; it has read zero on every line seen so far.
 */
#define ODI_EPON_MPCP_ACTION_OFF	0x03609cU
#define ODI_EPON_MPCP_GATE_TO_CPU	(1U << 1)
#define ODI_EPON_GATE_DEBUG_OFF		0x036104U

#define ODI_EPON_LOCAL_TIME_OFF		0x0360f4U
#define ODI_EPON_TQ_NS			16U
#define ODI_EPON_TQ_PER_MS		(1000000U / ODI_EPON_TQ_NS)
/* 2^32 time quanta: 68719.476736 ms, here the whole and the thousandths. */
#define ODI_EPON_TS_TURN_MS		68719U
#define ODI_EPON_TS_TURN_UMS		477U
#define ODI_EPON_TX_CTL_OFF		0x0360a0U
#define ODI_EPON_SDS_BEN_OFF		0x022090U
#define ODI_EPON_FORCE_BEN_OFF		0x0220e4U

/* ---- FEC and the churning keys. */
#define ODI_EPON_FEC_CTL_OFF		0x036000U
#define ODI_EPON_FEC_CTL_US_ON		(1U << 1)
#define ODI_EPON_FEC_CTL_DS_OFF		(1U << 15)	/* 1: no downstream FEC */
#define ODI_EPON_FEC_US_QUEUE_OFF	0xf020d8U
#define ODI_EPON_FEC_US_QUEUE_ON	(1U << 3)
#define ODI_EPON_FEC_US_SERDES_OFF	0x022808U
#define ODI_EPON_FEC_US_SERDES_MASK	0x00003000U
#define ODI_EPON_FEC_DS_OVERHEAD_OFF	0x036034U
#define ODI_EPON_FEC_DS_OVERHEAD_MASK	0x0000ffffU
#define ODI_EPON_FEC_DS_OVERHEAD_ON	0x050eU
/* Two keys a link, 24 bits each: key index 0 and key index 1. */
#define ODI_EPON_CHURN_KEY0(n)		(0x0360a8U + 4U * (uint32_t)(n))
#define ODI_EPON_CHURN_KEY1(n)		(0x0360c8U + 4U * (uint32_t)(n))
#define ODI_EPON_CHURN_KEY_MASK		0x00ffffffU

/* ---- OAM on the PON port (port 2): two bits a port in each register.
 * The parser loops frames back (1) for a remote loopback, the multiplexer
 * forwards (0) once OAM discovery is complete, and OAM_TRAP hands every
 * OAMPDU to the CPU (the bring-up table sets it).
 */
#define ODI_EPON_OAM_PARSER_OFF		0x017088U
#define ODI_EPON_OAM_MUX_OFF		0x01708cU
#define ODI_EPON_OAM_PON_SHIFT		4U
#define ODI_EPON_OAM_PON_MASK		(0x3U << ODI_EPON_OAM_PON_SHIFT)
#define ODI_EPON_OAM_TRAP_OFF		0x017090U
#define ODI_EPON_OAM_TRAP_ON		(1U << 0)

/* ---- Upstream flows of a link. The MAC init gives the even LLID entries
 * eight data queues and two more, flow n on queue n: entry 2k has data
 * flows 16k..16k+7 and sends its OAM on flow 16k+8; entry 2k+1 has two
 * queues of its own and sends its OAM on flow 16k+10. Flow 31 belongs to
 * no scheduler: a frame queued there waits for the MAC to send it when the
 * power fails.
 */
#define ODI_EPON_LLID_DATA_FLOWS	8U
#define ODI_EPON_DYING_GASP_FLOW	31U

static inline uint32_t odi_epon_llid_data_flow(unsigned int idx)
{
	return 16U * (idx / 2U);
}

static inline uint32_t odi_epon_llid_oam_flow(unsigned int idx)
{
	return 16U * (idx / 2U) + 8U + 2U * (idx & 1U);
}

struct odi_epon_llid {
	uint8_t idx;
	uint8_t valid;
	uint16_t llid;
	uint8_t mac[6];
};

/* The entry as the table holds it. idx is taken from e->idx. */
void odi_epon_hw_llid_get(struct odi_epon_llid *e);

/* Writes LLID and VALID, then the MAC address, as the stock driver does in
 * two passes. With valid 0 the data flows of the link are turned off
 * between the two, and when no entry is left registered the frame waiting
 * on the dying-gasp flow is drained. 0, or -ETIMEDOUT when the drain never
 * finished. The caller holds odi_switch_lock.
 */
int odi_epon_hw_llid_set(const struct odi_epon_llid *e);

/* Whether any entry is registered. */
int odi_epon_hw_any_llid(void);

/* The data flows of entry idx on or off. Nothing for an odd entry, which
 * has none.
 */
void odi_epon_hw_llid_flows(unsigned int idx, int on);

/* A copy of every GATE to the CPU, or none. */
void odi_epon_hw_gate_trap(int on);
/* The time between two MPCP timestamps, in milliseconds. Their clock goes
 * round every 68.7 s, so the whole turns are counted on another clock:
 * held_ms is the same span as the CPU saw it, which may be late by seconds
 * and still tells the turn. Stops at the largest number it can return.
 */
uint32_t odi_epon_hw_span_ms(uint32_t from_ts, uint32_t to_ts, uint32_t held_ms);

/* Asks the MAC to register entry idx. rnd is a random byte and seed a
 * random 16-bit number: with no entry registered the request first waits
 * rnd & 0x3f microseconds through udelay (NULL: no wait), pulses the
 * receive path reset and gives the MAC the seed. The caller holds
 * odi_switch_lock.
 */
void odi_epon_hw_register(unsigned int idx, uint8_t rnd, uint16_t seed,
			  void (*udelay)(uint32_t usecs));

/* A source: pending, and acknowledged if it was; enabled or not. The
 * caller holds whatever keeps two writers off the interrupt register.
 */
int odi_epon_hw_irq_take(enum odi_epon_irq_src src);
void odi_epon_hw_irq_enable(enum odi_epon_irq_src src, int on);

/* What one pass over the EPON interrupt sources found. */
struct odi_epon_irq_events {
	uint8_t registered;	/* a registration completed; reg_idx is its entry */
	uint8_t reg_idx;
	uint8_t reg_failed;	/* the REGISTER source fired without REGISTER_OK */
	uint8_t los_changed;	/* the LOS source fired; los is the settled state */
	uint8_t los;
	uint8_t llid_flags;	/* the per-LLID bits read and cleared */
	uint8_t others;		/* bit n: source n (0, 4, 5) was pending */
};

/* The body of the stock interrupt handler, in its order: the REGISTER
 * source (acknowledged, left disabled until the next request, the data
 * flows of the registered entry turned on), source 0, the per-LLID source,
 * the LOS source (disabled while its state is sampled until it holds
 * still, every even LLID entry dropped when the signal is gone, enabled
 * again), sources 4 and 5.
 *
 * One departure: the stock handler disables and enables again each of the
 * sources 0, 1, 4 and 5 it finds pending, which enables a source the MAC
 * init left disabled. This acknowledges them and leaves their enable bits
 * alone.
 *
 * And one choice: open_flows 0 leaves the data flows of the link that
 * registered closed. The stock handler opens them there and then, and the
 * frames of the host that waited for that leave in the first grants, in
 * front of every OAMPDU; an OLT that wants no frame of a subscriber before
 * it has enabled the ONU does not get to see them this way.
 *
 * The switch-level source is the caller's: masked before, acknowledged and
 * unmasked after. The caller holds odi_switch_lock.
 */
void odi_epon_hw_irq_service(struct odi_epon_irq_events *ev, int open_flows,
			     void (*udelay)(uint32_t usecs));

/* The signal is gone: every even LLID entry (the odd ones are not used
 * without the multiple-LLID mode this image never sets) loses its LLID and
 * its valid bit, as odi_epon_hw_llid_set() does it.
 */
void odi_epon_hw_los_drop(void);

/* 1 while the receiver has no signal. */
int odi_epon_hw_los(void);

/* The loss-of-signal state once it holds still: samples it as the stock
 * handler does (above). udelay may be NULL.
 */
int odi_epon_hw_los_debounced(void (*udelay)(uint32_t usecs));

/* The receiver state word, taken apart. */
struct odi_epon_rx_state {
	uint8_t detect;		/* the receiver sees light */
	uint8_t sync;		/* in sync, as the clock recovery watch reads it */
	uint16_t state;		/* the low nine bits of the word, for a log line */
};

void odi_epon_hw_rx_state(struct odi_epon_rx_state *rx);

/* The clock recovery reset (above). delay waits the microseconds it is
 * given, sleeping or not; NULL: no wait. The caller holds odi_switch_lock.
 */
void odi_epon_hw_cdr_reset(void (*delay)(uint32_t usecs));

/* The watch that decides when: light without sync for
 * ODI_EPON_CDR_PERIOD_MS resets the clock recovery, and again every
 * ODI_EPON_CDR_PERIOD_MS for as long as it lasts. Darkness and sync both
 * end the count. Nothing here gives up, and nothing changes the PON type:
 * the stock daemon this follows can rewrite PON_MODE and reboot after
 * eleven resets, which this image never does (docs/EPON.md).
 */
struct odi_epon_cdr_watch {
	uint8_t waiting;	/* light without sync, since since_ms */
	uint32_t since_ms;
	uint32_t resets;
};

/* One look at the receiver at now_ms, a clock that only goes forward and
 * may wrap: 1 when it reset the clock recovery. rx, when not NULL, gets the
 * state it read. The caller holds odi_switch_lock.
 */
int odi_epon_hw_cdr_watch(struct odi_epon_cdr_watch *w, uint32_t now_ms,
			  void (*delay)(uint32_t usecs), struct odi_epon_rx_state *rx);

void odi_epon_hw_fec_get(int *us, int *ds);
void odi_epon_hw_fec_us_set(int on);
void odi_epon_hw_fec_ds_set(int on);

/* -EINVAL for an entry or a key index out of range. */
int odi_epon_hw_churn_key_set(unsigned int idx, unsigned int key_idx, const uint8_t key[3]);

/* OAM discovery completed: the multiplexer of the PON port forwards. */
void odi_epon_hw_oam_up(void);
/* Remote loopback of the PON port on or off. */
void odi_epon_hw_oam_loopback(int on);

#endif /* ODI_EPON_HW_H */

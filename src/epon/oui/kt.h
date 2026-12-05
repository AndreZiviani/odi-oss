/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The KT extended OAM (OUI AA:AA:AA), as the ONT of a KT line answers it.
 *
 * It is the OAM Korea Telecom runs on top of TK (tk.h): the same two
 * opcodes, 01 get and 03 set, and the same kind of descriptor, with branch
 * a7 (and a9 in a set). A get may name a port first (branch 36), and a few
 * leaves take two bytes of the request as their argument; a set is one
 * descriptor. The answer (opcode 02, 04) repeats each descriptor with its
 * value or a code: 80 done, 86 refused. A request with a leaf that ONT
 * does not have gets no answer at all, as there.
 *
 * How each leaf is answered was taken from the firmware of such an ONT,
 * analysed as a black box like the stock firmware of this stick
 * (docs/EPON.md), and is held against a trace of that ONT on its line. The
 * build that was analysed first was not the one of the trace in every
 * detail; a later one was, and is what is followed. The stock firmware of
 * this stick has two answers for KT in all, in a table it never uses.
 *
 * A set is answered and nothing is programmed, as everywhere in this
 * daemon (docs/EPON.md). What it asked for is kept the way that ONT keeps
 * it, so that the gets behind it read what they read there, and it is told
 * in the log and the status (util.h). A request that gets no answer is
 * counted and kept there too. What is read from the stick itself and
 * reported: the counters of a port, the values of the transceiver, and how
 * long the stick has been up.
 *
 * And two frames go out that nobody asked for (kt_tick()).
 *
 * No syscall, no clock of its own. test/epon_kt_test.c runs it on the
 * host, against every request and answer of the stock table and of the
 * trace (test/epon_pairs.c) among others.
 */
#ifndef ODI_EPON_KT_H
#define ODI_EPON_KT_H

#include "util.h"

#define KT_PORTS        UTIL_PORTS
#define KT_SETS         96      /* places for what the OLT set */
#define KT_SET_KEEP     44      /* bytes of a value that are kept */
#define KT_RATES        3       /* numbers a port of leaf 24 */
#define KT_STATIC_MACS  20      /* static addresses of leaf 15, as that ONT keeps */

struct kt_counters {
	uint32_t gets, sets;            /* requests answered */
	uint32_t attrs;                 /* descriptors answered with a value */
	uint32_t events;                /* status events sent */
	uint32_t window_events;         /* events sent at the end of an idle-reboot window */
};

struct kt {
	struct util u;                  /* the hooks, what the OLT set, what got no answer (util.h) */
	struct util_set set[KT_SETS];
	/* The five diagnostic values of the transceiver, for leaf 1b: 0 and
	 * the ten bytes, or not 0. NULL: what that ONT answered on its line. */
	int (*optics)(void *ctx, uint8_t out[10]);
	void *optics_ctx;
	/* The seconds this stick has been up, for leaf 2c. NULL: the clock
	 * of the request, which starts over after 49 days. */
	uint32_t (*uptime)(void *ctx);
	void *uptime_ctx;

	/* What a get reads back, as that ONT keeps it. */
	uint8_t  ds_on;
	uint8_t  ds_rate[3];
	uint8_t  limit_on, limit;
	uint8_t  rstp;
	uint8_t  loop[3];
	uint8_t  statics;
	uint8_t  static_mac[KT_STATIC_MACS][6];
	uint8_t  dhcp, ipv6, alarm, storm;
	uint8_t  mac[7];
	uint8_t  fault[KT_PORTS];
	uint16_t rate[KT_PORTS][KT_RATES];
	/* The idle-reboot window the OLT set (a7/002a and a7/002b): told, kept
	 * for a7/002b to read back, never acted on. The two rate thresholds
	 * (upstream, then downstream, as they come), hours and minutes of a
	 * start and an end, and a mode: 0xffff until a set is taken, then
	 * what a7/002b gave or the 0 that a7/002a stands for. */
	uint16_t rb_mode, rb_up, rb_dn;
	uint16_t rb_sh, rb_sm, rb_eh, rb_em;
	/* What is left here of that window (kt_tick()): whether one is in
	 * force, the minutes a mode puts its start off by, the minute of
	 * the day of the next round and the one the last round was held in. */
	uint8_t  rb_on;
	uint16_t rb_delay, rb_next, rb_last;
	/* The time of day the OLT set (a7/001c), kept going from then on:
	 * its seconds, the clock of the daemon it was last brought up to,
	 * and the milliseconds that are not a second yet. */
	uint8_t  clock_set;
	uint32_t clock_sec, clock_ms, clock_rem;
	uint8_t  event_sent;            /* the status event of this discovery */
	struct kt_counters cnt;
};

/* The hooks of t->u (util_note(), util_hw()) and the two below are set
 * after it. */
void kt_init(struct kt *t);
void kt_optics(struct kt *t, int (*fn)(void *ctx, uint8_t out[10]), void *ctx);
/* Where leaf 2c reads how long the stick has been up, in seconds. */
void kt_uptime(struct kt *t, uint32_t (*fn)(void *ctx), void *ctx);

/* The extension, for oam_link_org_add(): o is filled, t is its priv. */
void kt_org(struct oam_org *o, struct kt *t);
/* The pdu handler of struct oam_org, for a test to call directly. */
uint32_t kt_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		uint8_t *out, uint32_t room, uint32_t now_ms);
/* The link starts over: what the OLT set is forgotten, the window and the
 * time with it. */
void kt_reset(struct oam_link *l, void *priv);
/* The tick of the extension. That ONT sends one frame nobody asked for,
 * a status event (opcode 0f: 02 03 01), when OAM discovery completes; so
 * does this, once a discovery, and only to an OLT that announced the TK OUI
 * in its own discovery TLV, which is the kind of OLT that ONT talks to:
 * any other never sees a frame of an organisation it did not name.
 *
 * And a later build of it sends a second one (opcode 0f: 0b 01, then 0 or
 * 1) for the idle-reboot window an OLT sets with a7/002a or a7/002b: from
 * the start of the window, by the clock the OLT set, it looks at the
 * traffic of the user ports every five minutes; quiet for a quarter of an
 * hour and it says 1 and reboots, busy until a round comes within a minute
 * of the end and it says 0. Nothing is measured here and nothing reboots:
 * every round is a busy one, and a window ends in the event that says 0,
 * once a day, when the OLT has set both a window and the time. */
void kt_tick(struct oam_link *l, void *priv, uint32_t now_ms);

#endif

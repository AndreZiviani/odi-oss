/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The TK extended OAM (OUI 00:0D:B6), as the ONT of a KT line answers it.
 *
 * It is the extended OAM of the Teknovus EPON chips, which an OLT of that
 * family manages an ONU with whatever chip the ONU has. The stock firmware
 * of this stick holds a fixed table of 60 requests and their answers for
 * it, in a part of its OAM daemon that it never runs: all it has, and it
 * leaves an OLT without an answer as soon as it asks for one attribute
 * more, or sets another value. This file answers the way the ONT of a KT
 * line does: that way was taken from the firmware of such an ONT, analysed
 * as a black box like the stock firmware of this stick (docs/EPON.md), and
 * is held against a trace of that ONT on its line.
 *
 * A request is an opcode and what belongs to it:
 *
 *   01 get, 03 set   descriptors: branch 06 names the object the ones
 *                    behind it are about, branch 07 is an attribute, branch
 *                    09 an action. A get has three bytes a descriptor, a
 *                    set a length and a value behind them. The list is
 *                    walked as that ONT walks it: the same order, the same
 *                    bytes where it has nothing to say, the same places
 *                    where it stops. The answer (opcode 02, 04) repeats
 *                    each descriptor with its value, or with the one byte 80.
 *   00               the information message: answered with what this ONU
 *                    is (a firmware number, a name, the MAC address of the
 *                    link, how many ports it has).
 *   05, 06           the multicast request: answered with four of its own
 *                    bytes.
 *
 * What the values are: for an attribute that ONT was seen to answer on its
 * line, what it answered; for the others it has, what it answers when
 * nothing was set.
 *
 * A set is answered and nothing is programmed, as everywhere in this
 * daemon (docs/EPON.md). What it asked for is kept the way that ONT keeps
 * it, so that the gets behind it read what they read there, and it is told
 * in the log and the status (util.h). A request that gets no answer is
 * counted and kept there too.
 *
 * KT OAM, which Korea Telecom runs on top of this, is kt.h.
 *
 * No syscall, no clock. test/epon_tk_test.c runs it on the host, against
 * every request and answer of the stock table and of the trace
 * (test/epon_pairs.c) among others.
 */
#ifndef ODI_EPON_TK_H
#define ODI_EPON_TK_H

#include "util.h"

#define TK_PORTS        UTIL_PORTS
#define TK_SETS         96      /* places for what the OLT set */
#define TK_SET_KEEP     44      /* bytes of a value that are kept */
#define TK_NAME_MAX     63      /* the name of an information answer: 64 bytes, NUL ended */
#define TK_VLANS        8       /* VLANs of a port that are kept for a read back */

struct tk_vlan {
	uint16_t vid;
	uint8_t  mode;                  /* 2 or 1, as it was set */
};

struct tk_counters {
	uint32_t gets, sets;            /* requests answered */
	uint32_t attrs;                 /* descriptors answered with a value */
	uint32_t unknown;               /* descriptors answered 80: no such attribute */
	uint32_t others;                /* information messages and multicast requests answered */
};

struct tk {
	struct util u;                  /* the hooks, what the OLT set, what got no answer (util.h) */
	struct util_set set[TK_SETS];
	uint8_t mac[6];                 /* the address of the link, for the information answer */
	uint8_t fw[2];                  /* the firmware number */
	char name[TK_NAME_MAX + 1];     /* the name of the information answer */
	/* The OLT enabled (1) or disabled (0) user traffic: actions 00a2
	 * and 00a3. NULL: acknowledged like every other set. */
	void (*traffic)(void *ctx, int on);
	void *traffic_ctx;

	/* What a get reads back, as that ONT keeps it. Index 0 of the
	 * per-port ones is the ONU as a whole (port 0 or 16). */
	uint16_t report_threshold;
	uint16_t mac_limit[TK_PORTS + 1];
	uint16_t age;
	uint8_t  learn_mode;
	uint8_t  bridge_mode;
	uint8_t  admin[TK_PORTS + 1];
	uint8_t  autoneg[TK_PORTS + 1];
	uint8_t  pause[TK_PORTS + 1];
	uint16_t tech[TK_PORTS + 1];
	uint8_t  shaper[TK_PORTS + 1][13];
	uint8_t  policer[TK_PORTS + 1][7];
	uint16_t pvid[TK_PORTS + 1];
	uint8_t  vlans[TK_PORTS + 1];
	struct tk_vlan vlan[TK_PORTS + 1][TK_VLANS];
	uint8_t  mc_robust, mc_groups, mc_queue[TK_PORTS];
	struct tk_counters cnt;
};

/* mac is the address of the link (NULL: zeros), fw (two bytes) and name
 * (at most TK_NAME_MAX characters, cut there) what this ONU calls itself in
 * the information answer and in the attributes of that name: NULL for what
 * the stock firmware of this stick says, 6716 and 4GEONU. The hooks of
 * t->u (util_note(), util_hw()) are set after it. */
void tk_init(struct tk *t, const uint8_t mac[6], const uint8_t *fw, const char *name);
/* The one thing a TK set does besides being acknowledged, for who asks for
 * it: the ONT of the line passes no user frame before its OLT enables
 * traffic, and fn is told when that happens; and told 0 when the link
 * starts over. */
void tk_traffic(struct tk *t, void (*fn)(void *ctx, int on), void *ctx);

/* The extension, for oam_link_org_add(): o is filled, t is its priv. */
void tk_org(struct oam_org *o, struct tk *t);
/* The pdu handler of struct oam_org, for a test to call directly. */
uint32_t tk_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		uint8_t *out, uint32_t room, uint32_t now_ms);
/* The link starts over: what the OLT set is forgotten. */
void tk_reset(struct oam_link *l, void *priv);

#endif

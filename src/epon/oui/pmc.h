/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* PMC OAM (OUI 00:0C:D5), one of the two organisation extensions the ONT
 * of a KT line answers besides TK and KT (dasan.h is the other). The OUI
 * is registered to Passave, whose EPON chips became PMC-Sierra's: an OLT
 * built on such a chip manages its ONTs through it.
 *
 * A request is an opcode, the low byte first, with its arguments behind
 * it: eighteen of them, gets and sets of the user port, of classification
 * rules, of address learning, a loopback and a reset. The answer is the
 * request again with a mark in it and what a get reads behind the opcode.
 * In front of that, a fixed exchange by which such an OLT finds out what
 * kind of ONU it has: five answers taken in turn.
 *
 * What it answers is what that ONT answers, taken from its firmware as a
 * black box like the rest (docs/EPON.md); no line was there to hold it
 * against, as there was for TK and KT. What this image does with it is
 * what it does everywhere: a set is answered and nothing is programmed,
 * and what it asked for is told (util.h), in a line for the log when it
 * is new or has changed, every time for an order (reset, clear the
 * counters), and in a list for the status. A reset does not reboot the
 * stick.
 *
 * No syscall, no clock; test/epon_pmc_test.c runs it on the host.
 */
#ifndef ODI_EPON_PMC_H
#define ODI_EPON_PMC_H

#include "util.h"

#define PMC_SETS        24      /* places for what the OLT set, one an opcode */

struct pmc {
	struct util u;                  /* the hooks and what the OLT set (util.h) */
	uint8_t  sense;                 /* capability requests so far, modulo 5 */
	uint8_t  to_cpu, datapath;      /* the user port, as the last set left it */
	uint8_t  rule_action[4];        /* of the last rule added */
	uint8_t  pri[8];                /* of the last priority rule added */
	struct util_set set[PMC_SETS];
	uint32_t answered;              /* opcodes answered */
	uint32_t sensed;                /* answers of the fixed exchange */
	uint32_t unknown;               /* opcodes that ONT does not have */
	uint32_t dropped;               /* requests it does not answer */
};

/* The hook of d->u (util_note()) is set after it; util_set_line() of d->u
 * lists what the OLT set. */
void pmc_init(struct pmc *d);
void pmc_org(struct oam_org *o, struct pmc *d);
uint32_t pmc_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		      uint8_t *out, uint32_t room, uint32_t now_ms);

#endif

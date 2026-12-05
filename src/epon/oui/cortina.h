/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The organisation extension 00:A1:02, one of the two small ones the stock
 * firmware answers besides CTC (gcom.h is the other). The OUI is in no
 * public registry; the stock firmware has it as the OAM of Cortina, a
 * maker of EPON chips.
 *
 * A get and a set in the CTC descriptor grammar (ctc.h: the same object
 * instances, branches and end marker), of two variables of an Ethernet
 * port: storm control (C7/0013) and the MAC table (C7/0103, get only).
 *
 * What it answers is what the stock firmware answers. What this image does
 * with it is the same as for the CTC data-path settings:
 *
 *   - storm control is kept and read back, and not programmed. The port it
 *     is about is the host port, the only way into the stick, and a filter
 *     on its broadcast is not something an OLT gets to set here. What was
 *     asked is told as the other extensions tell what an OLT set (util.h);
 *   - the MAC table reads empty, as it does under the stock firmware on
 *     this chip (it walks the table on another chip only).
 *
 * It neither takes nor sends an Information TLV. No syscall, no clock;
 * test/epon_cortina_test.c runs it on the host.
 */
#ifndef ODI_EPON_CORTINA_H
#define ODI_EPON_CORTINA_H

#include "ctc.h"
#include "util.h"

#define CORTINA_SETS    2       /* places for what the OLT set */

/* Storm control of a port as the OLT left it: the classes it is on for
 * (bit 0, 1, 2: three kinds of flooded frames), 0 for off, and the rate. */
#define CORTINA_STORM_ENABLE      0x40
#define CORTINA_STORM_CLASSES     0x07

struct cortina {
	struct util u;                  /* the hook and what the OLT set (util.h) */
	struct util_set set[CORTINA_SETS];
	uint8_t  storm_types;           /* 0: off */
	uint32_t storm_rate;            /* 24 bits */
	uint32_t get_req, set_req;
	uint32_t answered;              /* requests that got a reply */
	uint32_t skipped;               /* variables this end does not have */
};

/* The hook of a->u (util_note()) is set after it. */
void cortina_init(struct cortina *a);
void cortina_org(struct oam_org *o, struct cortina *a);
uint32_t cortina_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		      uint8_t *out, uint32_t room, uint32_t now_ms);

#endif

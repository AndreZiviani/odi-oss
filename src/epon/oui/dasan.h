/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Dasan OAM (OUI 00:D0:CB, registered to Dasan), one of the two
 * organisation extensions the ONT of a KT line answers besides TK and KT
 * (pmc.h is the other). An OLT of that make manages its ONTs through it.
 *
 * A request is a two-byte flag. Five of them are gets (versions, port
 * settings, port counters, an echo) and are answered; thirteen are sets,
 * which that ONT takes in silence; and two carry a firmware image in
 * blocks, answered once at its end. The image is counted block by block
 * and never kept, checked or written.
 *
 * What it answers is what that ONT answers, taken from its firmware as a
 * black box like the rest (docs/EPON.md); no line was there to hold it
 * against, as there was for TK and KT. What this image does with it is
 * what it does everywhere:
 *
 *   - a set is met with the same silence and nothing is programmed. What
 *     it asked for is told (util.h), in a line for the log when it is new
 *     or has changed, every time for an order (clear the counters, laser
 *     off), and in a list for the status. A laser-off does not darken the
 *     stick;
 *   - a firmware image is never kept: this image has its own way of being
 *     upgraded. The OLT is told what that ONT tells it at the end of a
 *     download that went well, or, with OLT_SW_DOWNLOAD=reject, that it is
 *     refused at the start;
 *   - the counters and the link that a get reads are the hardware's own,
 *     read only: the first user port is the host port, and the three
 *     others that ONT has count nothing and have no link.
 *
 * No syscall, no clock; test/epon_dasan_test.c runs it on the host.
 */
#ifndef ODI_EPON_DASAN_H
#define ODI_EPON_DASAN_H

#include "util.h"

#define DASAN_SETS      24      /* places for what the OLT set, one a flag */

#define DASAN_IMAGE_MAX         0x100000u       /* the largest image that ONT takes */
#define DASAN_IMAGE_BLOCK       1400u           /* and the largest block of one */

struct dasan {
	struct util u;                  /* the hooks and what the OLT set (util.h) */
	/* The LLID of the link, 0 when it has none. NULL: 0. */
	int (*llid)(void *ctx);
	void *llid_ctx;
	uint8_t  fw[2];                 /* the firmware number, as tk.h has it */
	char     name[17];              /* the product name: sixteen bytes of it */
	uint8_t  image_refuse;          /* 1: OLT_SW_DOWNLOAD=reject */
	uint8_t  loop_on;               /* loop detection, as the last set left it */
	uint8_t  image_open;            /* a download was started */
	uint32_t image_size, image_got;
	struct util_set set[DASAN_SETS];
	uint32_t answered;              /* flags answered */
	uint32_t silent;                /* sets taken in silence */
	uint32_t unknown;               /* flags that ONT does not have */
	uint32_t images;                /* downloads taken to their end and dropped */
	uint32_t image_blocks;
};

/* fw and name are what the version gets read: NULL for the ones of the
 * stock table (tk.h). */
void dasan_init(struct dasan *c, const uint8_t *fw, const char *name, int image_refuse);
/* Where the answers get the LLID of the link from. The hooks of c->u
 * (util_note(), util_hw()) are set after dasan_init() like it;
 * util_set_line() of c->u lists what the OLT set. */
void dasan_llid(struct dasan *c, int (*fn)(void *ctx), void *ctx);
void dasan_org(struct oam_org *o, struct dasan *c);
uint32_t dasan_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		      uint8_t *out, uint32_t room, uint32_t now_ms);

#endif

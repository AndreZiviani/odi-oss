/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* GCOM OAM (OUI 00:0F:E9). gcom.h has what it is. */
#include "gcom.h"

/* The answer, r being the request from its OUI on:
 *
 *     0..2    r[0..2], the OUI
 *     3       02
 *     4..7    r[4..7]
 *     8..9    02 00
 *     10..11  r[10..11]
 *     12..13  02 00
 *     14..21  r[14..21]
 *     22..23  02 01
 *
 * The stock firmware builds it without looking at the length of the
 * request or at the room for the answer. Here a byte the request does not
 * have is 0 (an OAMPDU is padded to 42 bytes of data, so on the wire it
 * always has them), and an answer that does not fit is not sent.
 */
uint32_t gcom_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		      uint8_t *out, uint32_t room, uint32_t now_ms)
{
	static const uint8_t fixed[GCOM_REPLY] = {
		[3] = 0x02, [8] = 0x02, [12] = 0x02, [22] = 0x02, [23] = 0x01,
	};
	/* 1: the byte is the request's. */
	static const uint8_t echo[GCOM_REPLY] = {
		1, 1, 1, 0, 1, 1, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0,
	};
	struct gcom *e = priv;
	unsigned i;

	(void)l;
	(void)now_ms;
	if (len < 3 || room < GCOM_REPLY)
		return 0;
	for (i = 0; i < GCOM_REPLY; i++)
		out[i] = echo[i] ? (i < len ? data[i] : 0) : fixed[i];
	e->answered++;
	return GCOM_REPLY;
}

void gcom_org(struct oam_org *o, struct gcom *e)
{
	e->answered = 0;
	o->oui[0] = 0x00;
	o->oui[1] = 0x0f;
	o->oui[2] = 0xe9;
	o->name = "gcom";
	o->priv = e;
	o->info = 0;
	o->pdu = gcom_pdu;
	o->reset = 0;
	o->tick = 0;
}

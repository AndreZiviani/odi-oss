/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The organisation extension 00:0F:E9, one of the two small ones the stock
 * firmware answers besides CTC (cortina.h is the other). The stock firmware
 * has it as the OAM of GCOM, a maker of OLTs; the OUI itself is registered
 * to GW Technologies.
 *
 * One answer to everything: 24 bytes, most of them the request's own,
 * whatever the request says. What it answers is what the stock firmware
 * answers. It neither takes nor sends an Information TLV.
 *
 * No syscall, no clock; test/epon_gcom_test.c runs it on the host.
 */
#ifndef ODI_EPON_GCOM_H
#define ODI_EPON_GCOM_H

#include "link.h"

#define GCOM_REPLY  24u

struct gcom {
	uint32_t answered;
};

void gcom_org(struct oam_org *o, struct gcom *e);
uint32_t gcom_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		      uint8_t *out, uint32_t room, uint32_t now_ms);

#endif

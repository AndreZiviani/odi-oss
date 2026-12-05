/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* OAMPDU parse and build, IEEE 802.3 clause 57. No syscall: oam.h has why. */
#include "oam.h"

static const uint8_t oam_da[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x02 };

int oam_parse(const uint8_t *frame, uint32_t len, struct oam_pdu *p)
{
	unsigned i;

	if (len < OAM_HDR_LEN)
		return -1;
	for (i = 0; i < 6; i++)
		if (frame[OAM_OFF_DA + i] != oam_da[i])
			return -1;
	if (oam_get16(frame + OAM_OFF_TYPE) != OAM_ETHERTYPE ||
	    frame[OAM_OFF_SUBTYPE] != OAM_SUBTYPE)
		return -1;
	p->sa = frame + OAM_OFF_SA;
	p->flags = oam_get16(frame + OAM_OFF_FLAGS);
	p->code = frame[OAM_OFF_CODE];
	p->data = frame + OAM_HDR_LEN;
	p->len = len - OAM_HDR_LEN;
	return 0;
}

uint32_t oam_put_hdr(uint8_t *frame, const uint8_t sa[6], uint16_t flags,
		     uint8_t code)
{
	unsigned i;

	for (i = 0; i < 6; i++) {
		frame[OAM_OFF_DA + i] = oam_da[i];
		frame[OAM_OFF_SA + i] = sa[i];
	}
	oam_put16(frame + OAM_OFF_TYPE, OAM_ETHERTYPE);
	frame[OAM_OFF_SUBTYPE] = OAM_SUBTYPE;
	oam_put16(frame + OAM_OFF_FLAGS, flags);
	frame[OAM_OFF_CODE] = code;
	return OAM_HDR_LEN;
}

uint32_t oam_pad(uint8_t *frame, uint32_t len, uint32_t max)
{
	while (len < OAM_MIN_FRAME && len < max)
		frame[len++] = 0;
	return len;
}

void oam_put_info(uint8_t *p, uint8_t type, const struct oam_info *info)
{
	unsigned i;

	p[0] = type;
	p[1] = OAM_INFO_TLV_LEN;
	p[2] = info->version;
	oam_put16(p + 3, info->revision);
	p[5] = info->state;
	p[6] = info->config;
	oam_put16(p + 7, info->pdu_size);
	for (i = 0; i < 3; i++)
		p[9 + i] = info->oui[i];
	for (i = 0; i < 4; i++)
		p[12 + i] = info->vendor[i];
}

void oam_get_info(const uint8_t *p, struct oam_info *info)
{
	unsigned i;

	info->version = p[2];
	info->revision = oam_get16(p + 3);
	info->state = p[5];
	info->config = p[6];
	info->pdu_size = oam_get16(p + 7);
	for (i = 0; i < 3; i++)
		info->oui[i] = p[9 + i];
	for (i = 0; i < 4; i++)
		info->vendor[i] = p[12 + i];
}

int oam_tlv_next(const uint8_t *data, uint32_t len, uint32_t *off,
		 uint8_t *type, const uint8_t **body, uint32_t *blen)
{
	uint32_t o = *off, l;

	if (o >= len || data[o] == OAM_TLV_END)
		return 0;
	if (len - o < 2)
		return -1;
	l = data[o + 1];
	if (l < 2 || l > len - o)
		return -1;
	*type = data[o];
	*body = data + o + 2;
	*blen = l - 2;
	*off = o + l;
	return 1;
}

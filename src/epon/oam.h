/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The OAM sublayer wire format, IEEE 802.3 clause 57, and nothing else.
 *
 * An EPON ONU is managed through OAMPDUs: slow-protocol frames (EtherType
 * 0x8809, subtype 3) the OLT exchanges with each logical link. This header
 * holds the frame layout and the parsers over it; they touch no syscall, so
 * the whole of it runs under qemu with no device (test/pdu_test.c). The
 * discovery state machine is disc.h, the organisation-specific extensions
 * the OLT provisions the ONU with are org.h and the files behind it.
 *
 * Offsets are from the first byte of the destination address. Nothing here
 * carries or expects the FCS: the kernel hands frames up without it and the
 * switch adds it on the way out.
 */
#ifndef ODI_EPON_OAM_H
#define ODI_EPON_OAM_H

#include <stdint.h>

#define OAM_ETHERTYPE       0x8809      /* Slow Protocols */
#define OAM_SUBTYPE         0x03        /* OAM, among the slow protocols */

/* DA 6, SA 6, type 2, subtype 1, flags 2, code 1. */
#define OAM_OFF_DA          0
#define OAM_OFF_SA          6
#define OAM_OFF_TYPE        12
#define OAM_OFF_SUBTYPE     14
#define OAM_OFF_FLAGS       15
#define OAM_OFF_CODE        17
#define OAM_HDR_LEN         18

/* A frame is padded to the 60 bytes Ethernet asks for (64 with the FCS) and
 * never exceeds what both ends announced; 1518 with the FCS is the most the
 * standard allows (57.4.2), so 1514 here. */
#define OAM_MIN_FRAME       60
#define OAM_MAX_FRAME       1514
#define OAM_MAX_PDU_SIZE    1518        /* as announced: the FCS counts */

/* Flags field (57.4.2.1). Local Stable/Evaluating encode one two-bit value:
 * 0 unsatisfied, 1 (evaluating) not completed, 2 (stable) completed. The
 * remote pair is the peer own pair, echoed. */
#define OAM_F_LINK_FAULT    0x0001
#define OAM_F_DYING_GASP    0x0002
#define OAM_F_CRITICAL_EVT  0x0004
#define OAM_F_LOCAL_EVAL    0x0008
#define OAM_F_LOCAL_STABLE  0x0010
#define OAM_F_REMOTE_EVAL   0x0020
#define OAM_F_REMOTE_STABLE 0x0040

/* Code field (57.4.2.2). */
#define OAM_CODE_INFO       0x00
#define OAM_CODE_EVENT      0x01
#define OAM_CODE_VAR_REQ    0x02
#define OAM_CODE_VAR_RESP   0x03
#define OAM_CODE_LOOPBACK   0x04
#define OAM_CODE_ORG        0xfe

/* Information TLV types (57.5.2). */
#define OAM_TLV_END         0x00
#define OAM_TLV_LOCAL       0x01
#define OAM_TLV_REMOTE      0x02
#define OAM_TLV_ORG         0xfe
#define OAM_INFO_TLV_LEN    16          /* a Local or Remote Information TLV */

/* State field of an Information TLV (57.5.2.1): what the sender does with
 * frames that are not OAMPDUs. */
#define OAM_PARSER_FWD      0x00
#define OAM_PARSER_LB       0x01
#define OAM_PARSER_DISCARD  0x02
#define OAM_PARSER_MASK     0x03
#define OAM_MUX_DISCARD     0x04

/* OAM configuration field (57.5.2.1). */
#define OAM_CFG_ACTIVE      0x01
#define OAM_CFG_UNIDIR      0x02
#define OAM_CFG_LOOPBACK    0x04
#define OAM_CFG_EVENTS      0x08
#define OAM_CFG_VARS        0x10

/* Variable descriptors and containers (57.6): branch, leaf, then in a
 * container a width, where bit 7 set makes it an indication and no value
 * follows. Width 0 stands for 128 bytes. */
#define OAM_BRANCH_END      0x00
#define OAM_BRANCH_OBJECT   0x03
#define OAM_BRANCH_PACKAGE  0x04
#define OAM_BRANCH_ATTR     0x07
#define OAM_BRANCH_ACTION   0x09
#define OAM_VAR_INDICATION  0x80
#define OAM_VAR_E_TOO_LONG  0x81        /* length error */
#define OAM_VAR_E_NO_ATTR   0xa1        /* attribute->unsupported */

/* Loopback Control commands (57.4.3.5). */
#define OAM_LB_ENABLE       0x01
#define OAM_LB_DISABLE      0x02

static inline uint16_t oam_get16(const uint8_t *p)
{
	return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static inline uint32_t oam_get32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | p[3];
}

static inline void oam_put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static inline void oam_put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

/* The body of a Local or Remote Information TLV. The 16-bit members come
 * first so the struct has no padding: two of them are compared byte for
 * byte (disc.c). */
struct oam_info {
	uint16_t revision;      /* bumped whenever the rest changes */
	uint16_t pdu_size;      /* largest OAMPDU, FCS included, 11 bits */
	uint8_t  version;       /* 0x01 */
	uint8_t  state;         /* OAM_PARSER_*, OAM_MUX_DISCARD */
	uint8_t  config;        /* OAM_CFG_* */
	uint8_t  oui[3];
	uint8_t  vendor[4];
};

/* One received OAMPDU. The pointers are into the frame it was parsed from. */
struct oam_pdu {
	const uint8_t *sa;
	uint16_t flags;
	uint8_t  code;
	const uint8_t *data;    /* what follows the code */
	uint32_t len;
};

/* 0 and *p filled, or -1 for a frame that is not an OAMPDU: too short, not
 * the slow-protocol address and type, or another subtype. */
int oam_parse(const uint8_t *frame, uint32_t len, struct oam_pdu *p);

/* The 18 header bytes into frame. Returns OAM_HDR_LEN. */
uint32_t oam_put_hdr(uint8_t *frame, const uint8_t sa[6], uint16_t flags,
		     uint8_t code);

/* Zero-fills a frame of len bytes up to OAM_MIN_FRAME; returns the length
 * to send. max is the room in frame. */
uint32_t oam_pad(uint8_t *frame, uint32_t len, uint32_t max);

/* One Information TLV at p (type and length included), 16 bytes. */
void oam_put_info(uint8_t *p, uint8_t type, const struct oam_info *info);
/* The reverse, from the 16 bytes of a TLV whose type and length the caller
 * checked. */
void oam_get_info(const uint8_t *p, struct oam_info *info);

/* The TLVs of an Information OAMPDU, one at a time: *off starts at 0 and is
 * advanced past each TLV returned. Returns 1 with *type, *body (past the two
 * header bytes) and *blen, 0 at the end marker or the end of the data, -1 on
 * a TLV whose length runs past the data or is below 2. */
int oam_tlv_next(const uint8_t *data, uint32_t len, uint32_t *off,
		 uint8_t *type, const uint8_t **body, uint32_t *blen);

#endif

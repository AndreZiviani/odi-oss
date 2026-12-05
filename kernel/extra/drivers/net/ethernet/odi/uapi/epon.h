/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The EPON side of the driver ABI: what oamd (src/epon) and the kernel
 * (odi_epon.c, odi_omci.c) say to each other.
 *
 * It rides the netlink socket omcid already uses for OMCI (odi_omci_wire.h,
 * src/omci/nl.h), with a redirect type and a command range of its own. All
 * of it is ours: the stock firmware carries the same three things (OAM
 * frames, link events, driver calls) another way.
 *
 * OAM frames and link events, kernel to oamd: one netlink message a
 * delivery, ODI_EPON_RX_PREFIX bytes ahead of the payload:
 *
 *     [0]  kind       ODI_EPON_RX_OAM or ODI_EPON_RX_EVENT
 *     [1]  LLID index the logical link (0..ODI_EPON_LLIDS-1)
 *     [2]  event      ODI_EPON_EV_*, 0 for a frame
 *     [3]  0
 *
 * then, for ODI_EPON_RX_OAM, the frame as it left the switch: destination
 * address first, no FCS.
 *
 * oamd to the kernel: an OP_SEND to ODI_EPON_REDIRECT_TYPE whose payload is
 * ODI_EPON_TX_PREFIX bytes and the frame:
 *
 *     [0]  kind       ODI_EPON_TX_OAM: send it now, on the OAM stream of
 *                     the link; ODI_EPON_TX_DYING_GASP: queue it where the
 *                     MAC keeps the frame it sends when the power goes
 *     [1]  LLID index
 *     [2..3] 0
 *
 * Driver calls: an OP_CMD whose command number is ODI_EPON_CMD_BASE or
 * above, with one of the structs below as its argument. A get fills the
 * struct in place. Every field is big-endian on the wire because the CPU
 * is; the structs hold only fixed-width members and no padding.
 */
#ifndef ODI_UAPI_EPON_H
#define ODI_UAPI_EPON_H

/* Kernel-portable, as the other headers of this directory. */
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define ODI_EPON_REDIRECT_TYPE	2u	/* OMCI is 1, IGMP 4 */
#define ODI_EPON_LLIDS		8u	/* entries of the LLID table */
#define ODI_EPON_LLID_NONE	0x7fffu	/* the LLID of an unregistered entry */
/* The largest frame either way: an OAMPDU of 1518 bytes without its FCS. */
#define ODI_EPON_FRAME_MAX	1514u

#define ODI_EPON_RX_PREFIX	4u
#define ODI_EPON_RX_OAM		1u
#define ODI_EPON_RX_EVENT	2u

#define ODI_EPON_TX_PREFIX	4u
#define ODI_EPON_TX_OAM		1u
#define ODI_EPON_TX_DYING_GASP	2u

/* Link events. The kernel has already marked the LLID entries
 * unregistered when it says LOS or DEREGISTERED. */
#define ODI_EPON_EV_LOS		1u	/* the light went */
#define ODI_EPON_EV_SIGNAL	2u	/* the light is back */
#define ODI_EPON_EV_REGISTERED	3u	/* the MAC completed a registration */
#define ODI_EPON_EV_DEREGISTERED 4u	/* REGISTER with the Deregister flag */
#define ODI_EPON_EV_REFUSED	5u	/* REGISTER with the Nack flag */

#define ODI_EPON_CMD_BASE	0x1000u

/* ODI_EPON_CMD_STATUS (get): the link as the hardware has it. */
#define ODI_EPON_CMD_STATUS	0x1000u
struct odi_epon_status {
	uint32_t active;	/* 1 once the boot made the PON port an EPON one
				 * and activated it (the eponact verb) */
	uint32_t los;		/* 1: no light */
	uint32_t laser;		/* 1: the laser is lit */
	uint32_t chip_id;	/* the chip id word of the switch */
	uint32_t chip_rev;	/* its revision */
	uint32_t uni_link;	/* 1: the host port has a link */
};

/* ODI_EPON_CMD_LLID_GET (get, idx in) and ODI_EPON_CMD_LLID_SET (set). A
 * set with valid 0 is how a registration is dropped: the data flows of the
 * link stop with it. */
#define ODI_EPON_CMD_LLID_GET	0x1001u
#define ODI_EPON_CMD_LLID_SET	0x1002u
struct odi_epon_llid_arg {
	uint32_t idx;
	uint32_t valid;
	uint32_t llid;
	uint8_t mac[6];
	uint8_t pad[2];		/* 0 */
};

/* ODI_EPON_CMD_REGISTER (set): give entry idx this MAC, mark it
 * unregistered and ask the MAC to register it at the next discovery
 * window. -ENETDOWN before the boot activated the port, -EPERM while the
 * laser is off, -EADDRNOTAVAIL for a group or an all-zero address. */
#define ODI_EPON_CMD_REGISTER	0x1003u
struct odi_epon_register_arg {
	uint32_t idx;
	uint8_t mac[6];
	uint8_t pad[2];		/* 0 */
};

/* ODI_EPON_CMD_FEC_GET (get) and ODI_EPON_CMD_FEC_SET (set): forward error
 * correction, each direction 0 or 1. */
#define ODI_EPON_CMD_FEC_GET	0x1004u
#define ODI_EPON_CMD_FEC_SET	0x1005u
struct odi_epon_fec_arg {
	uint32_t us;
	uint32_t ds;
};

/* ODI_EPON_CMD_CHURN_KEY (set): the downstream decryption key of a link,
 * one of the two the MAC holds per link. */
#define ODI_EPON_CMD_CHURN_KEY	0x1006u
struct odi_epon_churn_arg {
	uint32_t idx;
	uint32_t key_idx;	/* 0 or 1 */
	uint8_t key[3];
	uint8_t pad;		/* 0 */
};

/* ODI_EPON_CMD_OAM (set): what OAM discovery and Loopback Control ask of
 * the PON port. */
#define ODI_EPON_CMD_OAM	0x1007u
#define ODI_EPON_OAM_UP		1u	/* discovery complete: the multiplexer forwards */
#define ODI_EPON_OAM_DOWN	2u	/* discovery lost: accepted, nothing is written */
#define ODI_EPON_OAM_LOOPBACK_ON  3u
#define ODI_EPON_OAM_LOOPBACK_OFF 4u
/* The upstream data flows of the link held closed, now and at every
 * registration, until an OPEN: for an OLT that says when user traffic may
 * start. OAM and MPCP are not data and are never held. */
#define ODI_EPON_OAM_DATA_HOLD	5u
#define ODI_EPON_OAM_DATA_OPEN	6u
struct odi_epon_oam_arg {
	uint32_t idx;
	uint32_t what;
};

/* ODI_EPON_CMD_TX_POWER (set): the laser off for a while, as an OLT may
 * ask. seconds 0 lights it again (only if the boot lit it before), 0xffff
 * leaves it off until a set with 0, anything between is a time after which
 * the kernel lights it again by itself. */
#define ODI_EPON_CMD_TX_POWER	0x1008u
struct odi_epon_tx_power_arg {
	uint32_t seconds;
};

#endif

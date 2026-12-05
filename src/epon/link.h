/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* One logical link of the ONU: what keeps it registered and answers its OAM.
 *
 * MPCP itself (the discovery GATE, REGISTER_REQ, REGISTER, REGISTER_ACK and
 * the grants after them) is done by the EPON MAC of the chip. Software only
 * gives the LLID table entry its MAC address, asks the MAC to register, and
 * finds out that it worked the way the stock firmware does: the OLT starts
 * OAM discovery on the new link. So this file
 *
 *   - asks for registration while there is light and the OLT has not been
 *     heard: one second after the light is seen, then every three seconds
 *     (each try first marks the LLID entry unregistered), and not for a
 *     minute after the OLT refused the ONU (a REGISTER with the Nack flag);
 *   - runs OAM discovery (disc.h) and answers every Information OAMPDU of
 *     the OLT at once, as the stock firmware does, on top of the keep-alive
 *     of the standard;
 *   - answers Variable Request, Loopback Control and the organisation
 *     specific OAMPDUs, the last through the extensions registered here
 *     (org handlers: the OLT provisions the ONU through them);
 *   - drops the registration and starts over when the OLT falls silent for
 *     five seconds, when the light goes, or when the OLT deregisters it.
 *
 * No syscall and no clock: the hardware is the oam_hw calls, time is passed
 * in milliseconds. test/epon_link_test.c runs it on the host.
 */
#ifndef ODI_EPON_LINK_H
#define ODI_EPON_LINK_H

#include "oam.h"
#include "disc.h"

#define OAM_REG_FIRST_MS    1000u       /* light, then the first try */
#define OAM_REG_RETRY_MS    3000u       /* between tries */
#define OAM_REG_SILENT_MS   60000u      /* no try after a refusal */
#define OAM_ORG_MAX         8
/* Room for the answers of the extensions to one Information OAMPDU. */
#define OAM_ORG_INFO_ROOM   128

struct oam_link;

/* What a link needs from the hardware. Each returns 0 or a negative errno;
 * a link carries on after a failure and counts it. */
struct oam_hw {
	void *ctx;
	/* Send a frame (no FCS) on this logical link. */
	int (*send)(void *ctx, unsigned idx, const uint8_t *frame, uint32_t len);
	/* Give the LLID entry this MAC, mark it unregistered and ask the MAC
	 * to register at the next discovery window. */
	int (*reg_start)(void *ctx, unsigned idx, const uint8_t mac[6]);
	/* Mark the LLID entry unregistered. */
	int (*reg_drop)(void *ctx, unsigned idx);
	/* Remote loopback of the PON port on (1) or off (0). */
	int (*loopback)(void *ctx, unsigned idx, int on);
	/* OAM discovery completed (1) or was lost (0). */
	int (*oam_up)(void *ctx, unsigned idx, int up);
};

/* One organisation extension: its OUI and what it does with the two things
 * the standard leaves to it. Both handlers write an answer at out (at most
 * room bytes) and return its length, 0 for none.
 *
 *   info  an Organization Specific Information TLV of this OUI arrived;
 *         body is the TLV after its type and length (OUI first). The answer
 *         is a whole TLV, type and length included.
 *   pdu   an Organization Specific OAMPDU of this OUI arrived; data is what
 *         follows the code (OUI first). The answer is the data of the reply.
 *   reset the link starts over: forget what the OLT set up.
 *   tick  time passes (every call of oam_link_tick()).
 */
struct oam_org {
	uint8_t oui[3];
	const char *name;
	void *priv;
	uint32_t (*info)(struct oam_link *l, void *priv, const uint8_t *body,
			 uint32_t blen, uint8_t *out, uint32_t room);
	uint32_t (*pdu)(struct oam_link *l, void *priv, const uint8_t *data,
			uint32_t len, uint8_t *out, uint32_t room, uint32_t now_ms);
	void (*reset)(struct oam_link *l, void *priv);
	void (*tick)(struct oam_link *l, void *priv, uint32_t now_ms);
};

struct oam_link_counters {
	uint32_t rx, tx;
	uint32_t rx_info, tx_info;
	uint32_t rx_org, tx_org;
	uint32_t rx_var, rx_loopback, rx_event, rx_other;
	uint32_t dropped;               /* not an OAMPDU, or malformed */
	uint32_t unanswered;            /* a request no answer was sent for */
	uint32_t lost_links;            /* the OLT fell silent */
	uint32_t reg_tries;
	uint32_t reg_refused;
	uint32_t deregistered;
	uint32_t los;
	uint32_t completions;           /* OAM discovery completed */
	uint32_t hw_errors;
	uint32_t unknown_org;           /* of an OUI no extension answers */
};

struct oam_link {
	uint8_t  idx;
	uint8_t  mac[6];
	uint8_t  los;                   /* no light */
	uint8_t  silent;                /* the OLT refused: registration held */
	uint8_t  loopback;
	uint8_t  up;                    /* OAM discovery complete, told to the hw */
	uint8_t  tried;                 /* a registration try since the light */
	uint8_t  n_org;
	uint32_t light_ms;              /* light and no OAM since */
	uint32_t try_ms;                /* the last registration try */
	uint32_t silent_ms;             /* the refusal */
	uint32_t up_ms;                 /* discovery completed at */
	struct oam_disc disc;
	const struct oam_hw *hw;
	const struct oam_org *org[OAM_ORG_MAX];
	struct oam_link_counters cnt;
	/* The last organisation OUI that no extension here answers, and
	 * whether it came as an OAMPDU (1) or as an Information TLV (2): what
	 * to tell whoever tries a line this end does not speak yet. fresh is
	 * set with it and cleared by whoever reports it. */
	uint8_t  unknown_oui[3];
	uint8_t  unknown_kind;
	uint8_t  unknown_fresh;
	uint8_t  txbuf[OAM_MAX_FRAME];
};

/* The link starts with no light. local is the Information TLV this end
 * announces (disc.h). */
void oam_link_init(struct oam_link *l, unsigned idx, const uint8_t mac[6],
		   const struct oam_info *local, const struct oam_hw *hw);

/* 0, or -1 when OAM_ORG_MAX extensions are registered already. */
int oam_link_org_add(struct oam_link *l, const struct oam_org *o);

/* The light went (1) or came back (0). */
void oam_link_los(struct oam_link *l, int los, uint32_t now_ms);
/* The OLT refused the registration (REGISTER, Nack). */
void oam_link_refused(struct oam_link *l, uint32_t now_ms);
/* The OLT deregistered the link (REGISTER, Deregister). */
void oam_link_deregistered(struct oam_link *l, uint32_t now_ms);

/* A frame arrived on this link. */
void oam_link_rx(struct oam_link *l, const uint8_t *frame, uint32_t len,
		 uint32_t now_ms);

/* Time passes: registration tries, the OAM timers, the extensions. Call
 * it at least every 100 ms. */
void oam_link_tick(struct oam_link *l, uint32_t now_ms);

/* For an extension: send an Organization Specific OAMPDU of its own accord
 * (an alarm, say). data starts at the OUI. 0, or -1 when discovery is not
 * complete, the frame does not fit or the send failed. */
int oam_link_send_org(struct oam_link *l, const uint8_t *data, uint32_t len,
		      uint32_t now_ms);

/* Drop the registration and start over, as after a lost link. For an
 * extension the OLT told to re-register, and the CLI. */
void oam_link_restart(struct oam_link *l, uint32_t now_ms);

/* The largest data field of an OAMPDU this link may send: what both ends
 * announced, the header and FCS taken off. */
uint32_t oam_link_max_data(const struct oam_link *l);

/* A 60-byte Information OAMPDU with the Dying Gasp flag, as this link would
 * send it now, into out (60 bytes). Returns 60. */
uint32_t oam_link_dying_gasp(struct oam_link *l, uint8_t *out);

#endif

/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* OAM discovery for one logical link, IEEE 802.3 57.3.2.1, passive mode.
 *
 * An ONU is the passive end: it says nothing until the OLT has sent an
 * Information OAMPDU with its Local Information TLV, then answers with its
 * own and the OLT copy, and discovery is complete once each end reports
 * itself stable about the other. From then on any OAMPDU may be sent, and
 * one Information OAMPDU a second keeps the link alive; five seconds
 * without an OAMPDU from the OLT put it back at the start.
 *
 * Pure state: no syscall, no clock of its own. The caller passes the time in
 * milliseconds (any origin, it only has to advance) and does the sending.
 */
#ifndef ODI_EPON_DISC_H
#define ODI_EPON_DISC_H

#include "oam.h"

/* The states of Figure 57-5. ACTIVE_SEND_LOCAL is not listed: an ONU never
 * runs active mode. */
enum oam_disc_state {
	OAM_DISC_FAULT = 0,
	OAM_DISC_PASSIVE_WAIT,
	OAM_DISC_SEND_LOCAL_REMOTE,
	OAM_DISC_SEND_LOCAL_REMOTE_OK,
	OAM_DISC_SEND_ANY,
};

/* local_pdu of the standard: which OAMPDUs this end may send. */
enum oam_local_pdu {
	OAM_PDU_LF_INFO = 0,    /* Information with Link Fault, no TLV */
	OAM_PDU_RX_INFO,        /* nothing */
	OAM_PDU_INFO,           /* Information only */
	OAM_PDU_ANY,
};

#define OAM_LOST_LINK_MS    5000u       /* local_lost_link_timer */
#define OAM_PDU_PERIOD_MS   1000u       /* pdu_timer */

struct oam_disc {
	enum oam_disc_state state;
	enum oam_local_pdu  local_pdu;
	uint8_t  link_ok;               /* local_link_status */
	uint8_t  remote_valid;          /* remote_state_valid */
	uint8_t  local_satisfied;
	uint8_t  local_stable;
	uint8_t  remote_stable;
	uint16_t remote_flags;          /* Flags of the last OAMPDU received */
	struct oam_info local;
	struct oam_info remote;         /* the peer Local Information TLV */
	uint32_t rx_ms;                 /* arrival of the last OAMPDU */
	uint32_t period_ms;             /* start of the current pdu_timer period */
	uint8_t  sent_in_period;
	uint8_t  info_due;              /* send one now, the timer aside */
	uint32_t completions;           /* entries into SEND_ANY */
	uint32_t lost_links;            /* expiries of the lost-link timer */
};

/* Starts in FAULT with the link down. local is this end's Information TLV
 * body; its revision starts at 0 and oam_disc_local_changed() bumps it. */
void oam_disc_init(struct oam_disc *d, const struct oam_info *local);

/* The logical link came up (registered with the OLT) or went down. Going
 * down forgets the peer. */
void oam_disc_link(struct oam_disc *d, int ok, uint32_t now_ms);

/* Any OAMPDU arrived: restarts the lost-link timer and takes the peer view
 * of this end from its flags. For an Information OAMPDU, info is the peer
 * Local Information TLV when it carried one (NULL otherwise) and satisfied
 * says whether this end accepts it. Returns 1 when the state changed. */
int oam_disc_rx(struct oam_disc *d, uint16_t flags, const struct oam_info *info,
		int satisfied, uint32_t now_ms);

/* Advances the timers. Returns 1 when an Information OAMPDU is due now:
 * the period ran out, or something changed that the peer should hear of.
 * The caller builds and sends it, then calls oam_disc_sent(). */
int oam_disc_tick(struct oam_disc *d, uint32_t now_ms);

/* Whether an OAMPDU of this code may go out in this state (local_pdu).
 *
 * The ten OAMPDUs a second of 57.3.2.2 are not enforced: every OAMPDU but
 * the keep-alive is the answer to one the OLT sent, an OLT provisions an
 * ONU with more than ten requests a second, and a request left unanswered
 * fails the provisioning. The stock firmware answers every one as well. */
int oam_disc_may_send(const struct oam_disc *d, uint8_t code);

/* One OAMPDU went out. */
void oam_disc_sent(struct oam_disc *d, uint8_t code, uint32_t now_ms);

/* The state or configuration in d->local changed: bumps the revision and
 * asks for an Information OAMPDU. */
void oam_disc_local_changed(struct oam_disc *d);

/* The Flags field of an outgoing OAMPDU, without the event bits (dying
 * gasp, critical event), which the caller ors in. */
uint16_t oam_disc_flags(const struct oam_disc *d);

/* Discovery complete: any OAMPDU may be sent. */
static inline int oam_disc_done(const struct oam_disc *d)
{
	return d->state == OAM_DISC_SEND_ANY;
}

const char *oam_disc_state_name(enum oam_disc_state s);

#endif

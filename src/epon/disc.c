/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* OAM discovery, passive mode: the state diagram of IEEE 802.3 Figure 57-5
 * and the transmit rules of 57.3.2.2. disc.h has the contract. */
#include "disc.h"

static void disc_enter(struct oam_disc *d, enum oam_disc_state s)
{
	if (d->state != s && s == OAM_DISC_SEND_ANY)
		d->completions++;
	d->state = s;
	switch (s) {
	case OAM_DISC_FAULT:
		d->local_pdu = d->link_ok ? OAM_PDU_RX_INFO : OAM_PDU_LF_INFO;
		d->local_stable = 0;
		break;
	case OAM_DISC_PASSIVE_WAIT:
		d->local_pdu = OAM_PDU_RX_INFO;
		break;
	case OAM_DISC_SEND_LOCAL_REMOTE:
		d->local_pdu = OAM_PDU_INFO;
		d->local_stable = 0;
		break;
	case OAM_DISC_SEND_LOCAL_REMOTE_OK:
		d->local_pdu = OAM_PDU_INFO;
		d->local_stable = 1;
		break;
	case OAM_DISC_SEND_ANY:
		d->local_pdu = OAM_PDU_ANY;
		break;
	}
}

/* Runs the diagram until no transition is left. Returns 1 if it moved. */
static int disc_run(struct oam_disc *d)
{
	enum oam_disc_state before = d->state;
	int moved;

	do {
		enum oam_disc_state s = d->state;

		if (!d->link_ok) {
			if (s != OAM_DISC_FAULT)
				disc_enter(d, OAM_DISC_FAULT);
		} else if (s == OAM_DISC_FAULT) {
			disc_enter(d, OAM_DISC_PASSIVE_WAIT);
		} else if (s == OAM_DISC_PASSIVE_WAIT) {
			if (d->remote_valid)
				disc_enter(d, OAM_DISC_SEND_LOCAL_REMOTE);
		} else if (s == OAM_DISC_SEND_LOCAL_REMOTE) {
			if (d->local_satisfied)
				disc_enter(d, OAM_DISC_SEND_LOCAL_REMOTE_OK);
		} else if (s == OAM_DISC_SEND_LOCAL_REMOTE_OK) {
			if (!d->local_satisfied)
				disc_enter(d, OAM_DISC_SEND_LOCAL_REMOTE);
			else if (d->remote_stable)
				disc_enter(d, OAM_DISC_SEND_ANY);
		} else {
			if (!d->local_satisfied)
				disc_enter(d, OAM_DISC_SEND_LOCAL_REMOTE);
			else if (!d->remote_stable)
				disc_enter(d, OAM_DISC_SEND_LOCAL_REMOTE_OK);
		}
		moved = d->state != s;
	} while (moved);
	if (d->state != before)
		d->info_due = 1;
	return d->state != before;
}

static void disc_forget_peer(struct oam_disc *d)
{
	unsigned i;
	uint8_t *p = (uint8_t *)&d->remote;

	d->remote_valid = 0;
	d->local_satisfied = 0;
	d->remote_stable = 0;
	d->remote_flags = 0;
	for (i = 0; i < sizeof d->remote; i++)
		p[i] = 0;
}

void oam_disc_init(struct oam_disc *d, const struct oam_info *local)
{
	unsigned i;
	uint8_t *p = (uint8_t *)d;

	for (i = 0; i < sizeof *d; i++)
		p[i] = 0;
	d->local = *local;
	d->local.revision = 0;
	disc_enter(d, OAM_DISC_FAULT);
}

void oam_disc_link(struct oam_disc *d, int ok, uint32_t now_ms)
{
	ok = ok ? 1 : 0;
	if (d->link_ok == ok)
		return;
	d->link_ok = (uint8_t)ok;
	disc_forget_peer(d);
	d->rx_ms = now_ms;
	d->period_ms = now_ms;
	d->sent_in_period = 0;
	/* FAULT is entered again even from FAULT: local_pdu follows the link. */
	disc_enter(d, OAM_DISC_FAULT);
	disc_run(d);
	d->info_due = 0;
}

int oam_disc_rx(struct oam_disc *d, uint16_t flags, const struct oam_info *info,
		int satisfied, uint32_t now_ms)
{
	if (!d->link_ok)
		return 0;
	d->rx_ms = now_ms;
	d->remote_flags = flags;
	/* The peer is stable about this end when it reports its own
	 * discovery complete: Local Stable set, Local Evaluating clear. */
	d->remote_stable = (flags & OAM_F_LOCAL_STABLE) && !(flags & OAM_F_LOCAL_EVAL);
	if (info) {
		const uint8_t *a = (const uint8_t *)info, *b = (const uint8_t *)&d->remote;
		unsigned i, same = d->remote_valid;

		for (i = 0; same && i < sizeof *info; i++)
			same = a[i] == b[i];
		if (!same) {
			d->remote = *info;
			d->info_due = 1;        /* the copy this end echoes changed */
		}
		d->remote_valid = 1;
		d->local_satisfied = satisfied ? 1 : 0;
	}
	return disc_run(d);
}

int oam_disc_tick(struct oam_disc *d, uint32_t now_ms)
{
	if (d->link_ok && d->state != OAM_DISC_FAULT &&
	    d->state != OAM_DISC_PASSIVE_WAIT &&
	    now_ms - d->rx_ms >= OAM_LOST_LINK_MS) {
		d->lost_links++;
		disc_forget_peer(d);
		disc_enter(d, OAM_DISC_FAULT);
		disc_run(d);
		d->info_due = 0;
		d->rx_ms = now_ms;
	}
	if (now_ms - d->period_ms >= OAM_PDU_PERIOD_MS) {
		/* A period that sent nothing owes the peer one OAMPDU. */
		if (!d->sent_in_period)
			d->info_due = 1;
		d->period_ms = now_ms;
		d->sent_in_period = 0;
	}
	if (!d->info_due)
		return 0;
	return oam_disc_may_send(d, OAM_CODE_INFO);
}

int oam_disc_may_send(const struct oam_disc *d, uint8_t code)
{
	if (d->local_pdu == OAM_PDU_RX_INFO)
		return 0;
	if (d->local_pdu != OAM_PDU_ANY && code != OAM_CODE_INFO)
		return 0;
	return 1;
}

void oam_disc_sent(struct oam_disc *d, uint8_t code, uint32_t now_ms)
{
	(void)now_ms;
	if (d->sent_in_period < 0xff)
		d->sent_in_period++;
	if (code == OAM_CODE_INFO)
		d->info_due = 0;
}

void oam_disc_local_changed(struct oam_disc *d)
{
	d->local.revision++;
	d->info_due = 1;
}

uint16_t oam_disc_flags(const struct oam_disc *d)
{
	uint16_t f = 0;

	if (d->local_pdu == OAM_PDU_LF_INFO)
		f |= OAM_F_LINK_FAULT;
	/* Local Stable and Evaluating: stable once this end is satisfied,
	 * evaluating until it has judged the peer, neither when it judged it
	 * and is not satisfied. */
	if (d->local_stable)
		f |= OAM_F_LOCAL_STABLE;
	else if (!d->remote_valid)
		f |= OAM_F_LOCAL_EVAL;
	/* The remote pair is the peer own pair, as last received. */
	if (d->remote_valid) {
		if (d->remote_flags & OAM_F_LOCAL_STABLE)
			f |= OAM_F_REMOTE_STABLE;
		if (d->remote_flags & OAM_F_LOCAL_EVAL)
			f |= OAM_F_REMOTE_EVAL;
	}
	return f;
}

const char *oam_disc_state_name(enum oam_disc_state s)
{
	switch (s) {
	case OAM_DISC_FAULT:                return "fault";
	case OAM_DISC_PASSIVE_WAIT:         return "passive-wait";
	case OAM_DISC_SEND_LOCAL_REMOTE:    return "send-local-remote";
	case OAM_DISC_SEND_LOCAL_REMOTE_OK: return "send-local-remote-ok";
	case OAM_DISC_SEND_ANY:             return "send-any";
	}
	return "?";
}

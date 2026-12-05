/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* One logical link: registration tries and the OAM client. link.h has what
 * it does and why. */
#include "link.h"

static void l_hw(struct oam_link *l, int rc)
{
	if (rc < 0)
		l->cnt.hw_errors++;
}

void oam_link_init(struct oam_link *l, unsigned idx, const uint8_t mac[6],
		   const struct oam_info *local, const struct oam_hw *hw)
{
	uint8_t *p = (uint8_t *)l;
	unsigned i;

	for (i = 0; i < sizeof *l; i++)
		p[i] = 0;
	l->idx = (uint8_t)idx;
	for (i = 0; i < 6; i++)
		l->mac[i] = mac[i];
	l->hw = hw;
	l->los = 1;
	oam_disc_init(&l->disc, local);
}

int oam_link_org_add(struct oam_link *l, const struct oam_org *o)
{
	if (l->n_org >= OAM_ORG_MAX)
		return -1;
	l->org[l->n_org++] = o;
	return 0;
}

/* An organisation this end has no extension for. Told once an OUI and
 * kind: an OLT repeats itself. */
static void l_unknown(struct oam_link *l, const uint8_t *oui, uint8_t kind)
{
	l->cnt.unknown_org++;
	if (l->unknown_kind == kind && l->unknown_oui[0] == oui[0] &&
	    l->unknown_oui[1] == oui[1] && l->unknown_oui[2] == oui[2])
		return;
	l->unknown_oui[0] = oui[0];
	l->unknown_oui[1] = oui[1];
	l->unknown_oui[2] = oui[2];
	l->unknown_kind = kind;
	l->unknown_fresh = 1;
}

static const struct oam_org *l_org(const struct oam_link *l, const uint8_t *oui)
{
	unsigned i;

	for (i = 0; i < l->n_org; i++) {
		const uint8_t *o = l->org[i]->oui;

		if (o[0] == oui[0] && o[1] == oui[1] && o[2] == oui[2])
			return l->org[i];
	}
	return 0;
}

uint32_t oam_link_max_data(const struct oam_link *l)
{
	uint32_t mine = l->disc.local.pdu_size & 0x7ffu, theirs;

	if (l->disc.remote_valid) {
		theirs = l->disc.remote.pdu_size & 0x7ffu;
		if (theirs >= 64 && theirs < mine)
			mine = theirs;
	}
	if (mine > OAM_MAX_PDU_SIZE)
		mine = OAM_MAX_PDU_SIZE;
	/* The header and the FCS are part of the size the ends announce. */
	return mine - OAM_HDR_LEN - 4;
}

/* Sends the len bytes of l->txbuf past the header as an OAMPDU of this code. */
static int l_send(struct oam_link *l, uint8_t code, uint32_t len, uint32_t now_ms)
{
	uint32_t n;
	int rc;

	/* Without light there is no link to send on: the Link Fault
	 * Information of the standard has nowhere to go from an ONU. */
	if (l->los || !oam_disc_may_send(&l->disc, code))
		return -1;
	oam_put_hdr(l->txbuf, l->mac, oam_disc_flags(&l->disc), code);
	n = oam_pad(l->txbuf, OAM_HDR_LEN + len, sizeof l->txbuf);
	rc = l->hw->send(l->hw->ctx, l->idx, l->txbuf, n);
	if (rc < 0) {
		l->cnt.hw_errors++;
		return -1;
	}
	oam_disc_sent(&l->disc, code, now_ms);
	l->cnt.tx++;
	if (code == OAM_CODE_INFO)
		l->cnt.tx_info++;
	else if (code == OAM_CODE_ORG)
		l->cnt.tx_org++;
	return 0;
}

/* The Local Information TLV, the Remote one when the peer is known, extra
 * (the answers of the extensions) and the end marker, at p. Returns the
 * length. */
static uint32_t l_put_info(struct oam_link *l, uint8_t *p, const uint8_t *extra,
			   uint32_t extra_len)
{
	uint32_t n = 0, i;

	oam_put_info(p + n, OAM_TLV_LOCAL, &l->disc.local);
	n += OAM_INFO_TLV_LEN;
	if (l->disc.remote_valid) {
		oam_put_info(p + n, OAM_TLV_REMOTE, &l->disc.remote);
		n += OAM_INFO_TLV_LEN;
	}
	for (i = 0; i < extra_len; i++)
		p[n++] = extra[i];
	p[n++] = OAM_TLV_END;
	return n;
}

static void l_send_info(struct oam_link *l, const uint8_t *extra, uint32_t extra_len,
			uint32_t now_ms)
{
	uint32_t n;

	if (l->disc.local_pdu == OAM_PDU_LF_INFO)
		n = 0;          /* Link Fault: the flags say it all, no TLV */
	else
		n = l_put_info(l, l->txbuf + OAM_HDR_LEN, extra, extra_len);
	l_send(l, OAM_CODE_INFO, n, now_ms);
}

uint32_t oam_link_dying_gasp(struct oam_link *l, uint8_t *out)
{
	uint8_t tlvs[2 * OAM_INFO_TLV_LEN + 1];
	uint32_t n, i, len;

	n = l_put_info(l, tlvs, 0, 0);
	len = oam_put_hdr(out, l->mac, (uint16_t)(oam_disc_flags(&l->disc) | OAM_F_DYING_GASP),
			  OAM_CODE_INFO);
	for (i = 0; i < n; i++)
		out[len++] = tlvs[i];
	return oam_pad(out, len, OAM_MIN_FRAME);
}

/* The registration is gone, or never was: every extension forgets what the
 * OLT set up, loopback ends, and the tries start again. */
static void l_start_over(struct oam_link *l, uint32_t now_ms)
{
	unsigned i;

	if (l->up) {
		l->up = 0;
		l_hw(l, l->hw->oam_up(l->hw->ctx, l->idx, 0));
	}
	if (l->loopback) {
		l->loopback = 0;
		l->disc.local.state = 0;
		l_hw(l, l->hw->loopback(l->hw->ctx, l->idx, 0));
	}
	for (i = 0; i < l->n_org; i++)
		if (l->org[i]->reset)
			l->org[i]->reset(l, l->org[i]->priv);
	l->light_ms = now_ms;
	l->tried = 0;
}

void oam_link_restart(struct oam_link *l, uint32_t now_ms)
{
	l_hw(l, l->hw->reg_drop(l->hw->ctx, l->idx));
	oam_disc_link(&l->disc, 0, now_ms);
	l_start_over(l, now_ms);
	if (!l->los)
		oam_disc_link(&l->disc, 1, now_ms);
}

void oam_link_los(struct oam_link *l, int los, uint32_t now_ms)
{
	los = los ? 1 : 0;
	if (l->los == los)
		return;
	l->los = (uint8_t)los;
	if (los) {
		/* The kernel marked the LLID entries unregistered before it
		 * said so; nothing is written here. */
		l->cnt.los++;
		oam_disc_link(&l->disc, 0, now_ms);
		l_start_over(l, now_ms);
	} else {
		oam_disc_link(&l->disc, 1, now_ms);
		l->light_ms = now_ms;
		l->tried = 0;
	}
}

void oam_link_refused(struct oam_link *l, uint32_t now_ms)
{
	l->cnt.reg_refused++;
	l->silent = 1;
	l->silent_ms = now_ms;
}

void oam_link_deregistered(struct oam_link *l, uint32_t now_ms)
{
	/* The kernel marked the entry unregistered when it saw the REGISTER. */
	l->cnt.deregistered++;
	oam_disc_link(&l->disc, 0, now_ms);
	l_start_over(l, now_ms);
	if (!l->los)
		oam_disc_link(&l->disc, 1, now_ms);
}

/* ---- the OAMPDUs ---------------------------------------------------- */

static void l_rx_info(struct oam_link *l, const struct oam_pdu *p, uint32_t now_ms)
{
	struct oam_info theirs, echo;
	uint8_t extra[OAM_ORG_INFO_ROOM];
	uint32_t off = 0, blen, extra_len = 0;
	const uint8_t *body;
	uint8_t type;
	int have_local = 0, r, was_done = oam_disc_done(&l->disc);

	l->cnt.rx_info++;
	while ((r = oam_tlv_next(p->data, p->len, &off, &type, &body, &blen)) == 1) {
		if (type == OAM_TLV_LOCAL && blen == OAM_INFO_TLV_LEN - 2) {
			oam_get_info(body - 2, &theirs);
			have_local = 1;
		} else if (type == OAM_TLV_REMOTE && blen == OAM_INFO_TLV_LEN - 2) {
			unsigned i, oui_same = 1, vendor_same = 1;

			/* The OLT view of this end. With this OUI and another
			 * vendor word it is talking to another ONU of the same
			 * make on this link: the registration is not ours. */
			oam_get_info(body - 2, &echo);
			for (i = 0; i < 3; i++)
				oui_same &= echo.oui[i] == l->disc.local.oui[i];
			for (i = 0; i < 4; i++)
				vendor_same &= echo.vendor[i] == l->disc.local.vendor[i];
			if (oui_same && !vendor_same) {
				l->cnt.dropped++;
				oam_link_restart(l, now_ms);
				return;
			}
		} else if (type == OAM_TLV_ORG && blen >= 3) {
			const struct oam_org *o = l_org(l, body);

			if (o && o->info && extra_len < sizeof extra)
				extra_len += o->info(l, o->priv, body, blen, extra + extra_len,
						     (uint32_t)sizeof extra - extra_len);
			else if (!o)
				l_unknown(l, body, 2);
		}
	}
	if (r < 0)
		l->cnt.dropped++;       /* the TLVs before the bad one stand */

	/* Any peer configuration is accepted: a passive end has nothing to
	 * refuse, and the OLT decides what it uses. */
	oam_disc_rx(&l->disc, p->flags, have_local ? &theirs : 0, 1, now_ms);

	if (oam_disc_done(&l->disc) && !was_done) {
		l->cnt.completions++;
		l->up_ms = now_ms;
	}
	if (oam_disc_done(&l->disc) && !l->up) {
		l->up = 1;
		l_hw(l, l->hw->oam_up(l->hw->ctx, l->idx, 1));
	}
	/* Every Information OAMPDU that carried the OLT TLV is answered at
	 * once, whatever the period says. */
	if (have_local && oam_disc_may_send(&l->disc, OAM_CODE_INFO))
		l_send_info(l, extra, extra_len, now_ms);
	else if (have_local)
		l->cnt.unanswered++;
}

/* Variable Request (57.4.3.3): this end returns no standard attribute, and
 * says so for each one asked: the descriptor back with the indication
 * "attribute not supported". */
static void l_rx_var(struct oam_link *l, const struct oam_pdu *p, uint32_t now_ms)
{
	uint8_t *out = l->txbuf + OAM_HDR_LEN;
	uint32_t room = oam_link_max_data(l), n = 0, off = 0;

	l->cnt.rx_var++;
	while (off + 3 <= p->len && p->data[off] != OAM_BRANCH_END && n + 5 <= room) {
		out[n++] = p->data[off];
		out[n++] = p->data[off + 1];
		out[n++] = p->data[off + 2];
		out[n++] = OAM_VAR_E_NO_ATTR;
		off += 3;
	}
	out[n++] = OAM_BRANCH_END;
	if (l_send(l, OAM_CODE_VAR_RESP, n, now_ms))
		l->cnt.unanswered++;
}

/* Loopback Control (57.4.3.5). The state this end announces follows: the
 * parser loops back and the multiplexer discards while it is on, and the
 * Information OAMPDU that says so is the acknowledgement. */
static void l_rx_loopback(struct oam_link *l, const struct oam_pdu *p, uint32_t now_ms)
{
	int on;

	l->cnt.rx_loopback++;
	if (p->len < 1 || !oam_disc_done(&l->disc))
		return;
	if (p->data[0] == OAM_LB_ENABLE)
		on = 1;
	else if (p->data[0] == OAM_LB_DISABLE)
		on = 0;
	else
		return;
	if (l->loopback != on) {
		if (l->hw->loopback(l->hw->ctx, l->idx, on) < 0) {
			l->cnt.hw_errors++;
			return;
		}
		l->loopback = (uint8_t)on;
		l->disc.local.state = on ? (OAM_PARSER_LB | OAM_MUX_DISCARD) : 0;
		oam_disc_local_changed(&l->disc);
	}
	l_send_info(l, 0, 0, now_ms);
}

static void l_rx_org(struct oam_link *l, const struct oam_pdu *p, uint32_t now_ms)
{
	const struct oam_org *o;
	uint32_t n;

	l->cnt.rx_org++;
	if (p->len < 3 || !oam_disc_done(&l->disc)) {
		l->cnt.unanswered++;
		return;
	}
	o = l_org(l, p->data);
	if (!o || !o->pdu) {
		if (!o)
			l_unknown(l, p->data, 1);
		l->cnt.unanswered++;
		return;
	}
	n = o->pdu(l, o->priv, p->data, p->len, l->txbuf + OAM_HDR_LEN,
		   oam_link_max_data(l), now_ms);
	if (n && l_send(l, OAM_CODE_ORG, n, now_ms))
		l->cnt.unanswered++;
}

void oam_link_rx(struct oam_link *l, const uint8_t *frame, uint32_t len, uint32_t now_ms)
{
	struct oam_pdu p;

	if (oam_parse(frame, len, &p)) {
		l->cnt.dropped++;
		return;
	}
	l->cnt.rx++;
	/* A frame with no light is one that was on its way up when the light
	 * went: the link it belongs to is gone. */
	if (l->los)
		return;

	switch (p.code) {
	case OAM_CODE_INFO:
		l_rx_info(l, &p, now_ms);
		return;
	case OAM_CODE_VAR_REQ:
		oam_disc_rx(&l->disc, p.flags, 0, 1, now_ms);
		l_rx_var(l, &p, now_ms);
		return;
	case OAM_CODE_LOOPBACK:
		oam_disc_rx(&l->disc, p.flags, 0, 1, now_ms);
		l_rx_loopback(l, &p, now_ms);
		return;
	case OAM_CODE_ORG:
		oam_disc_rx(&l->disc, p.flags, 0, 1, now_ms);
		l_rx_org(l, &p, now_ms);
		return;
	case OAM_CODE_EVENT:
		oam_disc_rx(&l->disc, p.flags, 0, 1, now_ms);
		l->cnt.rx_event++;
		return;
	default:
		oam_disc_rx(&l->disc, p.flags, 0, 1, now_ms);
		l->cnt.rx_other++;
		return;
	}
}

int oam_link_send_org(struct oam_link *l, const uint8_t *data, uint32_t len,
		      uint32_t now_ms)
{
	uint32_t i;

	if (!oam_disc_done(&l->disc) || len > oam_link_max_data(l))
		return -1;
	for (i = 0; i < len; i++)
		l->txbuf[OAM_HDR_LEN + i] = data[i];
	return l_send(l, OAM_CODE_ORG, len, now_ms);
}

void oam_link_tick(struct oam_link *l, uint32_t now_ms)
{
	uint32_t lost = l->disc.lost_links;
	unsigned i;

	if (oam_disc_tick(&l->disc, now_ms) && !l->los)
		l_send_info(l, 0, 0, now_ms);
	if (l->disc.lost_links != lost) {
		/* Five seconds without the OLT: the registration is taken for
		 * gone, and the next try makes sure of it. */
		l->cnt.lost_links++;
		l_hw(l, l->hw->reg_drop(l->hw->ctx, l->idx));
		l_start_over(l, now_ms);
	}

	if (l->silent && now_ms - l->silent_ms >= OAM_REG_SILENT_MS)
		l->silent = 0;

	/* Registration: while there is light and the OLT has not started
	 * OAM on this link. */
	if (!l->los && l->disc.state == OAM_DISC_PASSIVE_WAIT && !l->silent) {
		uint32_t since = l->tried ? now_ms - l->try_ms : now_ms - l->light_ms;
		uint32_t wait = l->tried ? OAM_REG_RETRY_MS : OAM_REG_FIRST_MS;

		if (since >= wait) {
			l->tried = 1;
			l->try_ms = now_ms;
			l->cnt.reg_tries++;
			l_hw(l, l->hw->reg_start(l->hw->ctx, l->idx, l->mac));
		}
	}

	for (i = 0; i < l->n_org; i++)
		if (l->org[i]->tick)
			l->org[i]->tick(l, l->org[i]->priv, now_ms);
}

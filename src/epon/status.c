/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The status of oamd as text. status.h has what it is for. */
#include "status.h"

static void st_c(struct txt *x, char ch)
{
	x_c(x, ch);
}

static void st_s(struct txt *x, const char *s)
{
	x_s(x, s);
}

static void st_x(struct txt *x, uint32_t v, unsigned digits)
{
	x_h(x, v, digits);
}

static void st_kv(struct txt *x, const char *k, const char *v)
{
	x_s(x, k);
	x_c(x, ' ');
	x_s(x, v);
	x_c(x, '\n');
}

static void st_ku(struct txt *x, const char *k, uint32_t v)
{
	x_s(x, k);
	x_c(x, ' ');
	x_u(x, v);
	x_c(x, '\n');
}

static void st_hex(struct txt *x, const char *k, const uint8_t *b, unsigned n, char sep)
{
	x_s(x, k);
	x_c(x, ' ');
	x_bytes(x, b, n, sep);
	x_c(x, '\n');
}

unsigned status_text(const struct status_in *in, char *buf, unsigned max)
{
	static const char *const auth[] = { "none", "waiting", "ok", "failed" };
	static const char *const vlan[] = { "transparent", "tag", "translation", "aggregation",
					    "trunk" };
	const struct util *all[6] = { &in->ctc->u, &in->tk->u, &in->kt->u, &in->pmc->u,
				      &in->dasan->u, &in->cortina->u };
	struct txt x = { buf, 0, max };
	char line[UTIL_LINE_MAX];
	uint32_t noted = 0, unseen = 0;
	unsigned k, i;

	if (!max)
		return 0;
	buf[0] = 0;
	st_kv(&x, "state", in->state);
	st_hex(&x, "mac", in->mac, 6, ':');
	if (in->line_known) {
		st_ku(&x, "signal", in->signal);
		st_ku(&x, "laser", in->laser);
		st_ku(&x, "host_link", in->host_link);
	}
	if (in->llid_known) {
		st_ku(&x, "registered", in->registered);
		st_s(&x, "llid 0x");
		st_x(&x, in->llid, 4);
		st_c(&x, '\n');
	}
	st_ku(&x, "oam_complete", (uint32_t)oam_disc_done(&in->link->disc));
	if (in->link->disc.remote_valid)
		st_hex(&x, "olt_oui", in->link->disc.remote.oui, 3, ':');
	st_s(&x, "ctc_version ");
	if (in->ctc->version) {
		st_s(&x, "0x");
		st_x(&x, in->ctc->version, 2);
	} else {
		st_s(&x, "none");
	}
	st_c(&x, '\n');
	st_kv(&x, "auth", auth[in->ctc->auth & 3]);
	st_ku(&x, "loopback", in->link->loopback);
	/* What the OLT asked of the port and this image does not program:
	 * the tags the host has to send itself are here. */
	if (in->ctc->vlan_len) {
		st_kv(&x, "olt_vlan_mode", in->ctc->vlan[0] < 5 ? vlan[in->ctc->vlan[0]] : "unknown");
		if (in->ctc->vlan_len >= 5) {
			st_ku(&x, "olt_vlan_default_vid", oam_get16(in->ctc->vlan + 3) & 0x0fffu);
			st_hex(&x, "olt_vlan_config", in->ctc->vlan, in->ctc->vlan_len, 0);
		}
	}
	if (in->ctc->policing_len)
		st_hex(&x, "olt_upstream_limit", in->ctc->policing, in->ctc->policing_len, 0);
	if (in->ctc->ds_rate_len)
		st_hex(&x, "olt_downstream_limit", in->ctc->ds_rate, in->ctc->ds_rate_len, 0);
	st_ku(&x, "register_tries", in->link->cnt.reg_tries);
	st_ku(&x, "register_refused", in->link->cnt.reg_refused);
	st_ku(&x, "deregistered", in->link->cnt.deregistered);
	st_ku(&x, "los", in->link->cnt.los);
	st_ku(&x, "oam_lost", in->link->cnt.lost_links);
	st_ku(&x, "oam_completions", in->link->cnt.completions);
	st_ku(&x, "oam_rx", in->link->cnt.rx);
	st_ku(&x, "oam_tx", in->link->cnt.tx);
	st_ku(&x, "oam_dropped", in->link->cnt.dropped);
	st_ku(&x, "oam_unanswered", in->link->cnt.unanswered);
	st_ku(&x, "ctc_get", in->ctc->cnt.get_req);
	st_ku(&x, "ctc_set", in->ctc->cnt.set_req);
	st_ku(&x, "ctc_set_unknown", in->ctc->cnt.set_unknown);
	st_ku(&x, "ctc_get_unknown", in->ctc->cnt.get_unknown);
	st_ku(&x, "ctc_downloads_discarded", in->ctc->cnt.swdl_images);
	/* TK and KT: the gets and sets answered a descriptor at a time, the
	 * attributes in them that had a value and the ones answered "no such
	 * attribute"; further down, the other requests answered, how many
	 * got no answer, and the last of those. */
	st_ku(&x, "tk_gets", in->tk->cnt.gets);
	st_ku(&x, "tk_sets", in->tk->cnt.sets);
	st_ku(&x, "tk_attributes", in->tk->cnt.attrs);
	st_ku(&x, "tk_attributes_unknown", in->tk->cnt.unknown);
	st_ku(&x, "kt_gets", in->kt->cnt.gets);
	st_ku(&x, "kt_sets", in->kt->cnt.sets);
	st_ku(&x, "kt_status_events", in->kt->cnt.events);
	st_ku(&x, "kt_window_events", in->kt->cnt.window_events);
	for (k = 0; k < 6; k++) {
		noted += all[k]->noted;
		unseen += all[k]->unseen;
	}
	st_ku(&x, "olt_sets_noted", noted);
	st_ku(&x, "olt_sets_no_place", unseen);
	st_ku(&x, "tk_other_answers", in->tk->cnt.others);
	st_ku(&x, "tk_unanswered", in->tk->u.unanswered);
	if (in->tk->u.last_len)
		st_hex(&x, "tk_last_unanswered", in->tk->u.last, in->tk->u.last_len, ' ');
	st_ku(&x, "kt_unanswered", in->kt->u.unanswered);
	if (in->kt->u.last_len)
		st_hex(&x, "kt_last_unanswered", in->kt->u.last, in->kt->u.last_len, ' ');
	/* The two small extensions (oui/gcom.h, oui/cortina.h). */
	st_ku(&x, "gcom_answered", in->gcom->answered);
	st_ku(&x, "cortina_get", in->cortina->get_req);
	st_ku(&x, "cortina_set", in->cortina->set_req);
	st_ku(&x, "cortina_answered", in->cortina->answered);
	/* The two other extensions an ONT of a KT line answers (oui/pmc.h,
	 * oui/dasan.h). */
	st_ku(&x, "pmc_answered", in->pmc->answered + in->pmc->sensed);
	st_ku(&x, "pmc_unknown", in->pmc->unknown);
	st_ku(&x, "pmc_dropped", in->pmc->dropped);
	st_ku(&x, "dasan_answered", in->dasan->answered);
	st_ku(&x, "dasan_sets", in->dasan->silent);
	st_ku(&x, "dasan_unknown", in->dasan->unknown);
	st_ku(&x, "dasan_images_dropped", in->dasan->images);
	st_ku(&x, "dasan_image_blocks", in->dasan->image_blocks);
	/* What the OLT set on this link through any of them that is kept
	 * and not applied, each with its last value. */
	for (k = 0; k < 6; k++)
		for (i = 0; util_set_line(all[k], i, line, sizeof line); i++) {
			st_s(&x, "olt_set ");
			st_s(&x, line);
			st_c(&x, '\n');
		}
	st_ku(&x, "unknown_organisation", in->link->cnt.unknown_org);
	if (in->link->unknown_kind)
		st_hex(&x, "unknown_organisation_oui", in->link->unknown_oui, 3, ':');
	st_ku(&x, "driver_errors", in->link->cnt.hw_errors + in->ctc->cnt.hw_errors);

	return x.n;
}

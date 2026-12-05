/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* What the organisation extensions of this directory share: util.h has
 * what that is. */
#include "util_in.h"

void util_init(struct util *u, const char *name,
	       void (*line)(struct txt *x, const struct util_set *s),
	       struct util_set *set, unsigned sets, unsigned keep)
{
	zero((uint8_t *)u, sizeof *u);
	u->name = name;
	u->line = line;
	u->set = set;
	u->sets = sets;
	u->keep = keep < UTIL_SET_MAX ? keep : UTIL_SET_MAX;
	util_forget(u);
}

void util_forget(struct util *u)
{
	unsigned i;

	for (i = 0; i < u->sets; i++)
		u->set[i].used = 0;
}

void util_note(struct util *u, void (*fn)(void *ctx, const char *line), void *ctx)
{
	u->note = fn;
	u->note_ctx = ctx;
}

void util_hw(struct util *u, int (*stats)(void *ctx, int pon, struct port_stats *s),
	     int (*uni_link)(void *ctx), void *ctx)
{
	u->stats = stats;
	u->uni_link = uni_link;
	u->hw_ctx = ctx;
}

/* ---- what the OLT set: the record, and its line --------------------------- */

void util_set_put(struct util *u, uint8_t branch, uint16_t leaf, uint16_t obj, uint16_t idx,
		  uint32_t op, const uint8_t *val, uint32_t len, uint32_t have, int always)
{
	static const char prefix[] = "OLT set, not applied: ";
	struct util_set tmp, *s = 0;
	char line[UTIL_LINE_MAX];
	struct txt x = { line, 0, sizeof line };
	unsigned i, kept = have > u->keep ? u->keep : have;

	for (i = 0; i < u->sets; i++) {
		struct util_set *e = &u->set[i];

		if (e->used && e->branch == branch && e->leaf == leaf && e->obj == obj &&
		    e->idx == idx && e->op == op) {
			s = e;
			break;
		}
	}
	if (s && !always && s->len == (uint16_t)len && s->kept == kept) {
		for (i = 0; i < kept && s->val[i] == val[i]; i++)
			;
		if (i == kept)
			return;
	}
	for (i = 0; !s && i < u->sets; i++)
		if (!u->set[i].used)
			s = &u->set[i];
	if (!s) {
		u->unseen++;
		s = &tmp;
	}
	s->used = 1;
	s->branch = branch;
	s->leaf = leaf;
	s->obj = obj;
	s->idx = idx;
	s->op = op;
	s->len = (uint16_t)len;
	s->kept = (uint8_t)kept;
	for (i = 0; i < kept; i++)
		s->val[i] = val[i];
	u->noted++;
	if (!u->note)
		return;
	line[0] = 0;
	x_s(&x, prefix);
	if (u->line)
		u->line(&x, s);
	u->note(u->note_ctx, line);
}

void util_set_drop(struct util *u, uint8_t branch, uint16_t leaf, uint16_t obj, uint16_t idx,
		   uint32_t op)
{
	unsigned i;

	for (i = 0; i < u->sets; i++) {
		struct util_set *e = &u->set[i];

		if (e->used && e->branch == branch && e->leaf == leaf && e->obj == obj &&
		    e->idx == idx && e->op == op)
			e->used = 0;
	}
}

unsigned util_set_line(const struct util *u, unsigned i, char *buf, unsigned max)
{
	struct txt x = { buf, 0, max };
	unsigned k;

	if (!max)
		return 0;
	for (k = 0; k < u->sets; k++) {
		if (!u->set[k].used)
			continue;
		if (i--)
			continue;
		buf[0] = 0;
		if (u->line)
			u->line(&x, &u->set[k]);
		return x.n;
	}
	return 0;
}

void util_desc_line(struct txt *x, const struct util_set *s, const char *tag,
		    void (*where)(struct txt *x, const struct util_set *s),
		    int (*say)(struct txt *x, const struct util_set *s))
{
	unsigned at;

	x_s(x, tag);
	x_c(x, ' ');
	x_h(x, s->branch, 2);
	x_c(x, '/');
	x_h(x, s->leaf, 4);
	if (where)
		where(x, s);
	x_c(x, ' ');
	at = x->n;
	if (!say || !say(x, s)) {
		x->n = at;
		x_s(x, "(no setting of the ONT):");
		x_raw(x, s, s->len >= 0x80);
	}
}

/* ---- the hardware --------------------------------------------------------- */

int util_stats_of(struct util *u, unsigned port, struct port_stats *s)
{
	zero((uint8_t *)s, sizeof *s);
	if (port > UTIL_PORTS)
		return -1;
	if (port <= 1 && u->stats && u->stats(u->hw_ctx, port == 0, s) != 0)
		zero((uint8_t *)s, sizeof *s);
	return 0;
}

int util_uni_link(const struct util *u)
{
	return u->uni_link ? u->uni_link(u->hw_ctx) : 0;
}

/* ---- the request that got no answer --------------------------------------- */

void util_unanswered(struct util *u, const uint8_t *data, uint32_t len)
{
	uint32_t i;

	if (len < 3)
		return;
	u->unanswered++;
	u->last_len = (uint8_t)(len - 3 < UTIL_KEEP ? len - 3 : UTIL_KEEP);
	u->last_cut = len - 3 > UTIL_KEEP;
	for (i = 0; i < u->last_len; i++)
		u->last[i] = data[3 + i];
	u->fresh = 1;
}

int util_unanswered_line(struct util *u, char *buf, unsigned max)
{
	struct txt x = { buf, 0, max };
	unsigned i;

	if (!u->fresh || max < 8)
		return 0;
	u->fresh = 0;
	x_s(&x, u->name);
	x_s(&x, " request not answered:");
	for (i = 0; i < u->last_len; i++) {
		x_c(&x, ' ');
		x_h(&x, u->last[i], 2);
	}
	if (u->last_cut)
		x_s(&x, " ..");
	return 1;
}

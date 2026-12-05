/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* What the files of this directory are written with, and nobody else: the
 * bytes of a frame read and written in place, an answer written a byte
 * behind the other, and the bytes of a kept set put into words.
 */
#ifndef ODI_EPON_UTIL_IN_H
#define ODI_EPON_UTIL_IN_H

#include "util.h"

/* ---- bytes, in place (oam.h has the ones that read and write a number) ----- */

static inline void zero(uint8_t *p, uint32_t n)
{
	while (n--)
		*p++ = 0;
}

static inline void copy(uint8_t *to, const uint8_t *from, uint32_t n)
{
	while (n--)
		*to++ = *from++;
}

/* ---- an answer, a byte behind the other ----------------------------------- */

/* Nothing is written past the room there is. */
struct wr {
	uint8_t *out;
	uint32_t n, room;
};

static inline int wr_fits(const struct wr *w, uint32_t more)
{
	return w->n + more <= w->room;
}

static inline void wr_b(struct wr *w, uint8_t b)
{
	if (w->n < w->room)
		w->out[w->n++] = b;
}

static inline void wr_bytes(struct wr *w, const uint8_t *b, uint32_t len)
{
	uint32_t i;

	for (i = 0; i < len; i++)
		wr_b(w, b[i]);
}

static inline void wr_zero(struct wr *w, uint32_t len)
{
	while (len--)
		wr_b(w, 0);
}

static inline void wr_16(struct wr *w, uint32_t v)
{
	wr_b(w, (uint8_t)(v >> 8));
	wr_b(w, (uint8_t)v);
}

static inline void wr_32(struct wr *w, uint32_t v)
{
	wr_16(w, v >> 16);
	wr_16(w, v);
}

/* (In two halves: a shift of 64 bits by a variable is a call into a
 * library this daemon is linked without.) */
static inline void wr_64(struct wr *w, uint64_t v)
{
	uint32_t hi = (uint32_t)(v >> 32), lo = (uint32_t)v;

	wr_16(w, hi >> 16);
	wr_16(w, hi);
	wr_16(w, lo >> 16);
	wr_16(w, lo);
}

static inline void wr_desc(struct wr *w, uint8_t branch, uint16_t leaf)
{
	wr_b(w, branch);
	wr_16(w, leaf);
}

/* ---- what the OLT set, into words ----------------------------------------- */

/* The bytes of a kept value, zero behind its end: a set shorter than its
 * layout reads as that ONT reads it from a cleared buffer. */
static inline uint32_t v8(const struct util_set *s, unsigned off)
{
	return off < s->kept ? s->val[off] : 0;
}

static inline uint32_t v16(const struct util_set *s, unsigned off)
{
	return (v8(s, off) << 8) | v8(s, off + 1);
}

static inline uint32_t v24(const struct util_set *s, unsigned off)
{
	return (v16(s, off) << 8) | v8(s, off + 2);
}

static inline uint32_t v32(const struct util_set *s, unsigned off)
{
	return (v16(s, off) << 16) | v16(s, off + 2);
}

/* The low byte first. */
static inline uint32_t v32le(const struct util_set *s, unsigned off)
{
	return v8(s, off) | (v8(s, off + 1) << 8) | (v8(s, off + 2) << 16) | (v8(s, off + 3) << 24);
}

/* The value as it came, for what there are no words for; none: it came
 * without one. */
static inline void x_raw(struct txt *x, const struct util_set *s, int none)
{
	unsigned i;

	if (none) {
		x_s(x, " no value");
		return;
	}
	x_s(x, " value");
	for (i = 0; i < s->kept && i < 16; i++) {
		x_c(x, ' ');
		x_h(x, s->val[i], 2);
	}
	if (i < s->len) {
		x_s(x, " ... (");
		x_u(x, s->len);
		x_s(x, " bytes)");
	}
}

static inline const char *on_off(uint32_t v)
{
	return v ? "on" : "off";
}

/* A set that is a descriptor: its value is len bytes, none at all when len
 * is 80 and more, and avail of them are in the frame. */
static inline void util_set_put_desc(struct util *u, uint8_t branch, uint16_t leaf, uint16_t obj,
				     uint16_t idx, const uint8_t *val, uint32_t len,
				     uint32_t avail, int always)
{
	uint32_t have = len >= 0x80 ? 0 : len;

	if (have > avail)
		have = avail;
	util_set_put(u, branch, leaf, obj, idx, 0, val, len, have, always);
}

#endif

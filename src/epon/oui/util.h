/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* What the organisation extensions of this directory share.
 *
 * Each of them answers the OAM of one organisation the way an ONT answers
 * it, and around that all of them do the same few things:
 *
 *   - they put a line of text together a piece at a time;
 *   - they keep what the OLT set. Nothing an OLT sets through any of them
 *     is programmed (docs/EPON.md); what it asked for is kept, a value a
 *     place, and told: a line for the log when a value is new or another
 *     than the last, every time for what is an order, and a list for the
 *     status. What a line says is each extension's own;
 *   - they read two things from the hardware and report them, never write
 *     them: the counters of a port and the link of the user port;
 *   - and a request that got no answer is counted and kept, for the log and
 *     the status: on a line that does not come up, those requests are what
 *     is missing.
 *
 * util_in.h has what only the files of this directory are written with.
 * No syscall, no clock.
 */
#ifndef ODI_EPON_UTIL_H
#define ODI_EPON_UTIL_H

#include "link.h"

#define UTIL_PORTS      4       /* the UNI ports the ONT of a KT line has, and says it has */
#define UTIL_SET_MAX    64      /* bytes of a value a place can hold */
#define UTIL_LINE_MAX   240     /* a line that says what one of them is */
#define UTIL_KEEP       48      /* bytes kept of a request that was not answered */

/* ---- a line of text ------------------------------------------------------- */

/* The line is always terminated and never longer than its buffer; what
 * does not fit is left out. */
struct txt {
	char *b;
	unsigned n, max;
};

static inline void x_c(struct txt *x, char c)
{
	if (x->n + 1 < x->max)
		x->b[x->n++] = c;
	x->b[x->n] = 0;
}

static inline void x_s(struct txt *x, const char *s)
{
	while (*s)
		x_c(x, *s++);
}

static inline void x_u(struct txt *x, uint32_t v)
{
	char d[10];
	unsigned n = 0;

	do {
		d[n++] = (char)('0' + v % 10);
		v /= 10;
	} while (v);
	while (n)
		x_c(x, d[--n]);
}

static inline void x_h(struct txt *x, uint32_t v, unsigned digits)
{
	while (digits--)
		x_c(x, "0123456789abcdef"[(v >> (4 * digits)) & 0xf]);
}

/* A name and a number: " name N". */
static inline void x_ku(struct txt *x, const char *name, uint32_t v)
{
	x_c(x, ' ');
	x_s(x, name);
	x_c(x, ' ');
	x_u(x, v);
}

static inline void x_kh(struct txt *x, const char *name, uint32_t v, unsigned digits)
{
	x_c(x, ' ');
	x_s(x, name);
	x_s(x, " 0x");
	x_h(x, v, digits);
}

/* Bytes as hex digits, sep between them (0: nothing). */
static inline void x_bytes(struct txt *x, const uint8_t *b, unsigned n, char sep)
{
	unsigned i;

	for (i = 0; i < n; i++) {
		if (i && sep)
			x_c(x, sep);
		x_h(x, b[i], 2);
	}
}

static inline void x_mac(struct txt *x, const uint8_t *m)
{
	x_bytes(x, m, 6, ':');
}

/* ---- what the OLT set ----------------------------------------------------- */

/* One thing the OLT set, and what tells it from the others: a descriptor
 * (a branch and a leaf, of an object and a port), or an opcode or flag. */
struct util_set {
	uint8_t  used;
	uint8_t  kept;                  /* bytes of the value in val */
	uint16_t len;                   /* of the value as it came */
	uint8_t  branch;
	uint16_t leaf;
	uint16_t obj;                   /* the object leaf, 0 for none */
	uint16_t idx;                   /* the port, or what else tells two values of a leaf apart */
	uint32_t op;
	uint8_t  val[UTIL_SET_MAX];
};

/* ---- the hardware --------------------------------------------------------- */

/* The counters of a port as the switch has them, for the statistics an OLT
 * reads: tx is what the port sent, rx what it received. size[]: frames of
 * 64 bytes, 65-127, 128-255, 256-511, 512-1023, 1024-1518, and longer. */
struct port_stats {
	uint64_t tx_octets, tx_uc, tx_mc, tx_bc, tx_pause, tx_size[7];
	uint64_t tx_coll_single, tx_coll_late, tx_coll_excess;
	uint64_t rx_octets, rx_uc, rx_mc, rx_bc, rx_pause, rx_size[7];
	uint64_t rx_fcs, rx_undersize, rx_oversize;
};

/* ---- what every extension keeps for the above ----------------------------- */

struct util {
	const char *name;               /* "tk", "kt": how the line of an unanswered request starts */
	/* What a line says of a set: all of it. */
	void (*line)(struct txt *x, const struct util_set *s);
	/* A line for the log: what the OLT asked for. NULL: none. */
	void (*note)(void *ctx, const char *line);
	void *note_ctx;
	/* What the hardware has to say, read only: the counters of the PON
	 * port (pon 1) or of the user port (pon 0), 0 when *s is filled;
	 * and the link of the user port, 1, 0, or negative for unknown.
	 * NULL: zeros, and no link. */
	int (*stats)(void *ctx, int pon, struct port_stats *s);
	int (*uni_link)(void *ctx);
	void *hw_ctx;
	/* The places for what the OLT set, the extension's own; and how
	 * many bytes of a value are kept. */
	struct util_set *set;
	unsigned sets, keep;
	uint32_t noted;                 /* sets that were new, or changed a value */
	uint32_t unseen;                /* sets there was no place left for */
	uint32_t unanswered;            /* requests that got no answer */
	/* The last of those: what follows the OUI. */
	uint8_t last[UTIL_KEEP];
	uint8_t last_len;
	uint8_t last_cut;               /* it was longer than what is kept */
	uint8_t fresh;                  /* not yet taken by util_unanswered_line() */
};

/* set is sets places of the extension's own, keep the bytes of a value
 * that are kept (UTIL_SET_MAX at most). The hooks are set after it. */
void util_init(struct util *u, const char *name,
	       void (*line)(struct txt *x, const struct util_set *s),
	       struct util_set *set, unsigned sets, unsigned keep);
/* The link starts over: what the OLT set is forgotten. What went
 * unanswered is of the line, and stays. */
void util_forget(struct util *u);
/* Who is told, in a line, what the OLT asked to be set: once a value, again
 * when it changes. */
void util_note(struct util *u, void (*fn)(void *ctx, const char *line), void *ctx);
/* The two things read from the hardware and reported, never written: the
 * counters of a port and the link of the user port. */
void util_hw(struct util *u, int (*stats)(void *ctx, int pon, struct port_stats *s),
	     int (*uni_link)(void *ctx), void *ctx);

/* The OLT took a setting back (set it off): its record goes, without a
 * line, so the list does not show what is no longer asked. */
void util_set_drop(struct util *u, uint8_t branch, uint16_t leaf, uint16_t obj, uint16_t idx,
		   uint32_t op);

/* A set as it came: len bytes, have of them at val. always: a line every
 * time, for what is an order and no setting; else a line when the value
 * is new or changed. */
void util_set_put(struct util *u, uint8_t branch, uint16_t leaf, uint16_t obj, uint16_t idx,
		  uint32_t op, const uint8_t *val, uint32_t len, uint32_t have, int always);
/* The i-th thing the OLT has set on this link, as a line in buf (max bytes,
 * UTIL_LINE_MAX is enough): its length, 0 when there is no i-th. For a
 * status file. */
unsigned util_set_line(const struct util *u, unsigned i, char *buf, unsigned max);
/* The line of a set that is a descriptor: tag ("TK"), the branch and the
 * leaf, where (the object it is about, may be NULL), and what say makes of
 * it in words; its bytes when say returns 0, for a leaf that ONT has no
 * setting behind. */
void util_desc_line(struct txt *x, const struct util_set *s, const char *tag,
		    void (*where)(struct txt *x, const struct util_set *s),
		    int (*say)(struct txt *x, const struct util_set *s));

/* The counters of the port a request means: port 0 is the PON side, port 1
 * the one user port this stick has; the other three that ONT has count
 * nothing here. 0, or -1 for a port there is none of. */
int util_stats_of(struct util *u, unsigned port, struct port_stats *s);
/* The link of the user port: 1, 0 (also when nothing says), negative for
 * unknown. */
int util_uni_link(const struct util *u);

/* A request got no answer: data is what followed the code of the OAMPDU,
 * the OUI first. */
void util_unanswered(struct util *u, const uint8_t *data, uint32_t len);
/* A request went unanswered since the last call: one line about it into
 * buf ("tk request not answered: 01 06 00 ..."), NUL ended, and 1; or 0
 * when there is none. */
int util_unanswered_line(struct util *u, char *buf, unsigned max);

#endif

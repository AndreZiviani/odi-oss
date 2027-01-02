// SPDX-FileCopyrightText: 2026 Andre Ziviani
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Counting rules for one multicast destination each, entering the PON or
 * the UNI port, or for one C-tag VLAN ID entering the UNI
 * (odi_switch_mc_count.h says what they are for and why they
 * may do no more than count).
 *
 * The rule layout is odi_switch_mcast.c's. The action is the log class alone,
 * measured counting while the frames went on as before (docs/SWITCH.md,
 * "Measured ACL rules"). Template 1 is laid out for every kind of match:
 *
 *   slot 0  destination MAC bits 15:0   (field code 0x01)
 *   slot 1  destination MAC bits 31:16  (0x02)
 *   slot 2  destination MAC bits 47:32  (0x03)
 *   slot 3  EtherType                   (0x07)
 *   slot 4  IPv4 destination bits 15:0  (0x12)
 *   slot 5  IPv4 destination bits 31:16 (0x13)
 *   slot 6  C-tag                       (0x09: VLAN ID in bits 11:0)
 *   slot 7  compares nothing
 *
 * The three MAC codes are another open implementation's reading ("a MAC
 * address takes three consecutive codes"); that the first holds the low
 * bits follows the IPv4 pair, whose first code is the low half. Both were
 * measured on a stick by the UNI windows of count-proof.sh. A MAC rule
 * compares the three MAC slots alone, so a tagged frame, an IPv6 one and an IPv4 one to
 * the same MAC are all counted; an IPv4 rule compares the EtherType and
 * the address, and a tag rule the C-tag alone.
 */
#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

#include "odi_switch_mc_count.h"
#include "odi_switch_mcast.h"
#include "odi_switch_dal.h"
#include "odi_switch_hw.h"
#include "odi_switch_reg.h"
#include "odi_switch_tbl.h"

#define MCC_EBUSY	(-16)
#define MCC_EINVAL	(-22)

struct mcc_slot {
	uint32_t used;
	uint32_t port, match, bytes;
	uint8_t mac[6], mac_mask[6];
	uint32_t dst, dst_mask;
	uint32_t last;		/* the counter word at the last read */
	uint64_t total;		/* what the rule counted since it went in */
};

#define MCC_NSLOTS	(ODI_SW_MCC_SLOTS + ODI_SW_MCC_TAG_SLOTS)

static struct mcc_slot slots[MCC_NSLOTS];
static uint32_t nused;
static uint32_t saved_tmpl[2];

/* ---- the log counters ----------------------------------------------------- */

/* 32 counters of 32 bits, free-running: a read does not clear them. LOG_TYPE
 * has a bit a pair of counters (2k, 2k + 1): 1 counts bytes, FCS included, 0
 * frames. The register is never read, since no read of it has been made on a
 * stick: a shadow is written whole, and its reset value is taken as 0, frames
 * everywhere, which is also what is left when the last rule has gone. */
#define MCC_LOG_CNT(n)		(0x32600U + 4U * (n))
#define MCC_LOG_TYPE_OFF	0x34008U

static uint32_t log_type;

/* What the pair of `counter` counts from now on: bytes (1) or frames (0). */
static void mcc_log_unit(uint32_t counter, uint32_t bytes)
{
	uint32_t bit = 1U << (counter / 2U);

	log_type = bytes ? log_type | bit : log_type & ~bit;
	odi_reg_write(MCC_LOG_TYPE_OFF, log_type);
}

/* ---- template 1 ----------------------------------------------------------- */

#define MCC_FIELD_DMAC0		0x01U
#define MCC_FIELD_DMAC1		0x02U
#define MCC_FIELD_DMAC2		0x03U
#define MCC_FIELD_DST_LO	0x12U
#define MCC_FIELD_DST_HI	0x13U
/* The C-tag as the switch reads it: VLAN ID in bits 11:0, 0 without a tag. */
#define MCC_FIELD_CTAG		0x09U
#define MCC_TMPL_FIRST		(8U * ODI_SW_MCC_TEMPLATE)
#define MCC_TMPL_WORD(n)	(ODI_SW_ACL_TMPL_FIELD_OFF + 4U * ((n) / 4U))
#define MCC_TMPL_SHIFT(n)	(7U * ((n) % 4U))

/* The top four bits of each word are not slots and are kept. Put back as
 * found when the last rule goes: the module-load replay wrote codes of its
 * own here, which nothing reads, and they go back all the same. */
static void mcc_template_set(void)
{
	uint32_t w0 = MCC_TMPL_WORD(MCC_TMPL_FIRST);
	uint32_t w1 = MCC_TMPL_WORD(MCC_TMPL_FIRST + 4U);

	saved_tmpl[0] = odi_reg_read(w0);
	saved_tmpl[1] = odi_reg_read(w1);
	odi_reg_write(w0, (saved_tmpl[0] & ~0x0fffffffU) |
		      (MCC_FIELD_DMAC0 << MCC_TMPL_SHIFT(0U)) |
		      (MCC_FIELD_DMAC1 << MCC_TMPL_SHIFT(1U)) |
		      (MCC_FIELD_DMAC2 << MCC_TMPL_SHIFT(2U)) |
		      (ODI_SW_ACL_FIELD_ETHERTYPE << MCC_TMPL_SHIFT(3U)));
	odi_reg_write(w1, (saved_tmpl[1] & ~0x0fffffffU) |
		      (MCC_FIELD_DST_LO << MCC_TMPL_SHIFT(0U)) |
		      (MCC_FIELD_DST_HI << MCC_TMPL_SHIFT(1U)) |
		      (MCC_FIELD_CTAG << MCC_TMPL_SHIFT(2U)));
}

static void mcc_template_restore(void)
{
	odi_reg_write(MCC_TMPL_WORD(MCC_TMPL_FIRST), saved_tmpl[0]);
	odi_reg_write(MCC_TMPL_WORD(MCC_TMPL_FIRST + 4U), saved_tmpl[1]);
}

/* ---- the rule --------------------------------------------------------------- */

#define MCC_ETHERTYPE_IPV4	0x0800U
#define MCC_VID_MASK		0x0fffU
#define MCC_ACT_LOG_COUNTER	1U
#define MCC_ACT_EN_LOG		0x08U

static uint32_t be16(const uint8_t *p)
{
	return ((uint32_t)p[0] << 8) | p[1];
}

/* What the slot counts, and the log class alone: count in `counter`, decide
 * nothing. */
static void mcc_rule(const struct mcc_slot *s, uint32_t counter, struct odi_sw_acl_rule *r)
{
	odi_sw_acl_rule_init(r, ODI_SW_MCC_TEMPLATE, 1U << s->port);
	if (s->match == ODI_SW_MCC_MATCH_MAC) {
		odi_sw_acl_rule_slot(r, 0U, be16(s->mac + 4), be16(s->mac_mask + 4));
		odi_sw_acl_rule_slot(r, 1U, be16(s->mac + 2), be16(s->mac_mask + 2));
		odi_sw_acl_rule_slot(r, 2U, be16(s->mac), be16(s->mac_mask));
	} else if (s->match == ODI_SW_MCC_MATCH_CTAG) {
		odi_sw_acl_rule_slot(r, 6U, s->dst, s->dst_mask);
	} else {
		odi_sw_acl_rule_slot(r, 3U, MCC_ETHERTYPE_IPV4, 0xffffU);
		odi_sw_acl_rule_slot(r, 4U, s->dst, s->dst_mask);
		odi_sw_acl_rule_slot(r, 5U, s->dst >> 16, s->dst_mask >> 16);
	}
	r->act[1] = (MCC_ACT_LOG_COUNTER << 3) | (counter >> 2);
	r->act[2] = (counter & 3U) << 30;
	r->classes = MCC_ACT_EN_LOG;
}

static uint32_t mcc_counter(uint32_t n)
{
	return ODI_SW_MCC_COUNTER_BASE + n;
}

/* The other slot of a counter pair, which shares its unit. */
static uint32_t mcc_partner(uint32_t n)
{
	return n ^ 1U;
}

/* A slot gone: its pair back to frames, the reset value, unless the other
 * slot of the pair still counts; the template as found with the last. */
static void mcc_gone(uint32_t n)
{
	if (!slots[mcc_partner(n)].used)
		mcc_log_unit(mcc_counter(n), 0);
	if (!nused)
		mcc_template_restore();
}

static int mcc_install(uint32_t n, struct mcc_slot *s)
{
	uint32_t counter = mcc_counter(n);
	struct odi_sw_acl_rule r;
	int rc;

	mcc_rule(s, counter, &r);
	if (!nused)
		mcc_template_set();
	odi_sw_acl_port_on(1U << s->port);
	/* What the pair counts, before anything can count in it. */
	mcc_log_unit(counter, s->bytes);
	/* The counter is never cleared: what the rule counts is the
	 * difference from here. The slot is free, so its entry is clear and
	 * nothing counts until the rule is in. */
	s->last = odi_reg_read(MCC_LOG_CNT(counter));
	s->total = 0;
	rc = odi_sw_acl_rule_put(ODI_SW_MCC_ENTRY_BASE + n, &r);
	if (rc) {
		mcc_gone(n);
		return rc;
	}
	s->used = 1;
	nused++;
	return 0;
}

static void mcc_remove(uint32_t n)
{
	if (!slots[n].used)
		return;
	odi_sw_acl_rule_clear(ODI_SW_MCC_ENTRY_BASE + n);
	slots[n].used = 0;
	nused--;
	mcc_gone(n);
}

/* What the rule counted, folded: the counter word now less the word at the
 * last read, modulo 2^32, added to the total. One wrap between two reads is
 * folded in; two are lost, which a reader avoids by reading often enough. */
static void mcc_fold(struct mcc_slot *s, uint32_t counter, uint32_t *now)
{
	uint32_t w = odi_reg_read(MCC_LOG_CNT(counter));

	s->total += (uint32_t)(w - s->last);
	s->last = w;
	*now = w;
}

static int mcc_mac_any(const uint8_t *m)
{
	return m[0] | m[1] | m[2] | m[3] | m[4] | m[5];
}

static int mcc_check(const struct odi_sw_mc_count *r)
{
	if (r->port != ODI_SW_MCC_PORT_UNI && r->port != ODI_SW_MCC_PORT_PON)
		return MCC_EINVAL;
	if (r->bytes > 1U)
		return MCC_EINVAL;
	if (odi_sw_mc_count_hold(r->slot))
		return r->match == ODI_SW_MCC_MATCH_CTAG && r->dst < MCC_VID_MASK &&
		       r->port == ODI_SW_MCC_PORT_UNI ? 0 : MCC_EINVAL;
	if (r->match == ODI_SW_MCC_MATCH_MAC)
		return mcc_mac_any(r->mac_mask) ? 0 : MCC_EINVAL;
	if (r->match == ODI_SW_MCC_MATCH_IPV4)
		return r->dst_mask ? 0 : MCC_EINVAL;
	return MCC_EINVAL;
}

static void mcc_fill(uint32_t n, struct odi_sw_mc_count *r)
{
	struct mcc_slot *s = &slots[n];
	uint32_t i;

	r->in_use = s->used;
	r->entry = ODI_SW_MCC_ENTRY_BASE + n;
	r->counter = mcc_counter(n);
	if (!s->used)
		return;
	r->port = s->port;
	r->match = s->match;
	r->bytes = s->bytes;
	for (i = 0; i < 6; i++) {
		r->mac[i] = s->mac[i];
		r->mac_mask[i] = s->mac_mask[i];
	}
	r->dst = s->dst;
	r->dst_mask = s->dst_mask;
	mcc_fold(s, r->counter, &r->now);
	r->total_lo = (uint32_t)s->total;
	r->total_hi = (uint32_t)(s->total >> 32);
}

int odi_sw_mc_count_request(struct odi_sw_mc_count *r)
{
	struct mcc_slot *s, *p;
	uint32_t n, i;
	int rc;

	if (r->op == ODI_SW_MCC_DEL && r->slot == ODI_SW_MCC_ALL) {
		odi_sw_mc_count_release(0);
		return 0;
	}
	if (r->slot >= MCC_NSLOTS)
		return MCC_EINVAL;
	n = r->slot;
	s = &slots[n];

	switch (r->op) {
	case ODI_SW_MCC_GET:
		mcc_fill(n, r);
		return 0;
	case ODI_SW_MCC_DEL:
		mcc_remove(n);
		return 0;
	case ODI_SW_MCC_SET:
		break;
	default:
		return MCC_EINVAL;
	}

	rc = mcc_check(r);
	if (rc)
		return rc;
	p = &slots[mcc_partner(n)];
	if (s->used || (p->used && p->bytes != r->bytes))
		return MCC_EBUSY;
	s->port = r->port;
	s->match = r->match;
	s->bytes = r->bytes;
	for (i = 0; i < 6; i++) {
		s->mac_mask[i] = r->match == ODI_SW_MCC_MATCH_MAC ? r->mac_mask[i] : 0;
		s->mac[i] = r->mac[i] & s->mac_mask[i];
	}
	s->dst_mask = r->match == ODI_SW_MCC_MATCH_IPV4 ? r->dst_mask :
		      r->match == ODI_SW_MCC_MATCH_CTAG ? MCC_VID_MASK : 0;
	s->dst = r->dst & s->dst_mask;
	rc = mcc_install(n, s);
	if (rc)
		return rc;
	mcc_fill(n, r);
	return 0;
}

int odi_sw_mc_count_active(uint32_t hold)
{
	uint32_t n;

	for (n = 0; n < MCC_NSLOTS; n++)
		if (slots[n].used && odi_sw_mc_count_hold(n) == hold)
			return 1;
	return 0;
}

void odi_sw_mc_count_release(uint32_t hold)
{
	uint32_t n;

	for (n = 0; n < MCC_NSLOTS; n++)
		if (odi_sw_mc_count_hold(n) == hold)
			mcc_remove(n);
}

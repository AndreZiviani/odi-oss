// SPDX-FileCopyrightText: 2026 Andre Ziviani
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The switch half of IGMP and MLD snooping: the ACL rules that copy (or
 * take) the host's IGMP and MLD to the CPU, the drop of unregistered IPv4
 * and IPv6 multicast from the PON port, the bookkeeping that lets them be
 * taken back, and the narrow way a taken report goes back up.
 * odi_switch_mcast.h says what each does and why.
 */
#ifdef __KERNEL__
#include <linux/printk.h>
#include <linux/string.h>
#else
#include <string.h>
#endif

#include "odi_switch_mcast.h"
#include "odi_switch_dal.h"
#include "odi_switch_hw.h"
#include "odi_switch_reg.h"
#include "odi_switch_tbl.h"
#include "odi_igmp_tx.h"

#define ODI_SW_MC_EPERM		(-1)
#define ODI_SW_MC_EINVAL	(-22)
#define ODI_SW_MC_ENOSPC	(-28)

volatile uint32_t odi_sw_mcast_copy_on;
volatile uint32_t odi_sw_mcast_mld_on;
volatile uint32_t odi_sw_mcast_trap_on;
void (*odi_sw_mcast_rx_enable)(void);
int (*odi_sw_mcast_tx)(const uint8_t *frame, uint32_t len, uint32_t flow);

/* What the copy rule changed, so it can be put back. */
static uint32_t held;
static uint32_t saved_tmpl[2];
static uint32_t saved_ip4_pon;
static uint32_t saved_cfg_rsv4;
static uint32_t saved_mld_tmpl[2];
static uint32_t saved_fieldsel;
static uint32_t saved_ip6_pon;
static uint32_t saved_cfg_rsv6;
static uint8_t tracked[ODI_SW_MC_TRACK_MAX][6];
static uint32_t ntracked;

/* ---- the ACL rule ------------------------------------------------------ */

/* Slot value 0 is "compares nothing". Template 6 holds the EtherType in
 * slot 0 and the IPv4 protocol in slot 1; template 2 the EtherType, the
 * IPv6 next header and the window of field selector 0. The other slots are
 * cleared so a stray code left in the table cannot make a rule compare
 * something else.
 */
#define MC_TMPL_WORD(t, w)	(ODI_SW_ACL_TMPL_FIELD_OFF + 4U * (2U * (t) + (w)))
#define MC_TMPL_SHIFT(n)	(7U * ((n) % 4U))

/* Template t: slots 0..3 live in its first word, 4..7 in the second (eight
 * slots a template, four a word, so a template starts a word); bits 31:28
 * of a word are not slots and stay as they were. Up to three codes, into
 * slots 0..2; the words found are kept in saved[] for the restore. */
static void mc_template_save_and_set(uint32_t t, uint32_t saved[2], uint32_t c0,
				     uint32_t c1, uint32_t c2)
{
	saved[0] = odi_reg_read(MC_TMPL_WORD(t, 0U));
	saved[1] = odi_reg_read(MC_TMPL_WORD(t, 1U));
	odi_reg_write(MC_TMPL_WORD(t, 0U), (saved[0] & ~0x0fffffffU) |
		      (c0 << MC_TMPL_SHIFT(0U)) | (c1 << MC_TMPL_SHIFT(1U)) |
		      (c2 << MC_TMPL_SHIFT(2U)));
	odi_reg_write(MC_TMPL_WORD(t, 1U), saved[1] & ~0x0fffffffU);
}

static void mc_template_restore(uint32_t t, const uint32_t saved[2])
{
	odi_reg_write(MC_TMPL_WORD(t, 0U), saved[0]);
	odi_reg_write(MC_TMPL_WORD(t, 1U), saved[1]);
}

/* EtherType 0x0800, all 16 bits; IPv4 protocol 2 in the low octet of slot 1
 * (the high octet, the TOS, is not compared). */
#define MC_ETHERTYPE_IPV4	0x0800U
#define MC_PROTO_IGMP		2U
#define MC_PROTO_CARE		0x00ffU

/* The copy sends a mirror to the CPU port; the take is a trap: the frame
 * goes to the CPU and nowhere else. Both were measured on a stick
 * with the IGMP of the host (docs/SWITCH.md, "Measured ACL rules"): a mirror
 * reached the CPU and still left by the PON, a trap reached the CPU by the
 * reason of the rule and nothing left by the PON.
 */
#define MC_ACT_CPU_PORT		3U

static void mc_action(int trap, uint32_t act[ODI_SW_MC_ACTION_WORDS])
{
	act[0] = 0;
	act[1] = trap ? ODI_SW_ACL_FWD_TRAP :
		 ODI_SW_ACL_FWD_MIRROR | ((1U << MC_ACT_CPU_PORT) << 5);
	act[2] = 0;
}

static int mc_acl_install(int trap)
{
	struct odi_sw_acl_rule r;
	int rc;

	odi_sw_acl_rule_init(&r, ODI_SW_MC_ACL_TEMPLATE, 1U);
	odi_sw_acl_rule_slot(&r, 0U, MC_ETHERTYPE_IPV4, 0xffffU);
	odi_sw_acl_rule_slot(&r, 1U, MC_PROTO_IGMP, MC_PROTO_CARE);
	mc_action(trap, r.act);
	odi_sw_acl_port_on(1U);
	mc_template_save_and_set(ODI_SW_MC_ACL_TEMPLATE, saved_tmpl,
				 ODI_SW_ACL_FIELD_ETHERTYPE, ODI_SW_ACL_FIELD_IPV4_PROTO, 0U);
	rc = odi_sw_acl_rule_put(ODI_SW_MC_ACL_ENTRY, &r);
	if (rc)
		mc_template_restore(ODI_SW_MC_ACL_TEMPLATE, saved_tmpl);
	return rc;
}

/* The rule in place, mirror to take or back: only the action entry is
 * rewritten, so the rule never stops matching on the way. */
static int mc_acl_mode(int trap)
{
	uint32_t act[ODI_SW_MC_ACTION_WORDS];

	mc_action(trap, act);
	return odi_switch_table_write(ODI_SW_TBL_ACL_ACTIONS, ODI_SW_MC_ACL_ENTRY,
				      act, ODI_SW_MC_ACTION_WORDS);
}

static void mc_acl_remove(void)
{
	odi_sw_acl_rule_clear(ODI_SW_MC_ACL_ENTRY);
	mc_template_restore(ODI_SW_MC_ACL_TEMPLATE, saved_tmpl);
}

/* ---- the MLD rules ----------------------------------------------------- */

/* Three rules, one per line below, entries 9 to 11 (ODI_SW_MC_MLD_ENTRY on),
 * each on the UNI port alone like the IGMP one: EtherType 0x86dd, next
 * header 58 (ICMPv6, behind any extension headers: an MLD message carries a
 * hop-by-hop header with the router alert first), and the ICMPv6 type, the
 * high octet of the field selector's window, under a mask (the code is not
 * compared). Every other ICMPv6 message, neighbour discovery above all, is
 * left to the switch: a take of a neighbour solicitation would cut the
 * host's IPv6 off, and a copy of one is a frame igmpd has no use for.
 */
static const struct {
	uint8_t type, mask;
} mc_mld_types[ODI_SW_MC_MLD_RULES] = {
	{ 130, 0xfe },		/* 130 query, 131 v1 report */
	{ 132, 0xff },		/* v1 done */
	{ 143, 0xff },		/* v2 report */
};

#define MC_ETHERTYPE_IPV6	0x86ddU
#define MC_NH_ICMPV6		58U
#define MC_NH_CARE		0x00ffU

static void mc_mld_unwind(uint32_t written)
{
	while (written)
		odi_sw_acl_rule_clear(ODI_SW_MC_MLD_ENTRY + --written);
	odi_reg_write(ODI_SW_FIELDSEL_CFG_OFF + 4U * ODI_SW_MC_MLD_FIELDSEL, saved_fieldsel);
	mc_template_restore(ODI_SW_MC_MLD_TEMPLATE, saved_mld_tmpl);
}

/* Called with the IGMP rule in (MLD is held only with COPY), so the ACL
 * lookup and the permit of the UNI port are already on. The selector and
 * the template first, then each rule with its valid bit last. */
static int mc_mld_install(int trap)
{
	struct odi_sw_acl_rule r;
	uint32_t k;
	int rc = 0;

	saved_fieldsel = odi_reg_read(ODI_SW_FIELDSEL_CFG_OFF + 4U * ODI_SW_MC_MLD_FIELDSEL);
	odi_reg_write(ODI_SW_FIELDSEL_CFG_OFF + 4U * ODI_SW_MC_MLD_FIELDSEL,
		      ODI_SW_FIELDSEL_ORIGIN_IP_PAYLOAD);
	mc_template_save_and_set(ODI_SW_MC_MLD_TEMPLATE, saved_mld_tmpl,
				 ODI_SW_ACL_FIELD_ETHERTYPE, ODI_SW_ACL_FIELD_IPV6_NH,
				 ODI_SW_ACL_FIELD_USER0 + ODI_SW_MC_MLD_FIELDSEL);
	for (k = 0; k < ODI_SW_MC_MLD_RULES; k++) {
		odi_sw_acl_rule_init(&r, ODI_SW_MC_MLD_TEMPLATE, 1U);
		odi_sw_acl_rule_slot(&r, 0U, MC_ETHERTYPE_IPV6, 0xffffU);
		odi_sw_acl_rule_slot(&r, 1U, MC_NH_ICMPV6, MC_NH_CARE);
		odi_sw_acl_rule_slot(&r, 2U, (uint32_t)mc_mld_types[k].type << 8,
				     (uint32_t)mc_mld_types[k].mask << 8);
		mc_action(trap, r.act);
		rc = odi_sw_acl_rule_put(ODI_SW_MC_MLD_ENTRY + k, &r);
		if (rc) {
			mc_mld_unwind(k);
			return rc;
		}
	}
	return 0;
}

static void mc_mld_remove(void)
{
	mc_mld_unwind(ODI_SW_MC_MLD_RULES);
}

/* The action of every rule held, mirror to take or back. The IGMP rule
 * first, then the MLD ones; a failure part way puts back the mode the rules
 * had, as far as the table lets it, and says so by its return. */
static int mc_mode_all(int trap)
{
	uint32_t act[ODI_SW_MC_ACTION_WORDS];
	uint32_t k;
	int rc = mc_acl_mode(trap);

	if (rc || !(held & ODI_SW_MC_SNOOP_MLD))
		return rc;
	mc_action(trap, act);
	for (k = 0; k < ODI_SW_MC_MLD_RULES; k++) {
		rc = odi_switch_table_write(ODI_SW_TBL_ACL_ACTIONS, ODI_SW_MC_MLD_ENTRY + k,
					    act, ODI_SW_MC_ACTION_WORDS);
		if (rc)
			break;
	}
	if (rc) {
		mc_action(!trap, act);
		(void)mc_acl_mode(!trap);
		while (k)
			(void)odi_switch_table_write(ODI_SW_TBL_ACL_ACTIONS,
						     ODI_SW_MC_MLD_ENTRY + --k, act,
						     ODI_SW_MC_ACTION_WORDS);
	}
	return rc;
}

/* ---- the drop of unregistered IPv4 multicast from the PON -------------- */

#define MC_PON_PORT		2U
#define MC_UNKNOWN_ACT_SHIFT(p)	(2U * (p))
#define MC_UNKNOWN_ACT_MASK(p)	(0x3U << MC_UNKNOWN_ACT_SHIFT(p))
#define MC_UNKNOWN_ACT_DROP	1U
#define MC_CFG_RSV4_SHIFT	3U
#define MC_CFG_RSV4_MASK	(0x3U << MC_CFG_RSV4_SHIFT)
#define MC_CFG_RSV4_FLOOD	1U

static void mc_pon_drop_on(void)
{
	uint32_t ip4 = odi_reg_read(ODI_SW_MC_UNKNOWN_IP4_OFF);
	uint32_t cfg = odi_reg_read(ODI_SW_MC_UNKNOWN_CFG_OFF);

	saved_ip4_pon = (ip4 & MC_UNKNOWN_ACT_MASK(MC_PON_PORT)) >> MC_UNKNOWN_ACT_SHIFT(MC_PON_PORT);
	saved_cfg_rsv4 = (cfg & MC_CFG_RSV4_MASK) >> MC_CFG_RSV4_SHIFT;
	/* The reserved IPv4 groups first: with them not exempt, the OLT's
	 * general queries to 224.0.0.1 would be dropped as unregistered, the
	 * host would never report, and the stream would lapse. */
	odi_reg_write(ODI_SW_MC_UNKNOWN_CFG_OFF,
		      (cfg & ~MC_CFG_RSV4_MASK) | (MC_CFG_RSV4_FLOOD << MC_CFG_RSV4_SHIFT));
	odi_reg_write(ODI_SW_MC_UNKNOWN_IP4_OFF,
		      (ip4 & ~MC_UNKNOWN_ACT_MASK(MC_PON_PORT)) |
		      (MC_UNKNOWN_ACT_DROP << MC_UNKNOWN_ACT_SHIFT(MC_PON_PORT)));
}

static void mc_pon_drop_off(void)
{
	uint32_t ip4 = odi_reg_read(ODI_SW_MC_UNKNOWN_IP4_OFF);
	uint32_t cfg = odi_reg_read(ODI_SW_MC_UNKNOWN_CFG_OFF);

	odi_reg_write(ODI_SW_MC_UNKNOWN_IP4_OFF,
		      (ip4 & ~MC_UNKNOWN_ACT_MASK(MC_PON_PORT)) |
		      (saved_ip4_pon << MC_UNKNOWN_ACT_SHIFT(MC_PON_PORT)));
	odi_reg_write(ODI_SW_MC_UNKNOWN_CFG_OFF,
		      (cfg & ~MC_CFG_RSV4_MASK) | (saved_cfg_rsv4 << MC_CFG_RSV4_SHIFT));
}

/* ---- the drop of unregistered IPv6 multicast from the PON -------------- */

/* The reserved IPv6 groups flooded whatever the drop says (bits 6:5 at 1),
 * and which groups those are: the link-scope ff02::/16 (bit 8), where the
 * router advertisements (ff02::1), the routers (ff02::2), DHCPv6 (ff02::1:2)
 * and MLDv2 itself (ff02::16) live, and the solicited-node groups (bit 12),
 * which neighbour discovery needs. They are written before the drop and put
 * back only after it, so no frame of theirs ever meets the drop alone. */
#define MC_CFG_RSV6_SHIFT	5U
#define MC_CFG_RSV6_FLOOD	(1U << MC_CFG_RSV6_SHIFT)
#define MC_CFG_RSV6_LINK	(1U << 8)
#define MC_CFG_RSV6_SOLICITED	(1U << 12)
#define MC_CFG_RSV6_MASK	((0x3U << MC_CFG_RSV6_SHIFT) | MC_CFG_RSV6_LINK | \
				 MC_CFG_RSV6_SOLICITED)
#define MC_CFG_RSV6_WANT	(MC_CFG_RSV6_FLOOD | MC_CFG_RSV6_LINK | MC_CFG_RSV6_SOLICITED)

static void mc_pon_drop6_on(void)
{
	uint32_t ip6 = odi_reg_read(ODI_SW_MC_UNKNOWN_IP6_OFF);
	uint32_t cfg = odi_reg_read(ODI_SW_MC_UNKNOWN_CFG_OFF);

	saved_ip6_pon = (ip6 & MC_UNKNOWN_ACT_MASK(MC_PON_PORT)) >> MC_UNKNOWN_ACT_SHIFT(MC_PON_PORT);
	saved_cfg_rsv6 = cfg & MC_CFG_RSV6_MASK;
	odi_reg_write(ODI_SW_MC_UNKNOWN_CFG_OFF, (cfg & ~MC_CFG_RSV6_MASK) | MC_CFG_RSV6_WANT);
	odi_reg_write(ODI_SW_MC_UNKNOWN_IP6_OFF,
		      (ip6 & ~MC_UNKNOWN_ACT_MASK(MC_PON_PORT)) |
		      (MC_UNKNOWN_ACT_DROP << MC_UNKNOWN_ACT_SHIFT(MC_PON_PORT)));
}

static void mc_pon_drop6_off(void)
{
	uint32_t ip6 = odi_reg_read(ODI_SW_MC_UNKNOWN_IP6_OFF);
	uint32_t cfg;

	odi_reg_write(ODI_SW_MC_UNKNOWN_IP6_OFF,
		      (ip6 & ~MC_UNKNOWN_ACT_MASK(MC_PON_PORT)) |
		      (saved_ip6_pon << MC_UNKNOWN_ACT_SHIFT(MC_PON_PORT)));
	cfg = odi_reg_read(ODI_SW_MC_UNKNOWN_CFG_OFF);
	odi_reg_write(ODI_SW_MC_UNKNOWN_CFG_OFF, (cfg & ~MC_CFG_RSV6_MASK) | saved_cfg_rsv6);
}

/* ---- the flags --------------------------------------------------------- */

uint32_t odi_switch_mcast_flags(void)
{
	return held;
}

int odi_switch_mcast_snoop_set(uint32_t flags)
{
	uint32_t entry_held = held;
	int rc;

	if (flags & ~ODI_SW_MC_SNOOP_ALL)
		return ODI_SW_MC_EINVAL;
	/* The drop only makes sense with the copy: without it no report
	 * reaches the snooper, no row is ever written, and every group would
	 * be dropped. The take is a mode of the copy rule. The MLD rules come
	 * with the IGMP one (the lease, the hook and the take are one), and the
	 * IPv6 drop with the MLD copy, for the same reason as the IPv4 one. */
	if ((flags & (ODI_SW_MC_SNOOP_PON_DROP | ODI_SW_MC_SNOOP_TRAP | ODI_SW_MC_SNOOP_MLD)) &&
	    !(flags & ODI_SW_MC_SNOOP_COPY))
		return ODI_SW_MC_EINVAL;
	if ((flags & ODI_SW_MC_SNOOP_PON_DROP6) && !(flags & ODI_SW_MC_SNOOP_MLD))
		return ODI_SW_MC_EINVAL;

	/* Off first, on last, so the order of a change never leaves a drop
	 * running without its copy. */
	if ((held & ODI_SW_MC_SNOOP_PON_DROP6) && !(flags & ODI_SW_MC_SNOOP_PON_DROP6)) {
		mc_pon_drop6_off();
		held &= ~ODI_SW_MC_SNOOP_PON_DROP6;
	}
	if ((held & ODI_SW_MC_SNOOP_PON_DROP) && !(flags & ODI_SW_MC_SNOOP_PON_DROP)) {
		mc_pon_drop_off();
		held &= ~ODI_SW_MC_SNOOP_PON_DROP;
	}
	if ((held & ODI_SW_MC_SNOOP_MLD) && !(flags & ODI_SW_MC_SNOOP_MLD)) {
		mc_mld_remove();
		odi_sw_mcast_mld_on = 0;
		held &= ~ODI_SW_MC_SNOOP_MLD;
	}
	if ((held & ODI_SW_MC_SNOOP_COPY) && !(flags & ODI_SW_MC_SNOOP_COPY)) {
		odi_sw_mcast_copy_on = 0;
		odi_sw_mcast_trap_on = 0;
		mc_acl_remove();
		held &= ~(ODI_SW_MC_SNOOP_COPY | ODI_SW_MC_SNOOP_TRAP);
	}
	/* A change of mode with the rule in: the hook's mark goes on before
	 * the take and off after it, so a report in between is at worst sent
	 * up twice (once by the switch, once by igmpd), never not at all. */
	if ((held & ODI_SW_MC_SNOOP_COPY) && (flags & ODI_SW_MC_SNOOP_COPY) &&
	    (held & ODI_SW_MC_SNOOP_TRAP) != (flags & ODI_SW_MC_SNOOP_TRAP)) {
		int trap = (flags & ODI_SW_MC_SNOOP_TRAP) != 0;

		if (trap)
			odi_sw_mcast_trap_on = 1;
		rc = mc_mode_all(trap);
		if (rc) {
			odi_sw_mcast_trap_on = (held & ODI_SW_MC_SNOOP_TRAP) != 0;
			return rc;
		}
		if (!trap)
			odi_sw_mcast_trap_on = 0;
		held = (held & ~ODI_SW_MC_SNOOP_TRAP) | (flags & ODI_SW_MC_SNOOP_TRAP);
	}
	if ((flags & ODI_SW_MC_SNOOP_COPY) && !(held & ODI_SW_MC_SNOOP_COPY)) {
		int trap = (flags & ODI_SW_MC_SNOOP_TRAP) != 0;

		if (odi_sw_mcast_rx_enable)
			odi_sw_mcast_rx_enable();
		odi_sw_mcast_trap_on = (uint32_t)trap;
		rc = mc_acl_install(trap);
		if (rc) {
			odi_sw_mcast_trap_on = 0;
			return rc;
		}
		held |= flags & (ODI_SW_MC_SNOOP_COPY | ODI_SW_MC_SNOOP_TRAP);
		odi_sw_mcast_copy_on = 1;
	}
	/* The hook takes MLD from the moment the rules may copy it, so no copy
	 * reaches the net device instead. */
	if ((flags & ODI_SW_MC_SNOOP_MLD) && !(held & ODI_SW_MC_SNOOP_MLD)) {
		odi_sw_mcast_mld_on = 1;
		rc = mc_mld_install((held & ODI_SW_MC_SNOOP_TRAP) != 0);
		if (rc) {
			odi_sw_mcast_mld_on = 0;
			/* The call fails as a whole: put back what it changed
			 * before this stage (the IGMP rule it installed, a mode
			 * change, a drop it took off), so the caller, which
			 * keeps no lease on a failure, and the switch agree.
			 * The state to go back to has no MLD, so this does not
			 * reach here again. */
			(void)odi_switch_mcast_snoop_set(entry_held);
			return rc;
		}
		held |= ODI_SW_MC_SNOOP_MLD;
	}
	if ((flags & ODI_SW_MC_SNOOP_PON_DROP) && !(held & ODI_SW_MC_SNOOP_PON_DROP)) {
		mc_pon_drop_on();
		held |= ODI_SW_MC_SNOOP_PON_DROP;
	}
	if ((flags & ODI_SW_MC_SNOOP_PON_DROP6) && !(held & ODI_SW_MC_SNOOP_PON_DROP6)) {
		mc_pon_drop6_on();
		held |= ODI_SW_MC_SNOOP_PON_DROP6;
	}
	return 0;
}

/* ---- the rows ---------------------------------------------------------- */

static int mc_find(const uint8_t *mac)
{
	uint32_t i;

	for (i = 0; i < ntracked; i++)
		if (!memcmp(tracked[i], mac, 6))
			return (int)i;
	return -1;
}

int odi_switch_mcast_row_add(const struct odi_sw_l2_mcast_req *req, uint32_t *index)
{
	int rc, known = mc_find(req->mac);

	if (known < 0 && ntracked >= ODI_SW_MC_TRACK_MAX)
		return ODI_SW_MC_ENOSPC;
	rc = odi_switch_l2_mcast_add(req, index);
	if (rc)
		return rc;
	if (known < 0)
		memcpy(tracked[ntracked++], req->mac, 6);
	return 0;
}

int odi_switch_mcast_row_del(const struct odi_sw_l2_mcast_req *req, int *found)
{
	int rc = odi_switch_l2_mcast_del(req, found);
	int at;

	if (rc)
		return rc;
	at = mc_find(req->mac);
	if (at >= 0) {
		ntracked--;
		if ((uint32_t)at != ntracked)
			memcpy(tracked[at], tracked[ntracked], 6);
	}
	return 0;
}

void odi_switch_mcast_release(void)
{
	struct odi_sw_l2_mcast_req req;

	/* The flags first: with the drop off the PON floods again before the
	 * rows go, so no group is ever dropped on the way out. */
	(void)odi_switch_mcast_snoop_set(0);
	while (ntracked) {
		memset(&req, 0, sizeof req);
		memcpy(req.mac, tracked[--ntracked], 6);
		/* A busy table engine gets one more try; a row still there
		 * after that is said, since nothing tracks it any more. */
		if (odi_switch_l2_mcast_del(&req, NULL) &&
		    odi_switch_l2_mcast_del(&req, NULL))
			ODI_SW_WARN("snooping row %02x:%02x:%02x:%02x:%02x:%02x not removed\n",
				    req.mac[0], req.mac[1], req.mac[2], req.mac[3],
				    req.mac[4], req.mac[5]);
	}
}

/* ---- the way back up --------------------------------------------------- */

int odi_switch_mcast_route(struct odi_sw_mc_route *r)
{
	struct odi_sw_us_tags t;
	struct odi_sw_us_treat tr;
	uint32_t flow, row;

	if ((r->mode != ODI_SW_MC_ROUTE_FRAME && r->mode != ODI_SW_MC_ROUTE_TAG) ||
	    r->stag > 1U || r->ctag > 1U || r->svid > 4095U || r->cvid > 4095U ||
	    r->spri > 7U || r->cpri > 7U || r->ethertype > 0xffffU ||
	    (r->mode == ODI_SW_MC_ROUTE_TAG && (r->want_vid > 4094U || r->want_pri > 7U)))
		return ODI_SW_MC_EINVAL;
	r->verdict = ODI_SW_US_NONE;
	r->via = r->row = r->flow = 0;
	r->c_act = r->c_vid = r->c_pri = r->c_src = 0;
	r->s_act = r->s_vid = r->s_pri = r->s_src = 0;

	if (r->mode == ODI_SW_MC_ROUTE_TAG &&
	    !odi_switch_bdgconn_us_by_tag(r->want_vid, r->want_pri, &flow, &row)) {
		r->verdict = ODI_SW_US_FWD;
		r->via = ODI_SW_MC_ROUTE_TAG;
		r->row = row;
		r->flow = flow;
		return 0;
	}
	t.stag = r->stag;
	t.svid = r->svid;
	t.spri = r->spri;
	t.ctag = r->ctag;
	t.cvid = r->cvid;
	t.cpri = r->cpri;
	t.ethertype = r->ethertype;
	odi_switch_bdgconn_us_classify(&t, &tr);
	r->verdict = tr.verdict;
	r->via = ODI_SW_MC_ROUTE_FRAME;
	r->row = tr.row;
	r->flow = tr.flow;
	r->c_act = tr.c_act;
	r->c_vid = tr.c_vid;
	r->c_pri = tr.c_pri;
	r->c_src = tr.c_src;
	r->s_act = tr.s_act;
	r->s_vid = tr.s_vid;
	r->s_pri = tr.s_pri;
	r->s_src = tr.s_src;
	return 0;
}

int odi_switch_mcast_send(const uint8_t *frame, uint32_t len, uint32_t flow)
{
	/* Only while the reports are taken: with the copy alone the switch
	 * has already sent the report, and with no lease nothing is igmpd's
	 * to send. MLD only while its rules are in: what goes up is a report
	 * the switch took. */
	if (!(held & ODI_SW_MC_SNOOP_TRAP))
		return ODI_SW_MC_EPERM;
	if (!(odi_igmp_tx_frame_ok(frame, len) ||
	      ((held & ODI_SW_MC_SNOOP_MLD) && odi_mld_tx_frame_ok(frame, len))) ||
	    flow > ODI_IGMP_TX_FLOW_MAX || !odi_switch_bdgconn_us_flow_known(flow))
		return ODI_SW_MC_EINVAL;
	if (!odi_sw_mcast_tx)
		return ODI_SW_MC_EPERM;
	return odi_sw_mcast_tx(frame, len, flow);
}

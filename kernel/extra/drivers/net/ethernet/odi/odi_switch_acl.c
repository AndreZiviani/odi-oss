// SPDX-FileCopyrightText: 2026 Andre Ziviani
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * One ACL rule on or off the switch, for every owner of ACL entries: the
 * extended VLAN discards (odi_switch_cf.c), the snooping rules
 * (odi_switch_mcast.c), the group counters (odi_switch_mc_count.c) and the
 * management VLAN (odi_switch_mgmt.c). Which entry, template and match a rule
 * has is the business of its owner; the order of the writes is here.
 *
 * The words of a rule follow the ACL layout decoded from another open
 * implementation's measurements (a rule is two entries of one table, the
 * bits that must be 0 and the bits that must be 1; the valid bit is in the
 * second; the action is a third entry with its own enable word). The one
 * rule the stock replay writes splits its template number the same way
 * (template 3 as ones 0b011, zeros 0b100) and keeps the ports it does not
 * name in the zeros plane. A rule acts on frames of its own port and no
 * other, measured by that implementation on both the UNI and the PON port.
 *
 * Entry layout, 160 bits in five words, word 0 first (bits 159:128):
 *
 *   bits 2:0    template number
 *   bits 15:10  ingress ports 0..5
 *   bits 16k+31 .. 16k+16   compare slot k, k = 0..7
 *   bit  144    valid (ones plane only)
 *
 * so slot 0 is the high half of word 4 and slot 1 the low half of word 3.
 */
#ifdef __KERNEL__
#include <linux/kernel.h>
#include <linux/printk.h>
#include <linux/string.h>
#else
#include <string.h>
#endif

#include "odi_switch_dal.h"
#include "odi_switch_hw.h"
#include "odi_switch_mcast.h"
#include "odi_switch_reg.h"
#include "odi_switch_tbl.h"

/* A clear that fails leaves a rule the switch may still match on; nothing
 * retries it, so the failure is at least said. A host test counts these by
 * defining the macro first. */
#ifndef ACL_WARN
#ifdef __KERNEL__
#define ACL_WARN(fmt, ...) pr_warn_ratelimited("odi_switch: " fmt, ##__VA_ARGS__)
#else
#define ACL_WARN(fmt, ...) ((void)0)
#endif
#endif

#define ACL_PORT_SHIFT		10U
#define ACL_PORTS_ALL		0x3fU
#define ACL_TMPL_BITS		7U

/* The template, all three bits, and the ingress ports: theirs in the ones
 * plane, every other port in the zeros plane. */
void odi_sw_acl_rule_init(struct odi_sw_acl_rule *r, uint32_t tmpl, uint32_t ports)
{
	memset(r, 0, sizeof(*r));
	r->ones[0] = ODI_SW_MC_RULE_VALID;
	r->ones[4] = (ports << ACL_PORT_SHIFT) | tmpl;
	r->zeros[4] = ((ACL_PORTS_ALL & ~ports) << ACL_PORT_SHIFT) | (ACL_TMPL_BITS & ~tmpl);
	r->classes = ODI_SW_ACL_ACT_EN_FWD;
}

/* Slot k is bits 16k + 31 .. 16k + 16 of the entry, word 4 the lowest. */
void odi_sw_acl_rule_slot(struct odi_sw_acl_rule *r, uint32_t k, uint32_t value, uint32_t care)
{
	uint32_t lsb = 16U * k + 16U;
	uint32_t w = 4U - lsb / 32U, sh = lsb % 32U;

	r->ones[w] |= (value & care & 0xffffU) << sh;
	r->zeros[w] |= (~value & care & 0xffffU) << sh;
}

void odi_sw_acl_port_on(uint32_t ports)
{
	uint32_t v = odi_reg_read(ODI_SW_ACL_DEFAULT_PERMIT_OFF);

	if ((v & ports) != ports)
		odi_reg_write(ODI_SW_ACL_DEFAULT_PERMIT_OFF, v | ports);
	v = odi_reg_read(ODI_SW_MC_ACL_PORT_EN_OFF);
	if ((v & ports) != ports)
		odi_reg_write(ODI_SW_MC_ACL_PORT_EN_OFF, v | ports);
}

static int acl_table_clear(uint32_t table, uint32_t entry, uint32_t n, int tries)
{
	static const uint32_t zero[ODI_SW_MC_RULE_WORDS] = { 0 };
	int rc;

	do
		rc = odi_switch_table_write(table, entry, zero, n);
	while (rc && --tries);
	if (rc)
		ACL_WARN("clearing table %u entry %u failed (%d), the rule may still match\n",
			 (unsigned int)table, (unsigned int)entry, rc);
	return rc;
}

void odi_sw_acl_rule_clear(uint32_t entry)
{
	/* The valid bit first, so the rule stops matching before anything
	 * under it changes; the class word back to its reset value, never
	 * zero, which would chain the entry to the one before it. The valid
	 * bit gets a second try. If it stays, so does the whole rule, which
	 * then does what it did: without the zeros plane it would match other
	 * VIDs and protocols too, and the reset class word enables every action
	 * class. */
	if (acl_table_clear(ODI_SW_TBL_ACL_PATTERN, entry, ODI_SW_MC_RULE_WORDS, 2))
		return;
	(void)acl_table_clear(ODI_SW_TBL_ACL_PATTERN_MASK, entry, ODI_SW_MC_RULE_WORDS, 1);
	(void)acl_table_clear(ODI_SW_TBL_ACL_ACTIONS, entry, ODI_SW_MC_ACTION_WORDS, 1);
	odi_reg_write(ODI_SW_ACL_ACT_EN_OFF + 4U * entry, ODI_SW_ACL_ACT_EN_RESET);
}

int odi_sw_acl_rule_put(uint32_t entry, const struct odi_sw_acl_rule *r)
{
	static const uint32_t zero[ODI_SW_MC_RULE_WORDS] = { 0 };
	int rc;

	/* The rule cannot match until its valid bit, in the ones plane, is
	 * written last. */
	rc = odi_switch_table_write(ODI_SW_TBL_ACL_PATTERN, entry, zero, ODI_SW_MC_RULE_WORDS);
	if (!rc)
		rc = odi_switch_table_write(ODI_SW_TBL_ACL_PATTERN_MASK, entry, r->zeros,
					    ODI_SW_MC_RULE_WORDS);
	if (!rc)
		rc = odi_switch_table_write(ODI_SW_TBL_ACL_ACTIONS, entry, r->act,
					    ODI_SW_MC_ACTION_WORDS);
	if (!rc) {
		odi_reg_write(ODI_SW_ACL_ACT_EN_OFF + 4U * entry, r->classes);
		rc = odi_switch_table_write(ODI_SW_TBL_ACL_PATTERN, entry, r->ones,
					    ODI_SW_MC_RULE_WORDS);
	}
	if (rc)
		odi_sw_acl_rule_clear(entry);
	return rc;
}

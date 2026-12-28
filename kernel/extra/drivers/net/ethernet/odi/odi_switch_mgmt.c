// SPDX-FileCopyrightText: 2026 Andre Ziviani
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The two fixed ACL rules of the management VLAN (odi_switch_mgmt.h says
 * what they do and why these entries). The rule layout is the one of the
 * extended VLAN discards (odi_sw_acl_drop_set(), odi_switch_cf.c): two
 * planes, the valid bit in the ones plane written last, the C-tag field
 * (code 0x09) with the VID in bits 11:0, 0 for a frame with no C-tag. The
 * actions: forwarding decision 3 with an empty mask takes a frame to the CPU
 * alone (a trap; measured with this rule on a stick, docs/SWITCH.md),
 * decision 1 with an empty mask drops it. The class word applies the
 * forwarding decision alone (0x10). The VLAN row of the VID is held by
 * odi_switch_cf.c, which makes every write of VLAN rows 2 to 4094
 * (odi_sw_vlan_mgmt_row()); the replay table records write rows 0 and 1 only.
 */
#ifdef __KERNEL__
#include <linux/printk.h>
#endif

#include "odi_switch_mgmt.h"
#include "odi_switch_mcast.h"
#include "odi_switch_dal.h"
#include "odi_switch_hw.h"
#include "odi_switch_reg.h"
#include "odi_switch_tbl.h"

#ifdef __KERNEL__
#define MGMT_LOG(...)	pr_info(__VA_ARGS__)
#else
#define MGMT_LOG(...)	do { } while (0)
#endif

#define MGMT_EINVAL		(-22)

#define MGMT_FIELD_CTAG		0x09U
#define MGMT_VID_BITS		0x0fffU
#define MGMT_PORT_UNI		0U
#define MGMT_PORT_PON		2U

volatile uint32_t odi_sw_mgmt_vid;
uint32_t odi_sw_mgmt_clash;

static unsigned long mgmt_svc[ODI_SW_MGMT_SVC_LONGS];

static int mgmt_svc_has(uint32_t vid)
{
	const unsigned int bits = 8U * sizeof(unsigned long);

	return vid < ODI_SW_MGMT_SVC_BITS && ((mgmt_svc[vid / bits] >> (vid % bits)) & 1UL);
}

void odi_sw_mgmt_svc_set(const unsigned long *map)
{
	unsigned int i;

	for (i = 0; i < ODI_SW_MGMT_SVC_LONGS; i++)
		mgmt_svc[i] = map[i];
}

const unsigned long *odi_sw_mgmt_svc_map(void)
{
	return mgmt_svc;
}

/* Slot 0 of template 0 the C-tag field. The other slots, and the top four
 * bits of the word, which are not slots, are left as they are: the rules
 * compare none of them. The code slot 0 held is kept when the first rule
 * goes in and put back when the last goes out; a change of VID keeps the
 * template as it is. */
#define MGMT_TMPL_WORD		(ODI_SW_ACL_TMPL_FIELD_OFF + 8U * ODI_SW_MGMT_TEMPLATE)
#define MGMT_TMPL_SLOT0		0x7fU

static uint32_t mgmt_tmpl_saved;	/* the code of slot 0 before the rules */
static int mgmt_tmpl_held;		/* slot 0 holds the C-tag for the rules */

static void mgmt_template_set(void)
{
	uint32_t v = odi_reg_read(MGMT_TMPL_WORD);

	if (!mgmt_tmpl_held) {
		mgmt_tmpl_saved = v & MGMT_TMPL_SLOT0;
		mgmt_tmpl_held = 1;
	}
	if ((v & MGMT_TMPL_SLOT0) != MGMT_FIELD_CTAG)
		odi_reg_write(MGMT_TMPL_WORD, (v & ~MGMT_TMPL_SLOT0) | MGMT_FIELD_CTAG);
}

static void mgmt_template_restore(void)
{
	uint32_t v;

	if (!mgmt_tmpl_held)
		return;
	v = odi_reg_read(MGMT_TMPL_WORD);
	if ((v & MGMT_TMPL_SLOT0) != mgmt_tmpl_saved)
		odi_reg_write(MGMT_TMPL_WORD, (v & ~MGMT_TMPL_SLOT0) | mgmt_tmpl_saved);
	mgmt_tmpl_held = 0;
}

/* The C-tagged frames of `vid` entering `port`, forwarding decision `fwd`
 * with an empty mask. */
static int mgmt_rule_set(uint32_t entry, uint32_t port, uint32_t vid, uint32_t fwd)
{
	struct odi_sw_acl_rule r;

	odi_sw_acl_rule_init(&r, ODI_SW_MGMT_TEMPLATE, 1U << port);
	odi_sw_acl_rule_slot(&r, 0U, vid, MGMT_VID_BITS);
	r.act[1] = fwd;
	odi_sw_acl_port_on(1U << port);
	return odi_sw_acl_rule_put(entry, &r);
}

/* The VLAN row of the VID back to what the boot or the provisioning left
 * there, after the rules. A failed write is logged; the row then keeps the
 * host port out of its untag set until the next cmd 51 rewrites it. */
static void mgmt_row_release(void)
{
	uint32_t vid = odi_sw_vlan_mgmt_vid();
	int rc;

	if (!vid)
		return;
	rc = odi_sw_vlan_mgmt_row(0);
	if (rc)
		MGMT_LOG("odi_switch: management VLAN %u: the write of its VLAN row back failed (%d)\n",
			 (unsigned int)vid, rc);
}

static void mgmt_clear(void)
{
	/* The UNI rule first: the frames it takes stop arriving before the
	 * hooks stop recognising them. */
	odi_sw_acl_rule_clear(ODI_SW_MGMT_ENTRY_UNI);
	odi_sw_acl_rule_clear(ODI_SW_MGMT_ENTRY_PON);
	odi_sw_mgmt_vid = 0;
	mgmt_row_release();
}

static int mgmt_install(uint32_t vid)
{
	int rc;

	/* The VLAN row first, so the stick answers tagged from the first frame
	 * the trap hands it, provisioned or not (odi_sw_vlan_mgmt_row()). */
	rc = odi_sw_vlan_mgmt_row(vid);
	if (rc) {
		mgmt_row_release();
		MGMT_LOG("odi_switch: management VLAN %u: its VLAN row could not be read or written (%d), the rules stay out\n",
			 (unsigned int)vid, rc);
		return rc;
	}
	mgmt_template_set();
	rc = mgmt_rule_set(ODI_SW_MGMT_ENTRY_PON, MGMT_PORT_PON, vid, ODI_SW_ACL_FWD_REDIRECT);
	if (!rc) {
		odi_sw_mgmt_vid = vid;
		rc = mgmt_rule_set(ODI_SW_MGMT_ENTRY_UNI, MGMT_PORT_UNI, vid, ODI_SW_ACL_FWD_TRAP);
	}
	if (rc) {
		mgmt_clear();
		mgmt_template_restore();
		MGMT_LOG("odi_switch: management VLAN %u: an ACL write failed (%d), the rules are out\n",
			 (unsigned int)vid, rc);
		return rc;
	}
	MGMT_LOG("odi_switch: management VLAN %u: its tagged frames from the host port go to the CPU alone (ACL entry %u), from the PON are dropped (entry %u); the host port sends it tagged (VLAN row %u)\n",
		 (unsigned int)vid, ODI_SW_MGMT_ENTRY_UNI, ODI_SW_MGMT_ENTRY_PON, (unsigned int)vid);
	return 0;
}

int odi_sw_mgmt_apply(uint32_t vid)
{
	uint32_t old = odi_sw_mgmt_vid, target = vid, was = odi_sw_mgmt_clash;

	if (vid && (vid < ODI_SW_MGMT_VID_MIN || vid > ODI_SW_MGMT_VID_MAX))
		return MGMT_EINVAL;
	/* A VID a service of the OLT holds is never put on the switch: the
	 * service wins, and the VID asked for stays with the caller. */
	odi_sw_mgmt_clash = vid && mgmt_svc_has(vid) ? vid : 0;
	if (odi_sw_mgmt_clash)
		target = 0;
	if (odi_sw_mgmt_clash && odi_sw_mgmt_clash != was)
		MGMT_LOG("odi_switch: management VLAN %u suspended: the OLT provisions it for a service, its rules are out until that stops\n",
			 (unsigned int)vid);
	else if (!odi_sw_mgmt_clash && was && was == vid)
		MGMT_LOG("odi_switch: management VLAN %u: no service of the OLT holds it any more\n",
			 (unsigned int)vid);
	if (target == old)
		return 0;
	if (old)
		mgmt_clear();
	if (!target) {
		mgmt_template_restore();
		MGMT_LOG("odi_switch: management VLAN %u off, its rules removed\n", (unsigned int)old);
		return 0;
	}
	return mgmt_install(target);
}

int odi_sw_mgmt_boot(uint32_t vid)
{
	/* The tables were emptied since anything was written: nothing to take
	 * out, and the VID the hooks see is the one about to go in. */
	odi_sw_mgmt_vid = 0;
	/* Nor anything of the template to put back: the boot wrote it again,
	 * and slot 0 is taken as the boot and the replay left it. */
	mgmt_tmpl_held = 0;
	odi_sw_mgmt_clash = 0;
	/* The VLAN table is not emptied by the boot step: a VID held by an
	 * earlier call has its row put back here, the one asked for (if any)
	 * taken again by the install. */
	if (!vid || vid < ODI_SW_MGMT_VID_MIN || vid > ODI_SW_MGMT_VID_MAX || mgmt_svc_has(vid))
		mgmt_row_release();
	if (!vid)
		return 0;
	if (vid < ODI_SW_MGMT_VID_MIN || vid > ODI_SW_MGMT_VID_MAX)
		return MGMT_EINVAL;
	if (mgmt_svc_has(vid)) {
		odi_sw_mgmt_clash = vid;
		return 0;
	}
	return mgmt_install(vid);
}

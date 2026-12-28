/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Serve the actual native CLI protocol from synthetic service slots only.
 * No device is opened; any driver call fails the fixture. */
#include "omcid.h"

static int calls;

int __wrap_omci_drv_call(uint32_t cmd, void *buf, uint32_t len)
{
	(void)cmd; (void)buf; (void)len;
	calls++;
	return -1;
}

/* One slot of a rule that names one leg, for the compare fields. */
static void leg(int id, uint32_t gen, uint32_t dir, uint32_t om, uint32_t im)
{
	struct omci_bdgconn *r = &servtab[id];

	*r = servtab[1];
	r->service_id = id;
	r->dir = dir;
	r->vlan_op.rule_gen = gen;
	r->vlan_op.filter.outer_mode = om;
	r->vlan_op.filter.inner_mode = im;
}

/* What a rule compares beyond the VID, one slot a shape. */
static void compare_slots(void)
{
	const uint32_t gen = OMCI_VLAN_OPER_EXTVLAN_GEN;
	const uint32_t drop = OMCI_VLAN_OPER_EXTVLAN_DROP;
	const uint32_t no = OMCI_TAGF_UNTAGGED, yes = OMCI_TAGF_TAGGED;

	leg(10, gen, OMCI_DIR_US, no, no);
	servtab[10].vlan_op.filter.ethertype = OMCI_ETHTYPE_LITERAL | 0x8863;
	leg(11, gen, OMCI_DIR_US, no, no);
	servtab[11].vlan_op.filter.ethertype = OMCI_ETHTYPE_REST;
	leg(12, gen, OMCI_DIR_US, no, yes | OMCI_TAGF_VID | OMCI_TAGF_PRI);
	servtab[12].vlan_op.filter.inner.vid = 100;
	servtab[12].vlan_op.filter.inner.pri = 5;
	leg(13, gen, OMCI_DIR_US, no, yes | OMCI_TAGF_VID);
	servtab[13].vlan_op.filter.inner.vid = 0;
	leg(14, gen, OMCI_DIR_DS, yes | OMCI_TAGF_VID | OMCI_TAGF_PRI, yes);
	servtab[14].vlan_op.filter.outer.vid = 81;
	servtab[14].vlan_op.filter.outer.pri = 3;
	leg(15, gen, OMCI_DIR_US, OMCI_TAGF_ANY, yes);
	leg(16, drop, OMCI_DIR_US, no, yes | OMCI_TAGF_VID);
	servtab[16].vlan_op.filter.inner.vid = 707;
	leg(17, drop, OMCI_DIR_DS, no, yes | OMCI_TAGF_VID | OMCI_TAGF_PRI);
	servtab[17].vlan_op.filter.inner.vid = 707;
	servtab[17].vlan_op.filter.inner.pri = 2;
	/* Both ways: the way up takes untagged frames, the way back the tag
	 * that was added. */
	leg(18, OMCI_VLAN_OPER_EXTVLAN, OMCI_DIR_BI, no, no);
	servtab[18].vlan_op.inner_act.tag_op = OMCI_TAGOP_PUSH;
	servtab[18].vlan_op.inner_act.set_tag.vid = 37;
	servtab[18].vlan_op.out.tag_count = 1;
	/* Both ways on the priority alone. The EtherType bit is one the driver
	 * leaves out of such a rule. */
	leg(19, OMCI_VLAN_OPER_FILTER_INNER_PRI, OMCI_DIR_BI, OMCI_TAGF_ANY,
	    OMCI_TAGF_PRI | OMCI_TAGF_ETHTYPE);
	servtab[19].vlan_op.filter.ethertype = OMCI_ETHTYPE_ARP;
	servtab[19].vlan_op.filter.inner.pri = 4;
	servtab[19].vlan_op.out.out_tag.vid = OMCI_VID_ANY;
	servtab[19].vlan_op.out.out_tag.pri = 4;
	/* A legacy rule without S-tag that names a VID wants a C-tag. */
	leg(20, OMCI_VLAN_OPER_FILTER_SINGLETAG, OMCI_DIR_US, no, OMCI_TAGF_TCI);
	servtab[20].vlan_op.filter.inner.pri = 6;
}

int main(int argc, char **argv)
{
	struct omci_bdgconn *r = &servtab[1];

	apply_hw = argc < 2 || !str_eq(argv[1], "dry");
	if (argc < 2 || !str_eq(argv[1], "empty")) {
		ev_refused = 2;
		r->in_use = 1;
		r->service_id = 1;
		r->dir = OMCI_DIR_BI;
		r->uni_mask = 1;
		r->us_flow = 1;
		r->ds_flow = 2;
		r->vlan_op.rule_gen = OMCI_VLAN_OPER_FILTER_SINGLETAG;
		r->vlan_op.filter.outer_mode = OMCI_TAGF_ANY;
		r->vlan_op.filter.inner_mode = OMCI_TAGF_VID;
		r->vlan_op.filter.inner.vid = 37;
		r->vlan_op.out.out_tag.vid = 37;
		r->vlan_op.out.out_tag.pri = OMCI_PRI_ANY;
		r->vlan_op.outer_act.tag_op = OMCI_TAGOP_PASS;
		r->vlan_op.inner_act.tag_op = OMCI_TAGOP_PASS;
		flow_us[1].used = flow_ds[2].used = 1;
		flow_us[1].port = flow_ds[2].port = 20;

		/* Transparent QinQ: neither VID is stated by the installed rule. */
		servtab[2] = *r;
		servtab[2].service_id = 2;
		gen_no_vlan_filter_rule(&servtab[2].vlan_op);
		/* A stale, uninstalled descriptor must not contribute its VID. */
		servtab[3] = *r;
		servtab[3].in_use = 0;
		servtab[3].vlan_op.filter.inner.vid = 123;
		servtab[3].vlan_op.out.out_tag.vid = 123;
		servtab[4] = *r;
		servtab[4].in_use = SERV_PENDING;
		servtab[4].service_id = 4;

		/* One direction, with a known outer VID and an unknown inner VID. */
		servtab[5] = *r;
		servtab[5].service_id = 5;
		servtab[5].dir = OMCI_DIR_DS;
		servtab[5].vlan_op.rule_gen = OMCI_VLAN_OPER_EXTVLAN_GEN;
		servtab[5].vlan_op.filter.outer_mode = OMCI_TAGF_TAGGED | OMCI_TAGF_VID;
		servtab[5].vlan_op.filter.outer.vid = 81;
		servtab[5].vlan_op.filter.inner_mode = OMCI_TAGF_TAGGED;
		servtab[5].vlan_op.outer_act.tag_op = OMCI_TAGOP_POP;

		if (argc > 1 && str_eq(argv[1], "compare"))
			compare_slots();
	}
	cliq = mq_open(OMCLI_KEY, 1);
	if (cliq < 0)
		return 1;
	out("ready\n");
	out_flush();
	for (int i = 0; i < 5000; i++) {
		if (cli_poll()) {
			mq_remove(cliq);
			return calls ? 2 : 0;
		}
		sys_nanosleep(0, 2000000);
	}
	mq_remove(cliq);
	return 3;
}

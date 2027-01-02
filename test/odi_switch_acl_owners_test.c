/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_switch_acl_owners_test.c -- every owner of ACL rules at once, over a
 * model of the table engine: the management VLAN, the snooping rules, a group
 * counter and an extended VLAN discard.
 *
 * What it pins: the exact words of each rule; that the two management rules
 * and the isolation masks of the PON and CPU ports, which keep the fibre away
 * from the stick, stay word for word through provisioning, a MIB reset, the
 * other owners coming and going, and the platform step run again; and that a
 * table write that times out, landed or not, never leaves half a rule valid.
 *
 * Usage: odi_switch_acl_owners_test. Returns non-zero on any failure.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int n_warn;	/* what the driver says about a failed clear */
#define ACL_WARN(fmt, ...) (n_warn++)

#include "odi_switch_unity.h"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_switch_cmd.c"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_switch_bdgconn.c"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_switch_mgmt.c"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_switch_mcast.c"
/* Both files have a static of this name; here they are one unit. */
#define saved_tmpl mcc_saved_tmpl
#include "../kernel/extra/drivers/net/ethernet/odi/odi_switch_mc_count.c"
#undef saved_tmpl
#include "../src/omci/extvlan.c"
#include "bdgconn_rules.h"

static int failures;

static void ok(int cond, const char *label)
{
	if (cond)
		return;
	fprintf(stderr, "FAIL: %s\n", label);
	failures++;
}

static uint32_t reg(uint32_t off)
{
	return odi_mock.regs[odi_mock_slot(off)];
}

/* ---- the ACL tables, as the engine holds them ------------------------------ */

#define ENTRIES		96U
#define ONES_ROW	128U	/* the ones plane, in the pattern table */
#define KIND_PATTERN	2U
#define KIND_ACTION	3U

struct row {
	uint32_t ones[5], zeros[5], act[3];
};
static struct row acl[ENTRIES];

static unsigned int nw;			/* ACL writes since fail_at was set */
static unsigned int fail_at, fail_n;	/* writes fail_at .. + fail_n - 1 time out, 1 the first */
static int fail_lands;			/* they reach the table all the same */

static void stuck(int on)
{
	odi_mock.poll_stuck = on;
	odi_mock.regs[odi_mock_slot(ODI_SW_TABLE_STATUS_OFF)] = on ? ODI_SW_TABLE_STATUS_IN_PROGRESS : 0U;
}

static void engine(uint32_t off, uint32_t val)
{
	uint32_t kind = val & 7U, row = (val >> 9) & 0xfffU, *to, n, i;

	if (off != ODI_SW_TABLE_CMD_OFF || !(val & (1U << 31)))
		return;
	stuck(0);
	if (kind != KIND_PATTERN && kind != KIND_ACTION)
		return;
	i = kind == KIND_PATTERN && row >= ONES_ROW ? row - ONES_ROW : row;
	if (i >= sizeof(acl) / sizeof(acl[0])) {
		fprintf(stderr, "table command for row %u, past the ACL tables\n", row);
		abort();
	}
	if (kind == KIND_ACTION) {
		to = acl[i].act;
		n = 3;
	} else {
		to = row >= ONES_ROW ? acl[i].ones : acl[i].zeros;
		n = 5;
	}
	if (!(val & (1U << 3))) {
		for (i = 0; i < n; i++)
			odi_mock.regs[odi_mock_slot(ODI_SW_TABLE_READ_WORD(n - 1U - i))] = to[i];
		return;
	}
	nw++;
	if (fail_at && nw >= fail_at && nw < fail_at + fail_n) {
		stuck(1);
		if (!fail_lands)
			return;
	}
	for (i = 0; i < n; i++)
		to[i] = odi_mock.regs[odi_mock_slot(ODI_SW_TABLE_WRITE_WORD(n - 1U - i))];
}

static int valid(uint32_t e)
{
	return !!(acl[e].ones[0] & ODI_SW_MC_RULE_VALID);
}

/* ---- the words of each rule ------------------------------------------------ */

static const struct {
	uint32_t entry;
	struct row r;
	uint32_t classes;
} want[] = {
	/* VID 4000 from the UNI trapped, from the PON dropped. */
	{ 6, { { 0x10000, 0, 0, 0, 0x0fa00400 }, { 0, 0, 0, 0, 0x005ff807 }, { 0, 0x600, 0 } }, 0x10 },
	{ 7, { { 0x10000, 0, 0, 0, 0x0fa01000 }, { 0, 0, 0, 0, 0x005fec07 }, { 0, 0x200, 0 } }, 0x10 },
	/* IGMP, then MLD types 130 and 131, 132, 143, mirrored to the CPU. */
	{ 8, { { 0x10000, 0, 0, 0x00000002, 0x08000406 }, { 0, 0, 0, 0x000000fd, 0xf7fff801 },
	       { 0, 0x500, 0 } }, 0x10 },
	{ 9, { { 0x10000, 0, 0, 0x8200003a, 0x86dd0402 }, { 0, 0, 0, 0x7c0000c5, 0x7922f805 },
	       { 0, 0x500, 0 } }, 0x10 },
	{ 10, { { 0x10000, 0, 0, 0x8400003a, 0x86dd0402 }, { 0, 0, 0, 0x7b0000c5, 0x7922f805 },
		{ 0, 0x500, 0 } }, 0x10 },
	{ 11, { { 0x10000, 0, 0, 0x8f00003a, 0x86dd0402 }, { 0, 0, 0, 0x700000c5, 0x7922f805 },
		{ 0, 0x500, 0 } }, 0x10 },
	/* The discard of VID 20 from the UNI. */
	{ 16, { { 0x10000, 0, 0, 0, 0x00140405 }, { 0, 0, 0, 0, 0x0febf802 }, { 0, 0x200, 0 } }, 0x10 },
	/* 01:00:5e:7f:4d:01 from the PON, counted. */
	{ 48, { { 0x10000, 0, 0, 0x01005e7f, 0x4d011001 }, { 0, 0, 0, 0xfeffa180, 0xb2feec06 },
		{ 0, 0x008, 0 } }, 0x08 },
	/* VID 20 from the UNI, counted. */
	{ 64, { { 0x10000, 0x00140000, 0, 0, 0x00000401 }, { 0, 0x0feb0000, 0, 0, 0x0000f806 },
		{ 0, 0x00c, 0 } }, 0x08 },
};
#define N_WANT	(sizeof(want) / sizeof(want[0]))

static int whole(unsigned int i)
{
	return !memcmp(&acl[want[i].entry], &want[i].r, sizeof(struct row));
}

static int in(unsigned int i)
{
	return whole(i) && reg(0x15048U + 4U * want[i].entry) == want[i].classes;
}

/* The entries from..to of want[] are in, word for word, and no other entry
 * is valid. */
static int only(unsigned int from, unsigned int to)
{
	uint32_t e;
	unsigned int i;

	for (e = 0; e < ENTRIES; e++) {
		for (i = from; i <= to && want[i].entry != e; i++)
			;
		if (i <= to ? !in(i) : valid(e))
			return 0;
	}
	return 1;
}

/* What keeps the fibre away from the stick: the PON port never forwards to
 * the CPU and the CPU never to the PON by lookup; with the management VLAN on,
 * its two rules, and slot 0 of their template the C-tag. */
static void fibre_shut(const char *when)
{
	char s[128];

	snprintf(s, sizeof s, "%s: the isolation masks of the PON and CPU ports", when);
	ok(reg(0x27004U) == 0x003fd807U, s);
	snprintf(s, sizeof s, "%s: the management rules word for word", when);
	ok(in(0) && in(1) && (reg(0x15008U) & 0x7fU) == 0x09U, s);
	snprintf(s, sizeof s, "%s: lookup and permit on for the UNI and the PON", when);
	ok((reg(0x15040U) & 5U) == 5U && (reg(0x15044U) & 5U) == 5U, s);
}

/* ---- the owners ------------------------------------------------------------ */

#define SNOOP	(ODI_SW_MC_SNOOP_COPY | ODI_SW_MC_SNOOP_MLD | \
		 ODI_SW_MC_SNOOP_PON_DROP | ODI_SW_MC_SNOOP_PON_DROP6)

static int mgmt_on(void) { return odi_sw_mgmt_apply(4000); }
static int mgmt_off(void) { return odi_sw_mgmt_apply(0); }
static int snoop_on(void) { return odi_switch_mcast_snoop_set(SNOOP); }
static int snoop_off(void) { return odi_switch_mcast_snoop_set(0); }

static int count_on(void)
{
	static const uint8_t mac[6] = { 0x01, 0x00, 0x5e, 0x7f, 0x4d, 0x01 };
	struct odi_sw_mc_count r;

	memset(&r, 0, sizeof r);
	r.op = ODI_SW_MCC_SET;
	r.port = ODI_SW_MCC_PORT_PON;
	r.match = ODI_SW_MCC_MATCH_MAC;
	memcpy(r.mac, mac, 6);
	memset(r.mac_mask, 0xff, 6);
	return odi_sw_mc_count_request(&r);
}

static int count_off(void)
{
	odi_sw_mc_count_release(0);
	return 0;
}

static int tag_on(void)
{
	struct odi_sw_mc_count r;

	memset(&r, 0, sizeof r);
	r.op = ODI_SW_MCC_SET;
	r.slot = ODI_SW_MCC_SLOTS;
	r.port = ODI_SW_MCC_PORT_UNI;
	r.match = ODI_SW_MCC_MATCH_CTAG;
	r.dst = 20;
	return odi_sw_mc_count_request(&r);
}

static int tag_off(void)
{
	odi_sw_mc_count_release(1);
	return 0;
}

static int drop_on(void)
{
	struct evtocd_drop d;
	struct omci_vlan_oper vr;
	struct omci_bdgconn b;

	d.vid = 20;
	d.pri = -1;
	evtocd_drop_oper(&d, -1, &vr);
	bdg_conn(&b, 700, OMCI_DIR_US, 5, 4, 5, &vr);
	return odi_switch_cmd(51, &b, sizeof b);
}

static int drop_off(void)
{
	int32_t sid = 700;

	return odi_switch_cmd(50, &sid, sizeof sid);
}

static const struct {
	const char *name;
	int (*on)(void), (*off)(void);
	unsigned int from, to;		/* its rules in want[] */
} owners[] = {
	{ "management VLAN", mgmt_on, mgmt_off, 0, 1 },
	{ "snooping", snoop_on, snoop_off, 2, 5 },
	{ "discard", drop_on, drop_off, 6, 6 },
	{ "counter", count_on, count_off, 7, 7 },
	{ "tag counter", tag_on, tag_off, 8, 8 },
};
#define N_OWNERS (sizeof(owners) / sizeof(owners[0]))

static void boot(int platform)
{
	unsigned int e;

	fail_at = 0;
	odi_mock_reset();
	odi_mock_port_isolation_reset_state();
	odi_mock_write_hook = engine;
	/* The tables come up with whatever they held; the platform step
	 * empties them. */
	for (e = 0; e < ENTRIES; e++)
		memset(&acl[e], platform ? 0xff : 0, sizeof acl[e]);
	/* A fresh kernel holds nothing of its owners. */
	held = 0;
	ntracked = 0;
	memset(slots, 0, sizeof slots);
	nused = 0;
	log_type = 0;
	vlan_mgmt_vid = 0;
	odi_sw_mgmt_vid = 0;
	if (platform)
		odi_switch_init_platform();
	for (e = 0; e < ENTRIES; e++)
		odi_mock.regs[odi_mock_slot(0x15048U + 4U * e)] = 0x7fU;
	for (e = 0; e < ODI_SW_ACL_DROP_MAX; e++)
		odi_sw_acl[e].used = 0;
	odi_switch_cmd_reset_state();
}

/* ---- tests ----------------------------------------------------------------- */

static void test_together(void)
{
	unsigned int i, k;

	boot(1);
	ok(only(1, 0), "boot: no rule valid, the junk of the tables gone");
	ok(reg(0x27004U) == 0x003fd807U, "boot: the isolation masks");
	ok(odi_sw_mgmt_boot(4000) == 0, "boot with the management VLAN");
	ok(only(0, 1), "its two rules and no other");
	fibre_shut("boot");

	for (i = 1; i < N_OWNERS; i++)
		ok(owners[i].on() == 0, owners[i].name);
	ok(only(0, N_WANT - 1U), "every rule of every owner word for word, no other entry valid");
	fibre_shut("all in");

	ok(odi_switch_mcast_snoop_set(SNOOP | ODI_SW_MC_SNOOP_TRAP) == 0, "the take");
	fibre_shut("take");
	for (k = 2; k <= 5; k++)
		ok(acl[want[k].entry].act[1] == 0x600U, "the take: the action a trap");
	ok(snoop_on() == 0 && only(0, N_WANT - 1U), "back to the copy: every rule as before");

	odi_switch_cmd_reset_state();
	ok(!valid(16) && in(2) && in(3) && in(4) && in(5) && in(7),
	   "MIB reset: the discard out, snooping and the counter stay");
	fibre_shut("MIB reset");
	ok(drop_on() == 0 && odi_sw_mgmt_apply(4000) == 0 && only(0, N_WANT - 1U),
	   "provisioned again, as after a respawn of omcid: every rule as before");
	fibre_shut("provisioned again");

	for (i = 1; i < N_OWNERS; i++)
		(void)owners[i].off();
	ok(only(0, 1), "the others out: the management rules alone");
	fibre_shut("others out");

	odi_switch_init_platform();
	ok(only(1, 0), "the platform step again: no rule valid");
	ok(odi_sw_mgmt_boot(4000) == 0 && only(0, 1), "and the management rules in again");
	fibre_shut("platform step again");
}

/* No rule of the owner valid unless it is whole, its action and class word
 * included. */
static int no_half(unsigned int o)
{
	unsigned int i;

	for (i = owners[o].from; i <= owners[o].to; i++)
		if (valid(want[i].entry) && !in(i))
			return 0;
	return 1;
}

static int none_valid(unsigned int o)
{
	unsigned int i;

	for (i = owners[o].from; i <= owners[o].to; i++)
		if (valid(want[i].entry))
			return 0;
	return 1;
}

/* Writes at .. at + n - 1 of the install, then of the removal, time out. */
static void test_timeouts(void)
{
	unsigned int o, at, n, hit;
	int off;
	char s[128];

	for (o = 0; o < N_OWNERS; o++)
	for (off = 0; off < 2; off++)
	for (fail_lands = 0; fail_lands < 2; fail_lands++)
	for (n = 1; n <= 8; n++)
	for (at = 1; at <= 40; at++) {
		int rc;

		boot(0);
		if (off)
			(void)owners[o].on();
		nw = 0;
		n_warn = 0;
		fail_at = at;
		fail_n = n;
		rc = off ? owners[o].off() : owners[o].on();
		hit = nw >= at;
		fail_at = 0;
		stuck(0);
		if (!hit)
			break;
		snprintf(s, sizeof s, "%s %s, %u writes from %u time out, landed %d", owners[o].name,
			 off ? "off" : "on", n, at, fail_lands);
		ok(off || rc != 0, s);
		ok(no_half(o), s);
		if (n == 1)
			ok(none_valid(o), s);
		ok(none_valid(o) || n_warn, s);
	}
}

int main(void)
{
	test_together();
	test_timeouts();
	if (failures) {
		fprintf(stderr, "odi_switch_acl_owners_test: %d failure(s)\n", failures);
		return 1;
	}
	puts("odi_switch_acl_owners_test: all checks passed");
	return 0;
}

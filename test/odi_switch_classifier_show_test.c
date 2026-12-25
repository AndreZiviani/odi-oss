/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* odi_switch_classifier_show_test.c -- /proc/odi_gpon/classifier
 * (odi_switch_classifier_show()) against a model of the table engine that
 * keeps what TABLE_CMD writes and answers what it reads: the rows cmd 51
 * writes read back equal, in both rule layouts and both directions, through
 * inserts that move rows, a rewrite in place and a delete; and a rule, mask,
 * action or template changed behind the driver, a row lost, a row nobody
 * wrote and a read that never finishes each show as what they are. The
 * default row 255 is written from the module-load table itself, argv[1].
 * Host-side. Part of `make test-host`.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "odi_switch_unity.h"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_switch_cmd.c"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_switch_bdgconn.c"

#include "bdgconn_rules.h"

static int failures;

static void ok(int cond, const char *label)
{
	printf("  %-66s %s\n", label, cond ? "ok" : "FAIL");
	if (!cond)
		failures++;
}

/* The engine: a store per TABLE_KIND, a row the words as TABLE_WRITE_WORD
 * takes them. TABLE_READ_WORD past the words of the table keeps old bits. */
#define KIND_CF		4U	/* mask rows 0..255, rule rows 256..511 */
#define KIND_CF_ACT	5U
#define RULE(row)	(256U + (row))
static uint32_t store[8][4096][5];
static int stuck_row = -1;	/* a read of this TABLE_CMD row of KIND_CF never ends */
static unsigned int reads, writes, reads_after_stuck;
static int stuck;

static uint32_t *reg(uint32_t off)
{
	return &odi_mock.regs[odi_mock_slot(off)];
}

static void engine(uint32_t off, uint32_t val)
{
	uint32_t kind = val & 7U, row = (val >> 9) & 0xfffU;
	unsigned int i, n = kind == KIND_CF ? 2U : kind == KIND_CF_ACT ? 3U : 1U;

	if (off != ODI_SW_TABLE_CMD_OFF || !(val & (1U << 31)))
		return;
	if (val & (1U << 3)) {
		writes++;
		for (i = 0; i < n; i++)
			store[kind][row][i] = *reg(ODI_SW_TABLE_WRITE_WORD(i));
		return;
	}
	reads++;
	if (stuck)
		reads_after_stuck++;
	if (kind == KIND_CF && (int)row == stuck_row) {
		stuck = 1;
		odi_mock.poll_stuck = 1;
		*reg(ODI_SW_TABLE_STATUS_OFF) = ODI_SW_TABLE_STATUS_IN_PROGRESS;
		return;
	}
	for (i = 0; i < n; i++)
		*reg(ODI_SW_TABLE_READ_WORD(i)) = store[kind][row][i];
}

static char text[2U * ODI_SWITCH_CLASSIFIER_SHOW_MAX];

static void put(void *ctx, const char *line)
{
	(void)ctx;
	if (strlen(text) + strlen(line) < sizeof text)
		strcat(text, line);
}

static void show(void)
{
	text[0] = 0;
	reads = writes = reads_after_stuck = 0;
	stuck = 0;
	odi_switch_classifier_show(put, NULL);
	odi_mock.poll_stuck = 0;
	*reg(ODI_SW_TABLE_STATUS_OFF) = 0;
}

static int same(const char *want)
{
	if (!strcmp(text, want))
		return 1;
	printf("--- expected\n%s--- got\n%s", want, text);
	return 0;
}

static int activate(int id, uint32_t dir, const struct omci_vlan_oper *vr)
{
	struct omci_bdgconn b;

	bdg_conn(&b, id, dir, 1, 1, 1, vr);
	return odi_switch_cmd(51, &b, sizeof b);
}

/* Rows of the software table on the S-tag template. */
static int template_rows(void)
{
	unsigned int i;
	int n = 0;

	for (i = 0; i < ODI_SW_CF_ROWS; i++)
		n += odi_sw_cf[i].used && odi_sw_cf[i].tmpl;
	return n;
}

/* The default row, from the lines of the module-load replay. */
static int default_row(const char *path)
{
	FILE *f = fopen(path, "r");
	char line[256];
	int rows = 0;

	while (f && fgets(line, sizeof line, f)) {
		unsigned int t, idx, n, w[3] = { 0, 0, 0 };
		uint32_t data[3];

		if (sscanf(line, "cat=%*u grp=%*u TABLE table=%u idx=%x n=%u words=%x %x %x",
			   &t, &idx, &n, &w[0], &w[1], &w[2]) < 5 || idx != 255U ||
		    (t != ODI_SW_TBL_CLS_RULE_B && t != ODI_SW_TBL_CLS_MASK_B &&
		     t != ODI_SW_TBL_CLS_DS_ACTION))
			continue;
		data[0] = w[0];
		data[1] = w[1];
		data[2] = w[2];
		rows += !odi_switch_table_write(t, idx, data, n);
	}
	if (f)
		fclose(f);
	return rows;
}

int main(int argc, char **argv)
{
	struct omci_vlan_oper vr;
	uint32_t keep;
	int32_t id;

	if (argc != 2)
		return 2;
	odi_mock_reset();
	odi_mock_write_hook = engine;
	odi_switch_cmd_reset_state();
	/* 128 rows in the second layout, as programmed on the stick. */
	*reg(ODI_SW_CLASSIFY_SETUP_OFF) = 128U << 5;

	puts("nothing provisioned:");
	show();
	ok(same("row 255 differs: expected rule 00010000 80000000 mask 00000000 00000000 "
		"action 00000000 00240000 80240000 template 0, chip none\nrows_read 256\n"),
	   "the default row missing is a difference");
	ok(default_row(argv[1]) == 3, "row 255 of the module-load replay, three tables");
	show();
	ok(same("row 255 ok\nrows_read 256\n"), "only the default row");
	ok(reads == 256U + 2U && !writes, "a rule read a row, two more for a valid one, no write");

	puts("three services, one of an EtherType:");
	bdg_gen_vid_filter(&vr, 12, -1);
	ok(activate(1, OMCI_DIR_US | OMCI_DIR_DS, &vr) == 0, "a tagged service, two rows");
	bdg_gen_vid_filter(&vr, 13, 4);
	ok(activate(2, OMCI_DIR_US | OMCI_DIR_DS, &vr) == 0, "one with a priority, moves them up");
	bdg_gen_manual(&vr, 11, 0, 0);
	ok(activate(3, OMCI_DIR_US | OMCI_DIR_DS, &vr) == 0, "the manual tag, a row at the bottom");
	{
		struct omci_bdgconn b;

		bdg_rule_init(&b);
		b.vlan_op.rule_gen = OMCI_VLAN_OPER_EXTVLAN_GEN;
		b.vlan_op.filter.outer_mode = OMCI_TAGF_UNTAGGED;
		b.vlan_op.filter.inner_mode = OMCI_TAGF_UNTAGGED;
		b.vlan_op.filter.ethertype = OMCI_ETHTYPE_LITERAL | 0x888eU;
		vr = b.vlan_op;
	}
	ok(activate(4, OMCI_DIR_US, &vr) == 0, "an EtherType rule, in the second layout");
#define ALL_OK "row 64 ok\nrow 65 ok\nrow 66 ok\nrow 67 ok\nrow 68 ok\nrow 128 ok\nrow 254 ok\nrow 255 ok\nrows_read 256\n"
	show();
	ok(same(ALL_OK), "every row matches");
	odi_switch_bdgconn_ds_pri_set(1, 5);
	bdg_gen_vid_filter(&vr, 12, -1);
	ok(activate(1, OMCI_DIR_US | OMCI_DIR_DS, &vr) == 0, "a service sent again");
	show();
	ok(same(ALL_OK), "still every row, the rewritten ones too");

	puts("bits that are no part of a row:");
	store[KIND_CF][RULE(64)][1] |= 0xfffe0000U;
	store[KIND_CF][64][1] ^= 0x00010000U;
	store[KIND_CF_ACT][64][2] |= 0xfffffff8U;
	show();
	ok(same(ALL_OK), "stale high bits and the written-again flag do not count");

	puts("rows changed behind the driver:");
	keep = store[KIND_CF][RULE(64)][0];
	store[KIND_CF][RULE(64)][0] ^= 1U << ODI_SW_CF_W1_VID_SHIFT;
	show();
	ok(strstr(text, "row 64 differs: expected rule 00010000 ") && strstr(text, "row 65 ok\n"),
	   "a rule: that row differs, the next does not");
	store[KIND_CF][RULE(64)][0] = keep;
	keep = store[KIND_CF][65][0];
	store[KIND_CF][65][0] ^= 1U;
	show();
	ok(strstr(text, "row 65 differs: ") != NULL, "a mask");
	store[KIND_CF][65][0] = keep;
	keep = store[KIND_CF_ACT][254][0];
	store[KIND_CF_ACT][254][0] ^= 1U << ODI_SW_CF_A2_US_FLOW_SHIFT;
	show();
	ok(strstr(text, "row 254 differs: ") != NULL, "an upstream action");
	store[KIND_CF_ACT][254][0] = keep;
	*reg(ODI_SW_CLASSIFY_PATTERN_SEL(2)) ^= 1U << (66U % 32U);
	show();
	ok(strstr(text, "row 66 differs: ") && strstr(text, " template 0, chip ") &&
	   strstr(text, " template 1\n"), "the template bit");
	*reg(ODI_SW_CLASSIFY_PATTERN_SEL(2)) ^= 1U << (66U % 32U);
	keep = store[KIND_CF][RULE(67)][1];
	store[KIND_CF][RULE(67)][1] = 0;
	show();
	ok(strstr(text, "row 67 differs: expected rule ") && strstr(text, ", chip none\n"),
	   "a row lost");
	store[KIND_CF][RULE(67)][1] = keep;

	store[KIND_CF][RULE(3)][1] = 0x00010000U;
	store[KIND_CF][RULE(3)][0] = 0x80005008U;
	store[KIND_CF][3][0] = 0x007fa810U;
	store[KIND_CF_ACT][3][0] = 0x88240003U;
	store[KIND_CF_ACT][3][1] = 0x0f240005U;
	show();
	ok(same("row 3 differs: expected none, chip rule 00010000 80005008 "
		"mask 00000000 007fa810 action 00000000 0f240005 88240003 template 0\n" ALL_OK),
	   "a row nobody wrote, words in table order");
	store[KIND_CF][RULE(3)][1] = 0;

	puts("a read that never finishes:");
	stuck_row = (int)RULE(66);
	show();
	ok(same("row 64 ok\nrow 65 ok\nrow 66 timeout\n"), "the list ends there, no rows_read line");
	ok(reads_after_stuck == 0, "and nothing more is asked of the engine");
	stuck_row = 200;	/* a mask row: not valid, so not read */
	show();
	ok(same(ALL_OK), "the mask of a row that is not valid is not read");
	stuck_row = 128;
	show();
	ok(strstr(text, "row 128 timeout\n") && !strstr(text, "rows_read"), "a mask read counts too");
	stuck_row = -1;

	puts("a service taken out:");
	id = 2;
	ok(odi_switch_cmd(50, &id, sizeof id) == 0, "cmd 50");
	show();
	ok(!strstr(text, "differs") && strstr(text, "rows_read 256\n") && strcmp(text, ALL_OK),
	   "its rows are gone from both sides");

	puts("a rule on the S-tag:");
	vr.filter = (struct omci_vlan_filter){
		.outer_mode = OMCI_TAGF_TAGGED | OMCI_TAGF_VID, .outer.vid = 300,
		.inner_mode = OMCI_TAGF_TAGGED, .ethertype = OMCI_ETHTYPE_NO_CARE };
	vr.rule_gen = OMCI_VLAN_OPER_EXTVLAN_GEN;
	id = 5;
	ok(activate(id, OMCI_DIR_US, &vr) == 0, "cmd 51");
	show();
	ok(!strstr(text, "differs") && strstr(text, "rows_read 256\n") && template_rows() == 1,
	   "its row matches, on the other template");
	ok(odi_switch_cmd(50, &id, sizeof id) == 0, "and out again");

	puts("every row different, the longest list:");
	{
		unsigned int i;
		int rows = 0;

		for (i = 0; i < ODI_SW_CF_ROWS; i++) {
			odi_sw_cf[i] = (struct odi_sw_cf_row){ .used = 1 };
			store[KIND_CF][RULE(i)][1] = ODI_SW_CF_W0_VALID;
			store[KIND_CF][RULE(i)][0] = 1;
		}
		show();
		for (i = 0; text[i]; i++)
			rows += text[i] == '\n';
		ok(rows == 257 && strstr(text, "row 255 differs: ") && !strstr(text, "none"),
		   "256 rows with both sides");
		ok(strlen(text) < ODI_SWITCH_CLASSIFIER_SHOW_MAX,
		   "fits the buffer the proc file opens with");
	}

	printf("%s (%d failures)\n", failures ? "FAILED" : "all ok", failures);
	return failures != 0;
}

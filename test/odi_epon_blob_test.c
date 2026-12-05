/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_epon_blob_test.c -- what the blob parser (odi_replay_blob.c) accepts
 * of an EPON init table, and what the replay engine (odi_replay.c) does
 * with the two record kinds only that table holds: a FIELD record changes
 * the bits of its mask and no other, a DELAY record reaches the delay hook
 * and nothing else.
 *
 * Each rule is checked on a copy of the shipped epon_init.bin with one
 * record edited and the CRC put right again, so only the rule under test
 * can refuse the file.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "odi_switch_unity.h"
#include "odi_replay_fw_host.h"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_epon_init.c"

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

/* The record layout (odi_replay_blob.c). */
#define REC_KIND	0
#define REC_CATEGORY	1
#define REC_GROUP	2
#define REC_PHASE	3
#define REC_TABLE	4
#define REC_N_WORDS	6
#define REC_OFFSET	8
#define REC_VALUE	12
#define REC_WORDS	16

static void put_be16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static void put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static void reseal(uint8_t *data, size_t size)
{
	uint32_t crc = odi_replay_crc32_update(~0U, data, 20);

	crc = odi_replay_crc32_update(crc, data + ODI_REPLAY_BLOB_HEADER_SIZE,
				      size - ODI_REPLAY_BLOB_HEADER_SIZE);
	put_be32(data + 20, crc ^ ~0U);
}

static uint8_t *shipped;
static size_t shipped_size;
static uint32_t shipped_count;

static uint8_t *rec_of(uint8_t *data, uint32_t i)
{
	return data + ODI_REPLAY_BLOB_HEADER_SIZE + (size_t)i * ODI_REPLAY_BLOB_RECORD_SIZE;
}

/* The first record of a kind, from record `from` on. */
static uint32_t first_of(const uint8_t *data, uint8_t kind, uint32_t from)
{
	uint32_t i;

	for (i = from; i < shipped_count; i++)
		if (rec_of((uint8_t *)data, i)[REC_KIND] == kind)
			return i;
	fprintf(stderr, "odi_epon_blob_test: the shipped table has no record of kind %u\n", kind);
	exit(1);
}

/* A copy of the shipped table with edit() applied to record i; the parse
 * result, and why it was refused. */
static int edited(uint32_t i, void (*edit)(uint8_t *rec), const char **why,
		  enum odi_replay_table as)
{
	struct odi_replay_blob blob;
	uint8_t *copy = malloc(shipped_size);
	int rc;

	if (!copy)
		exit(1);
	memcpy(copy, shipped, shipped_size);
	if (edit)
		edit(rec_of(copy, i));
	reseal(copy, shipped_size);
	*why = "";
	rc = odi_replay_blob_parse(copy, shipped_size, as, &blob, why);
	free(copy);
	return rc;
}

static void e_mask_empty(uint8_t *r) { put_be32(r + REC_WORDS, 0); put_be32(r + REC_VALUE, 0); }
static void e_value_outside(uint8_t *r)
{
	put_be32(r + REC_WORDS, 0x0000000f);
	put_be32(r + REC_VALUE, 0x00000010);
}
static void e_field_second_word(uint8_t *r) { put_be32(r + REC_WORDS + 4, 1); }
static void e_field_two_words(uint8_t *r) { put_be16(r + REC_N_WORDS, 2); }
static void e_field_table(uint8_t *r) { put_be16(r + REC_TABLE, 23); }
static void e_phase_past(uint8_t *r) { r[REC_PHASE] = ODI_REPLAY_BLOB_EPON_PHASES; }
static void e_phase_back(uint8_t *r) { r[REC_PHASE] = 0; }
static void e_category(uint8_t *r) { r[REC_CATEGORY] = 1; }
static void e_group(uint8_t *r) { r[REC_GROUP] = 1; }
static void e_kind_unknown(uint8_t *r) { r[REC_KIND] = 9; }
static void e_delay_zero(uint8_t *r) { put_be32(r + REC_VALUE, 0); }
static void e_delay_long(uint8_t *r) { put_be32(r + REC_VALUE, ODI_REPLAY_BLOB_DELAY_MAX_US + 1U); }
static void e_delay_max(uint8_t *r) { put_be32(r + REC_VALUE, ODI_REPLAY_BLOB_DELAY_MAX_US); }
static void e_delay_offset(uint8_t *r) { put_be32(r + REC_OFFSET, 4); }
static void e_delay_word(uint8_t *r) { put_be32(r + REC_WORDS, 1); }

static void test_rules(void)
{
	const char *why;
	uint32_t field = first_of(shipped, ODI_REPLAY_FIELD, 0);
	uint32_t delay = first_of(shipped, ODI_REPLAY_DELAY, 0);
	uint32_t last = shipped_count - 1;

	CHECK(edited(0, NULL, &why, ODI_REPLAY_TABLE_EPON_INIT) == 0, "the shipped table parses");

	CHECK(edited(field, e_mask_empty, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL &&
	      strstr(why, "empty mask"), "a field with no mask is refused");
	CHECK(edited(field, e_value_outside, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL &&
	      strstr(why, "outside its mask"), "a value outside its mask is refused");
	CHECK(edited(field, e_field_second_word, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL,
	      "a field with a second word is refused");
	CHECK(edited(field, e_field_two_words, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL,
	      "a field that claims two words is refused");
	CHECK(edited(field, e_field_table, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL,
	      "a field that names a table is refused");

	CHECK(edited(last, e_phase_past, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL &&
	      strstr(why, "phase out of range"), "a phase past the last is refused");
	CHECK(edited(last, e_phase_back, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL &&
	      strstr(why, "not grouped"), "a phase out of order is refused");
	CHECK(edited(field, e_category, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL &&
	      edited(field, e_group, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL,
	      "the two bytes the table does not use must be 0");
	CHECK(edited(field, e_kind_unknown, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL,
	      "an unknown kind is refused");

	CHECK(edited(delay, e_delay_zero, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL &&
	      strstr(why, "out of range"), "a wait of nothing is refused");
	CHECK(edited(delay, e_delay_long, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL,
	      "a wait of more than a second is refused");
	CHECK(edited(delay, e_delay_max, &why, ODI_REPLAY_TABLE_EPON_INIT) == 0,
	      "a wait of a second is the longest allowed");
	CHECK(edited(delay, e_delay_offset, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL &&
	      edited(delay, e_delay_word, &why, ODI_REPLAY_TABLE_EPON_INIT) == -EINVAL,
	      "a wait carries its time and nothing else");

	/* The table is the EPON one and no other: loaded as another it is
	 * refused, and no other table may hold its record kinds. */
	CHECK(edited(0, NULL, &why, ODI_REPLAY_TABLE_SDKINIT) != 0, "not an sdkinit table");
	CHECK(edited(0, NULL, &why, ODI_REPLAY_TABLE_MODLOAD) != 0, "nor a modload one");
	CHECK(edited(0, NULL, &why, ODI_REPLAY_TABLE_GPON_INIT) != 0, "nor a GPON init one");
}

/* A FIELD or a row fill of the VLAN table in another table. */
static void e_to_field(uint8_t *r)
{
	memset(r + REC_TABLE, 0, ODI_REPLAY_BLOB_RECORD_SIZE - REC_TABLE);
	r[REC_KIND] = ODI_REPLAY_FIELD;
	put_be16(r + REC_N_WORDS, 1);
	put_be32(r + REC_OFFSET, 0x00017000);
	put_be32(r + REC_VALUE, 1);
	put_be32(r + REC_WORDS, 1);
}

static void e_to_delay(uint8_t *r)
{
	memset(r + REC_TABLE, 0, ODI_REPLAY_BLOB_RECORD_SIZE - REC_TABLE);
	r[REC_KIND] = ODI_REPLAY_DELAY;
	put_be32(r + REC_VALUE, 100);
}

static void test_other_tables(void)
{
	static const enum odi_replay_table others[] = {
		ODI_REPLAY_TABLE_SDKINIT, ODI_REPLAY_TABLE_MODLOAD, ODI_REPLAY_TABLE_GPON_INIT,
	};
	unsigned int t;

	for (t = 0; t < sizeof(others) / sizeof(others[0]); t++) {
		struct odi_replay_blob blob;
		struct odi_replay_fw fw;
		const char *why = "";
		uint8_t *copy;
		size_t size;

		if (odi_replay_fw_load(others[t], &fw)) {
			CHECK(0, "a shipped table loads");
			continue;
		}
		size = ODI_REPLAY_BLOB_HEADER_SIZE + (size_t)fw.blob.count * ODI_REPLAY_BLOB_RECORD_SIZE;
		copy = malloc(size);
		if (!copy)
			exit(1);
		memcpy(copy, fw.blob.records - ODI_REPLAY_BLOB_HEADER_SIZE, size);
		odi_replay_fw_release(&fw);

		e_to_field(rec_of(copy, 0));
		reseal(copy, size);
		CHECK(odi_replay_blob_parse(copy, size, others[t], &blob, &why) == -EINVAL,
		      "a field record is refused outside the EPON table");
		e_to_delay(rec_of(copy, 0));
		reseal(copy, size);
		CHECK(odi_replay_blob_parse(copy, size, others[t], &blob, &why) == -EINVAL,
		      "a delay record is refused outside the EPON table");
		free(copy);
	}
}

static unsigned int delays;
static uint32_t delay_us;

static void delay_hook(uint32_t usecs)
{
	delays++;
	delay_us = usecs;
}

/* The engine, on a table of two records made from the shipped one. */
static void test_engine(void)
{
	uint8_t data[ODI_REPLAY_BLOB_HEADER_SIZE + 2 * ODI_REPLAY_BLOB_RECORD_SIZE];
	struct odi_replay_blob blob;
	const char *why = "";
	uint8_t *r0 = data + ODI_REPLAY_BLOB_HEADER_SIZE, *r1 = r0 + ODI_REPLAY_BLOB_RECORD_SIZE;
	struct odi_replay_opts opts = { .rmw = 0, .verb = ODI_EPON_INIT_MAC, .delay = delay_hook };
	uint32_t off = 0x00036000U;

	memcpy(data, shipped, ODI_REPLAY_BLOB_HEADER_SIZE);
	put_be32(data + 12, 2);
	memset(r0, 0, 2 * ODI_REPLAY_BLOB_RECORD_SIZE);
	r0[REC_KIND] = ODI_REPLAY_FIELD;
	r0[REC_PHASE] = ODI_EPON_INIT_MAC;
	put_be16(r0 + REC_N_WORDS, 1);
	put_be32(r0 + REC_OFFSET, off);
	put_be32(r0 + REC_VALUE, 0x00000a00);
	put_be32(r0 + REC_WORDS, 0x00000f00);
	r1[REC_KIND] = ODI_REPLAY_DELAY;
	r1[REC_PHASE] = ODI_EPON_INIT_MAC;
	put_be32(r1 + REC_VALUE, 1234);
	reseal(data, sizeof(data));
	CHECK(odi_replay_blob_parse(data, sizeof(data), ODI_REPLAY_TABLE_EPON_INIT, &blob, &why) == 0,
	      "a table of a field and a wait parses");

	odi_mock_reset();
	odi_mock.regs[odi_mock_slot(off)] = 0xffff55ffU;
	delays = 0;
	mutex_lock(&odi_switch_lock);
	CHECK(odi_replay_run(&blob, &opts) == 2, "both records are applied");
	mutex_unlock(&odi_switch_lock);
	CHECK(odi_mock.regs[odi_mock_slot(off)] == 0xffff5affU, "the field took its bits, the rest stayed");
	CHECK(odi_mock.log_n == 1 && odi_mock.log[0].kind == 'W' && odi_mock.log[0].addr == off,
	      "one write, and the wait wrote nothing");
	CHECK(delays == 1 && delay_us == 1234, "the wait reached its hook with its time");

	/* Another phase: nothing. */
	odi_mock_reset();
	delays = 0;
	opts.verb = ODI_EPON_INIT_DP;
	mutex_lock(&odi_switch_lock);
	CHECK(odi_replay_run(&blob, &opts) == 0, "a phase with no record applies none");
	mutex_unlock(&odi_switch_lock);
	CHECK(odi_mock.log_n == 0 && delays == 0, "and does nothing");

	/* No hook: the wait is passed over, the field still written. */
	odi_mock_reset();
	opts.verb = ODI_EPON_INIT_MAC;
	opts.delay = NULL;
	mutex_lock(&odi_switch_lock);
	(void)odi_replay_run(&blob, &opts);
	mutex_unlock(&odi_switch_lock);
	CHECK(odi_mock.regs[odi_mock_slot(off)] == 0x00000a00U, "without a delay hook the field is still written");
}

int main(void)
{
	struct odi_replay_fw fw;

	if (odi_replay_fw_load(ODI_REPLAY_TABLE_EPON_INIT, &fw)) {
		fprintf(stderr, "odi_epon_blob_test: epon_init.bin did not load\n");
		return 1;
	}
	shipped_count = fw.blob.count;
	shipped_size = ODI_REPLAY_BLOB_HEADER_SIZE + (size_t)shipped_count * ODI_REPLAY_BLOB_RECORD_SIZE;
	shipped = malloc(shipped_size);
	if (!shipped)
		return 1;
	memcpy(shipped, fw.blob.records - ODI_REPLAY_BLOB_HEADER_SIZE, shipped_size);
	odi_replay_fw_release(&fw);

	test_rules();
	test_other_tables();
	test_engine();
	free(shipped);
	if (failures) {
		fprintf(stderr, "odi_epon_blob_test: %d FAILED\n", failures);
		return 1;
	}
	printf("odi_epon_blob_test: ok\n");
	return 0;
}

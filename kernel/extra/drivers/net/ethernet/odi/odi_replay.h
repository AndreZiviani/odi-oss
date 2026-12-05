/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_replay.h -- the register replay engine: one record type and one loop
 * for every captured write sequence this driver set replays.
 *
 *   sequence    source                   REG record          also
 *   board init  odi_board_data.c         write               SOC
 *   sdkinit     sdkinit.bin, one verb    read, then write    SOC, TABLE, CALL
 *   modload     modload.bin              read, then write    TABLE, CALL
 *   gpon init   gpon_init.bin            write, value hook   TABLE
 *   epon init   epon_init.bin, a phase   FIELD only          SOC, TABLE, CALL,
 *                                                            DELAY
 *
 * The board table is compiled in because it runs at device_initcall,
 * before the rootfs exists; the other four are firmware files
 * (odi_replay_blob.h). The read before a REG write is the full-mask
 * read-modify-write of the capture, kept as a real read: without it the
 * bus traffic differs, and a clear-on-read register would see one read
 * fewer.
 *
 * The EPON init table is not a capture: its register records are the
 * field writes of the stock EPON bring-up (odi_epon_init.h), so each is a
 * FIELD record, a read-modify-write of the bits its mask names and of no
 * other, and it carries the waits that bring-up makes as DELAY records.
 *
 * Pure C, built on the host by the unity tests like the switch-core
 * leaves. No allocation, no sleeping and no logging per record: odi_gpon.c
 * runs a replay under its spinlock with interrupts off. A DELAY record
 * waits only through opts->delay, which only the EPON init sets, from
 * process context.
 */
#ifndef ODI_REPLAY_H
#define ODI_REPLAY_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

enum odi_replay_kind {
	ODI_REPLAY_REG = 0,	/* switch-core register: offset, value */
	ODI_REPLAY_TABLE = 1,	/* switch-core table row: table, offset (the row), words */
	ODI_REPLAY_SOC = 2,	/* SoC-window register: offset (its KSEG1 address), value */
	ODI_REPLAY_CALL = 3,	/* table fill: table (the fill id), offset (first row),
				 * value (row count), words (fill arguments)
				 */
	ODI_REPLAY_FIELD = 4,	/* switch-core register field: offset, value (the bits
				 * to write, within the mask), words[0] (the mask)
				 */
	ODI_REPLAY_DELAY = 5,	/* a wait: value (microseconds) */
};

/* The widest row any capture writes (ACL_PATTERN, odi_sw_table_desc[]). */
#define ODI_REPLAY_MAX_WORDS	5U

struct odi_replay_event {
	uint8_t kind;		/* enum odi_replay_kind */
	uint8_t verb;		/* sdkinit: the verb id (odi_switch_sdkinit.h); epon
				 * init: the phase (odi_epon_init.h); else 0
				 */
	uint8_t sn_word;	/* gpon init REG: serial-number word 1..4 to write
				 * instead of value; else 0
				 */
	uint16_t table;		/* TABLE: enum odi_sw_table id; CALL: the fill id */
	uint16_t n_words;	/* TABLE, CALL: words used */
	uint32_t offset;
	uint32_t value;		/* REG, SOC; CALL: the row count */
	uint32_t words[ODI_REPLAY_MAX_WORDS];	/* TABLE, CALL: zero past n_words */
};

#define ODI_REPLAY_ALL_VERBS	(-1)

struct odi_replay_opts {
	int rmw;	/* REG: read the register before writing it */
	int verb;	/* replay only the records of this sdkinit verb or
			 * EPON init phase, or ODI_REPLAY_ALL_VERBS
			 */
	/* REG: the value to write, when set; ctx is passed through. */
	uint32_t (*value)(const struct odi_replay_event *e, const void *ctx);
	/* CALL: generates the fill the record names. Only the sdkinit and
	 * modload replays set it, and only their blobs may hold a CALL
	 * record (odi_replay_blob_parse()); a CALL record with no hook
	 * writes nothing.
	 */
	void (*call)(const struct odi_replay_event *e, const void *ctx);
	/* DELAY: waits usecs microseconds. Only the EPON init sets it; a
	 * DELAY record with no hook waits for nothing.
	 */
	void (*delay)(uint32_t usecs);
	const void *ctx;
};

struct odi_replay_blob;	/* odi_replay_blob.h */

/* Replays the records of blob in order, as opts says, and returns how
 * many it applied, a CALL record counting once. A REG record goes
 * through odi_reg_write(), a FIELD record through odi_reg_read() and
 * odi_reg_write(), a TABLE record through odi_switch_table_write(), a SOC
 * record through odi_replay_soc_write(), a CALL record through opts->call,
 * a DELAY record through opts->delay.
 */
unsigned int odi_replay_run(const struct odi_replay_blob *blob,
			    const struct odi_replay_opts *opts);

/* A SOC record: addr is the KSEG1 address the table carries, written
 * through odi_soc_write() and its allowlist (odi_soc.c). A refused one is
 * logged and returns -EPERM.
 */
int odi_replay_soc_write(uint32_t addr, uint32_t val);

#endif /* ODI_REPLAY_H */

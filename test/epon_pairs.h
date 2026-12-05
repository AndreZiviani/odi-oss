/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The request and answer tables of test/epon_pairs.c: the answers the
 * stock firmware of this stick holds for TK (OUI 00:0D:B6) and KT (OUI
 * AA:AA:AA) OAM, and the ones the ONT of a KT line was seen to give. For
 * test/epon_tk_test.c and test/epon_kt_test.c; nothing of it is in the
 * image.
 */
#ifndef ODI_TEST_EPON_PAIRS_H
#define ODI_TEST_EPON_PAIRS_H

#include <stdint.h>

/* The bytes of an answer that are not the same for every ONU. */
enum pair_patch {
	PAIR_PLAIN = 0,
	/* The information answer: bytes 74..79 are a MAC address, bytes
	 * 1..2 a firmware number and bytes 10..73 a name. */
	PAIR_MAC,
	/* Bytes 2..5 of the answer are bytes 2..5 of the request. */
	PAIR_ECHO,
	/* Bytes 5..14 of the answer are the five diagnostic values of a
	 * transceiver. */
	PAIR_OPTICS,
};

/* One entry: the bytes a request starts with and the answer, both as hex
 * text ("01 a7 00 18"), which is how the table is read and reviewed. */
struct pair {
	const char *req;
	const char *rsp;
	uint8_t patch;
};

struct pair_table {
	const char *name;               /* "tk", "kt" */
	uint8_t oui[3];
	const struct pair *entry;
	unsigned n;
	unsigned stock;                 /* the first of them: the stock firmware's */
};

extern const struct pair_table pairs_tk;
extern const struct pair_table pairs_kt;

/* The number of bytes of a hex text; and the bytes themselves into out
 * (max of them). */
unsigned pair_hex_len(const char *hex);
unsigned pair_hex_bytes(const char *hex, uint8_t *out, unsigned max);

#endif

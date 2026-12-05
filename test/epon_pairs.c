/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Requests and their answers, as two tables: what the code that answers TK
 * and KT OAM (src/epon/oui/tk.c, kt.c) is held against by
 * test/epon_tk_test.c and test/epon_kt_test.c. They were once what
 * answered, entry by entry; now that code answers every one of them by
 * itself, and they are here to say what it has to answer.
 *
 * Each table starts with what the stock firmware of this stick holds for
 * it, byte for byte and in table order: 60 entries for TK, 2 for KT, in a
 * part of its OAM daemon that it never runs. Behind those are entries that
 * firmware does not have, taken from a trace of the ONT of a KT line
 * talking to its OLT; they are marked where they start. The test pins
 * every byte of both parts by a checksum, so an edit here is a decision
 * and shows as one.
 *
 * A request is what follows the OUI in an Organization Specific OAMPDU: an
 * opcode (00 information, 01 get, 03 set, 06 a multicast request; 02, 04
 * and 07 are the answers to the last three), then for a get or a set
 * descriptors of a branch byte and a two-byte leaf, where branch 06 names
 * the object the ones after it are about (leaf 0003 with a two-byte port
 * number 1 to 4, leaf 0082 or 0083 another kind of object), branch 07 is an
 * attribute and branch 09 an action. An answer repeats the descriptors, an
 * attribute with its width and value, or with the one byte 80 for "done".
 * The entries are kept as they are, not interpreted.
 *
 * One entry is not as the stock firmware has it. Its first entry answers
 * the information message (opcode 00) with this ONU's own: firmware and
 * product numbers, a 64-byte name, a MAC address, the numbers of links,
 * ports and queues, the chip. But the request it is filed under there is
 * sixteen zero bytes, a buffer no code of that firmware ever fills, and no
 * OLT sends an information message that starts with sixteen zeros. Here it
 * is filed under the opcode alone.
 */
#include "epon_pairs.h"

static const struct pair tk_entries[] = {
	{ /* 0 */
		"00",
		"00 67 16 00 13 25 80 32 80 32 34 47 45 4f 4e 55 00 00 00 00 "
		"00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 "
		"00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 "
		"00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 13 25 11 22 33 "
		"01 05 08 08 00 08 08 00 00 00 00 00 02 03 d8 04 00 00 80 32",
		PAIR_MAC },
	{ /* 1 */
		"06",
		"07 01 7f ff 00 01",
		PAIR_ECHO },
	{ /* 2 */
		"03 09 00 a6 02 03 0a 00",
		"04 09 00 a6 80 00",
		PAIR_PLAIN },
	{ /* 3 */
		"03 09 00 97 80 00",
		"04 09 00 97 0e 02 02 04 10 00 10 00 10 00 10 00 00 01 00",
		PAIR_PLAIN },
	{ /* 4 */
		"03 09 00 96 0e 02 02 04 10 01 10 01 10 01 10 01 00 01 00",
		"04 09 00 96 80 00",
		PAIR_PLAIN },
	{ /* 5 */
		"03 09 00 a2 80 00",
		"04 09 00 a2 80 00",
		PAIR_PLAIN },
	{ /* 6 */
		"03 07 00 a8 04",
		"04 07 00 a8 80 00",
		PAIR_PLAIN },
	{ /* 7 */
		"03 06 00 03 02 00 10 07 00 b8 10 1f 00 01 00 00 0f 42 40 40 "
		"00 00 04 08 04 02 01 00",
		"04 06 00 03 02 00 10 07 00 b8 80 00",
		PAIR_PLAIN },
	{ /* 8 */
		"01 06 00 03 02 00 01 07 00 82 07 00 83 07 00 d0 07 00 d1 00",
		"02 06 00 03 02 00 01 07 00 82 02 00 00 07 00 83 02 7f bc 07 "
		"00 d0 01 01 07 00 d1 02 00",
		PAIR_PLAIN },
	{ /* 9 */
		"03 06 00 03 02 00 01 07 00 82 02 00 08 07 00 83 02 7f bc 07 "
		"00 d0 01 01 07 00 d1 02 00",
		"04 06 00 03 02 00 01 07 00 82 80 07 00 83 80 07 00 d0 80 07 "
		"00 d1 80 00",
		PAIR_PLAIN },
	{ /* 10 */
		"01 06 00 03 02 00 02 07 00 82 07 00 83 07 00 d0 07 00 d1 00",
		"02 06 00 03 02 00 02 07 00 82 02 00 00 07 00 83 02 7f bc 07 "
		"00 d0 01 01 07 00 d1 02 00",
		PAIR_PLAIN },
	{ /* 11 */
		"03 06 00 03 02 00 02 07 00 82 02 00 08 07 00 83 02 7f bc 07 "
		"00 d0 01 01 07 00 d1 02 00",
		"04 06 00 03 02 00 02 07 00 82 80 07 00 83 80 07 00 d0 80 07 "
		"00 d1 80 00",
		PAIR_PLAIN },
	{ /* 12 */
		"01 06 00 03 02 00 03 07 00 82 07 00 83 07 00 d0 07 00 d1 00",
		"02 06 00 03 02 00 03 07 00 82 02 00 00 07 00 83 02 7f bc 07 "
		"00 d0 01 01 07 00 d1 02 00",
		PAIR_PLAIN },
	{ /* 13 */
		"03 06 00 03 02 00 03 07 00 82 02 00 08 07 00 83 02 7f bc 07 "
		"00 d0 01 01 07 00 d1 02 00",
		"04 06 00 03 02 00 03 07 00 82 80 07 00 83 80 07 00 d0 80 07 "
		"00 d1 80 00",
		PAIR_PLAIN },
	{ /* 14 */
		"01 06 00 03 02 00 04 07 00 82 07 00 83 07 00 d0 07 00 d1 00",
		"02 06 00 03 02 00 04 07 00 82 02 00 00 07 00 83 02 7f bc 07 "
		"00 d0 01 01 07 00 d1 02 00",
		PAIR_PLAIN },
	{ /* 15 */
		"03 06 00 03 02 00 04 07 00 82 02 00 08 07 00 83 02 7f bc 07 "
		"00 d0 01 01 07 00 d1 02 00",
		"04 06 00 03 02 00 04 07 00 82 80 07 00 83 80 07 00 d0 80 07 "
		"00 d1 80 00",
		PAIR_PLAIN },
	{ /* 16 */
		"01 06 00 03 02 00 01 07 00 20 07 00 5d 07 00 5a 07 00 4f 07 "
		"00 a3 07 00 1a 07 00 47 00",
		"02 06 00 03 02 00 01 07 00 20 01 24 07 00 5d 02 00 00 07 00 "
		"5a 01 02 07 00 4f 01 02 07 00 a3 01 00 07 00 1a 01 01 07 00 "
		"47 01 01",
		PAIR_PLAIN },
	{ /* 17 */
		"01 06 00 03 02 00 02 07 00 20 07 00 5d 07 00 5a 07 00 4f 07 "
		"00 a3 07 00 1a 07 00 47 00",
		"02 06 00 03 02 00 02 07 00 20 01 24 07 00 5d 02 00 00 07 00 "
		"5a 01 02 07 00 4f 01 02 07 00 a3 01 00 07 00 1a 01 01 07 00 "
		"47 01 01",
		PAIR_PLAIN },
	{ /* 18 */
		"01 06 00 03 02 00 03 07 00 20 07 00 5d 07 00 5a 07 00 4f 07 "
		"00 a3 07 00 1a 07 00 47 00",
		"02 06 00 03 02 00 03 07 00 20 01 24 07 00 5d 02 00 00 07 00 "
		"5a 01 02 07 00 4f 01 02 07 00 a3 01 00 07 00 1a 01 01 07 00 "
		"47 01 01",
		PAIR_PLAIN },
	{ /* 19 */
		"01 06 00 03 02 00 04 07 00 20 07 00 5d 07 00 5a 07 00 4f 07 "
		"00 a3 07 00 1a 07 00 47 00",
		"02 06 00 03 02 00 04 07 00 20 01 24 07 00 5d 02 00 00 07 00 "
		"5a 01 02 07 00 4f 01 02 07 00 a3 01 00 07 00 1a 01 01 07 00 "
		"47 01 01",
		PAIR_PLAIN },
	{ /* 20 */
		"01 06 00 82 02 00 00 07 00 13 07 00 c3 07 00 0f 07 00 10 07 "
		"00 11 06 00 83 02 ff ff 07 00 23 07 00 24 00",
		"02 06 00 82 02 00 00 07 00 13 08 00 00 00 00 00 00 00 00 07 "
		"00 c3 01 03 07 00 0f 08 00 00 00 00 00 00 00 00 07 00 10 08 "
		"00 00 00 00 00 00 00 00 07 00 11 08 00 00 00 00 00 00 00 00 "
		"06 00 83 80 ff 07 ff 80",
		PAIR_PLAIN },
	{ /* 21 */
		"03 06 00 82 02 00 00 07 00 13 02 80 00 07 00 c3 01 03 07 00 "
		"0f 02 ea 60 07 00 10 02 00 c8 07 00 11 02 05 dc 00",
		"04 06 00 82 02 00 00 07 00 13 80 07 00 c3 80 07 00 0f 80 07 "
		"00 10 80 07 00 11 80 00",
		PAIR_PLAIN },
	{ /* 22 */
		"01 06 00 03 02 00 01 07 00 bc 07 00 bd 00",
		"02 06 00 03 02 00 01 07 00 bc 06 00 00 00 00 00 01 07 00 bd "
		"02 00",
		PAIR_PLAIN },
	{ /* 23 */
		"03 06 00 03 02 00 01 07 00 bc 06 00 00 03 03 00 01 07 00 bd "
		"09 00 01 00 01 00 01 00 02 00",
		"04 06 00 03 02 00 01 07 00 bc 80 07 00 bd 80 00",
		PAIR_PLAIN },
	{ /* 24 */
		"01 06 00 03 02 00 02 07 00 bc 07 00 bd 00",
		"02 06 00 03 02 00 02 07 00 bc 06 00 00 00 00 00 01 07 00 bd "
		"02 00",
		PAIR_PLAIN },
	{ /* 25 */
		"03 06 00 03 02 00 02 07 00 bc 06 00 00 03 03 00 01 07 00 bd "
		"09 00 01 00 01 00 01 00 02 00",
		"04 06 00 03 02 00 02 07 00 bc 80 07 00 bd 80 00",
		PAIR_PLAIN },
	{ /* 26 */
		"01 06 00 03 02 00 03 07 00 bc 07 00 bd 00",
		"02 06 00 03 02 00 03 07 00 bc 06 00 00 00 00 00 01 07 00 bd "
		"02 00",
		PAIR_PLAIN },
	{ /* 27 */
		"03 06 00 03 02 00 03 07 00 bc 06 00 00 03 03 00 01 07 00 bd "
		"09 00 01 00 01 00 01 00 02 00",
		"04 06 00 03 02 00 03 07 00 bc 80 07 00 bd 80 00",
		PAIR_PLAIN },
	{ /* 28 */
		"01 06 00 03 02 00 04 07 00 bc 07 00 bd 00",
		"02 06 00 03 02 00 04 07 00 bc 06 00 00 00 00 00 01 07 00 bd "
		"02 00",
		PAIR_PLAIN },
	{ /* 29 */
		"03 06 00 03 02 00 04 07 00 bc 06 00 00 03 03 00 01 07 00 bd "
		"09 00 01 00 01 00 01 00 02 00",
		"04 06 00 03 02 00 04 07 00 bc 80 07 00 bd 80 00",
		PAIR_PLAIN },
	{ /* 30 */
		"01 06 00 03 02 00 00 07 00 bc 07 00 bd 00",
		"02 06 00 03 02 00 00 07 00 bc 06 00 00 00 00 00 01 07 00 bd "
		"02 00",
		PAIR_PLAIN },
	{ /* 31 */
		"03 06 00 03 02 00 00 07 00 bc 06 00 00 03 03 00 01 07 00 bd "
		"09 00 01 00 01 00 01 00 02 00",
		"04 06 00 03 02 00 00 07 00 bc 80 07 00 bd 80 00",
		PAIR_PLAIN },
	{ /* 32 */
		"01 06 00 03 02 00 01 07 00 b8 00",
		"02 06 00 03 02 00 01 07 00 b8 0d 00 00 01 00 00 00 00 00 00 "
		"00 01 00 00 07 00 b8 80 00",
		PAIR_PLAIN },
	{ /* 33 */
		"03 06 00 03 02 00 01 07 00 b8 10 1f 00 01 00 00 00 00 00 00 "
		"00 01 04 08 04 02 01 00",
		"04 06 00 03 02 00 01 07 00 b8 80 00",
		PAIR_PLAIN },
	{ /* 34 */
		"01 06 00 03 02 00 02 07 00 b8 00",
		"02 06 00 03 02 00 02 07 00 b8 0d 00 00 01 00 00 00 00 00 00 "
		"00 01 00 00 07 00 b8 80 00",
		PAIR_PLAIN },
	{ /* 35 */
		"03 06 00 03 02 00 02 07 00 b8 10 1f 00 01 00 00 00 00 00 00 "
		"00 01 04 08 04 02 01 00",
		"04 06 00 03 02 00 02 07 00 b8 80 00",
		PAIR_PLAIN },
	{ /* 36 */
		"01 06 00 03 02 00 03 07 00 b8 00",
		"02 06 00 03 02 00 03 07 00 b8 0d 00 00 01 00 00 00 00 00 00 "
		"00 01 00 00 07 00 b8 80 00",
		PAIR_PLAIN },
	{ /* 37 */
		"03 06 00 03 02 00 03 07 00 b8 10 1f 00 01 00 00 00 00 00 00 "
		"00 01 04 08 04 02 01 00",
		"04 06 00 03 02 00 03 07 00 b8 80 00",
		PAIR_PLAIN },
	{ /* 38 */
		"01 06 00 03 02 00 04 07 00 b8 00",
		"02 06 00 03 02 00 04 07 00 b8 0d 00 00 01 00 00 00 00 00 00 "
		"00 01 00 00 07 00 b8 80 00",
		PAIR_PLAIN },
	{ /* 39 */
		"03 06 00 03 02 00 04 07 00 b8 10 1f 00 01 00 00 00 00 00 00 "
		"00 01 04 08 04 02 01 00",
		"04 06 00 03 02 00 04 07 00 b8 80 00",
		PAIR_PLAIN },
	{ /* 40 */
		"01 06 00 03 02 00 01 07 00 b9 00",
		"02 06 00 03 02 00 01 07 00 b9 07 00 01 00 00 00 00 00 07 00 "
		"b9 80 00",
		PAIR_PLAIN },
	{ /* 41 */
		"03 06 00 03 02 00 01 07 00 b9 07 00 01 1f 00",
		"04 06 00 03 02 00 01 07 00 b9 80 00",
		PAIR_PLAIN },
	{ /* 42 */
		"01 06 00 03 02 00 02 07 00 b9 00",
		"02 06 00 03 02 00 02 07 00 b9 07 00 01 00 00 00 00 00 07 00 "
		"b9 80 00",
		PAIR_PLAIN },
	{ /* 43 */
		"03 06 00 03 02 00 02 07 00 b9 07 00 01 1f 00",
		"04 06 00 03 02 00 02 07 00 b9 80 00",
		PAIR_PLAIN },
	{ /* 44 */
		"01 06 00 03 02 00 03 07 00 b9 00",
		"02 06 00 03 02 00 03 07 00 b9 07 00 01 00 00 00 00 00 07 00 "
		"b9 80 00",
		PAIR_PLAIN },
	{ /* 45 */
		"03 06 00 03 02 00 03 07 00 b9 07 00 01 1f 00",
		"04 06 00 03 02 00 03 07 00 b9 80 00",
		PAIR_PLAIN },
	{ /* 46 */
		"01 06 00 03 02 00 04 07 00 b9 00",
		"02 06 00 03 02 00 04 07 00 b9 07 00 01 00 00 00 00 00 07 00 "
		"b9 80 00",
		PAIR_PLAIN },
	{ /* 47 */
		"03 06 00 03 02 00 04 07 00 b9 07 00 01 1f 00",
		"04 06 00 03 02 00 04 07 00 b9 80 00",
		PAIR_PLAIN },
	{ /* 48 */
		"01 06 00 03 02 00 01 07 00 bb 00",
		"02 06 00 03 02 00 01 07 00 bb 15 00 00 01 00 08 00 00 01 00 "
		"02 01 03 01 04 02 05 02 06 03 07 03 00",
		PAIR_PLAIN },
	{ /* 49 */
		"03 06 00 03 02 00 01 07 00 bb 15 00 00 01 00 08 00 00 01 00 "
		"02 01 03 01 04 02 05 02 06 03 07 03 00",
		"04 06 00 03 02 00 01 07 00 bb 80 00",
		PAIR_PLAIN },
	{ /* 50 */
		"01 06 00 03 02 00 02 07 00 bb 00",
		"02 06 00 03 02 00 02 07 00 bb 15 00 00 01 00 08 00 00 01 00 "
		"02 01 03 01 04 02 05 02 06 03 07 03 00",
		PAIR_PLAIN },
	{ /* 51 */
		"03 06 00 03 02 00 02 07 00 bb 15 00 00 01 00 08 00 00 01 00 "
		"02 01 03 01 04 02 05 02 06 03 07 03 00",
		"04 06 00 03 02 00 02 07 00 bb 80 00",
		PAIR_PLAIN },
	{ /* 52 */
		"01 06 00 03 02 00 03 07 00 bb 00",
		"02 06 00 03 02 00 03 07 00 bb 15 00 00 01 00 08 00 00 01 00 "
		"02 01 03 01 04 02 05 02 06 03 07 03 00",
		PAIR_PLAIN },
	{ /* 53 */
		"03 06 00 03 02 00 03 07 00 bb 15 00 00 01 00 08 00 00 01 00 "
		"02 01 03 01 04 02 05 02 06 03 07 03 00",
		"04 06 00 03 02 00 03 07 00 bb 80 00",
		PAIR_PLAIN },
	{ /* 54 */
		"01 06 00 03 02 00 04 07 00 bb 00",
		"02 06 00 03 02 00 04 07 00 bb 15 00 00 01 00 08 00 00 01 00 "
		"02 01 03 01 04 02 05 02 06 03 07 03 00",
		PAIR_PLAIN },
	{ /* 55 */
		"03 06 00 03 02 00 04 07 00 bb 15 00 00 01 00 08 00 00 01 00 "
		"02 01 03 01 04 02 05 02 06 03 07 03 00",
		"04 06 00 03 02 00 04 07 00 bb 80 00",
		PAIR_PLAIN },
	{ /* 56 */
		"01 06 00 03 02 00 01 07 00 ba 00",
		"02 06 00 03 02 00 01 07 00 ba 13 00 01 00 00 00 01 01 02 02 "
		"03 03 04 04 05 05 06 06 07 07 00",
		PAIR_PLAIN },
	{ /* 57 */
		"01 06 00 03 02 00 02 07 00 ba 00",
		"02 06 00 03 02 00 02 07 00 ba 13 00 01 00 00 00 01 01 02 02 "
		"03 03 04 04 05 05 06 06 07 07 00",
		PAIR_PLAIN },
	{ /* 58 */
		"01 06 00 03 02 00 03 07 00 ba 00",
		"02 06 00 03 02 00 03 07 00 ba 13 00 01 00 00 00 01 01 02 02 "
		"03 03 04 04 05 05 06 06 07 07 00",
		PAIR_PLAIN },
	{ /* 59 */
		"01 06 00 03 02 00 04 07 00 ba 00",
		"02 06 00 03 02 00 04 07 00 ba 13 00 01 00 00 00 01 01 02 02 "
		"03 03 04 04 05 05 06 06 07 07 00",
		PAIR_PLAIN },

	/* ---- From here on: not the stock firmware's. What the OLT of a KT
	 * line sent to the ONT of that line that no entry above starts, and
	 * what that ONT answered, as a trace of the ONT shows both. The
	 * trace keeps the first 27 bytes behind the OUI of a frame; an entry
	 * says where its bytes go beyond that.
	 *
	 * Three of them (62 to 64) are entries 3 to 5 as this OLT sends them:
	 * behind an object (06 0001, four zero bytes) the stock table does not
	 * have. A set is filed under its opcode and leaf, whatever the value,
	 * where the answer seen is the same "done" for two values.
	 */
	{ /* 60 */
		"03 07 00 d7",
		"04 07 00 d7 80",
		PAIR_PLAIN },
	{ /* 61 */
		"03 07 00 e3",
		"04 07 00 e3 80",
		PAIR_PLAIN },
	{ /* 62 */
		"03 06 00 01 04 00 00 00 00 09 00 97 80",
		"04 06 00 01 04 00 00 00 00 09 00 97 0e 02 02 04 10 00 10 00 "
		"10 00 10 00 00 01 00",
		PAIR_PLAIN },
	{ /* 63 */
		"03 06 00 01 04 00 00 00 00 09 00 96",
		"04 06 00 01 04 00 00 00 00 09 00 96 80",
		PAIR_PLAIN },
	{ /* 64 */
		"03 06 00 01 04 00 00 00 00 09 00 a2",
		"04 06 00 01 04 00 00 00 00 09 00 a2 80",
		PAIR_PLAIN },
	{ /* 65: the get of what entry 7 sets. The answer is 28 bytes on the
	   * line and the trace has 27: the last one is the "done" that ends
	   * entries 32, 34, 36 and 38, the same answer for the four ports. */
		"01 06 00 03 02 00 10 07 00 b8 00",
		"02 06 00 03 02 00 10 07 00 b8 0d 00 00 01 00 00 00 00 00 00 "
		"00 01 00 00 07 00 b8 80",
		PAIR_PLAIN },
	{ /* 66 */
		"03 06 00 03 02 00 01 09 00 0c 01 02 07 00 a3 01 00 07 00 53 "
		"80 00",
		"04 06 00 03 02 00 01 09 00 0c 80 07 00 a3 80 07 00 53 80 04 "
		"00 00 80",
		PAIR_PLAIN },
	{ /* 67 */
		"03 06 00 03 02 00 02 09 00 0c 01 02 07 00 a3 01 00 07 00 53 "
		"80 00",
		"04 06 00 03 02 00 02 09 00 0c 80 07 00 a3 80 07 00 53 80 04 "
		"00 00 80",
		PAIR_PLAIN },
	{ /* 68 */
		"03 06 00 03 02 00 03 09 00 0c 01 02 07 00 a3 01 00 07 00 53 "
		"80 00",
		"04 06 00 03 02 00 03 09 00 0c 80 07 00 a3 80 07 00 53 80 04 "
		"00 00 80",
		PAIR_PLAIN },
	{ /* 69 */
		"03 06 00 03 02 00 04 09 00 0c 01 02 07 00 a3 01 00 07 00 53 "
		"80 00",
		"04 06 00 03 02 00 04 09 00 0c 80 07 00 a3 80 07 00 53 80 04 "
		"00 00 80",
		PAIR_PLAIN },
};

static const struct pair kt_entries[] = {
	{ /* 0 */
		"01 a7 00 18 00",
		"02 a7 00 18 01 01 00",
		PAIR_PLAIN },
	{ /* 1 */
		"03 a7 00 18 01 00",
		"04 a7 00 18 80 00",
		PAIR_PLAIN },

	/* ---- From here on: from the same trace of a KT line as the TK
	 * entries from 60 on. A KT request is an opcode (01 get, 03 set), the
	 * branch a7 and a two-byte leaf; a set is filed under those four
	 * bytes, since every set seen is answered "done" whatever it carries
	 * (one carries a MAC address, one the time of day, and neither is in
	 * this table).
	 */
	{ /* 2 */
		"01 a7 00 02",
		"02 a7 00 02 02 01 05",
		PAIR_PLAIN },
	{ /* 3 */
		"03 a7 00 02",
		"04 a7 00 02 80",
		PAIR_PLAIN },
	{ /* 4 */
		"01 a7 00 15",
		"02 a7 00 15 01 00",
		PAIR_PLAIN },
	{ /* 5 */
		"01 a7 00 16",
		"02 a7 00 16 01 01",
		PAIR_PLAIN },
	{ /* 6 */
		"03 a7 00 21",
		"04 a7 00 21 80",
		PAIR_PLAIN },
	{ /* 7 */
		"03 a7 00 26",
		"04 a7 00 26 80",
		PAIR_PLAIN },
	{ /* 8 */
		"03 a7 00 1c",
		"04 a7 00 1c 80",
		PAIR_PLAIN },
	{ /* 9: ten bytes that read as the five diagnostic values of a
	   * transceiver in the units of its own diagnostics page (in the
	   * trace: 40.5 degrees, 3.30 V, 9 mA, 1.6 mW out, 3 uW in). Sent
	   * with this stick's own; zero when they cannot be read. */
		"01 a7 00 1b",
		"02 a7 00 1b 0a 00 00 00 00 00 00 00 00 00 00",
		PAIR_OPTICS },
	{ /* 10 */
		"01 a7 00 2b",
		"02 a7 00 2b 0e ff ff 00 00 00 00 00 00 00 00 00 00 00 00",
		PAIR_PLAIN },
	{ /* 11 */
		"01 a7 00 2c",
		"02 a7 00 2c 06 00 00 00 00 00 00",
		PAIR_PLAIN },
	{ /* 12 */
		"03 a7 00 1a",
		"04 a7 00 1a 80",
		PAIR_PLAIN },
	{ /* 13 */
		"01 a7 00 25",
		"02 a7 00 25 01 01",
		PAIR_PLAIN },
	{ /* 14: seven bytes a port, the port and three numbers, for the
	   * four ports. The answer is 45 bytes on the line and the trace has
	   * 27: the first two ports and the start of the third. The rest is
	   * the same seven bytes for ports 3 and 4, which is a guess that the
	   * length agrees with. */
		"01 a7 00 24 01 ff",
		"02 a7 00 24 07 01 03 cc 00 b6 00 b6 a7 00 24 07 02 03 cc 00 "
		"b6 00 b6 a7 00 24 07 03 03 cc 00 b6 00 b6 a7 00 24 07 04 03 "
		"cc 00 b6 00 b6",
		PAIR_PLAIN },
	{ /* 15 */
		"03 a7 00 24",
		"04 a7 00 24 80",
		PAIR_PLAIN },
};

const struct pair_table pairs_tk = {
	.name = "tk",
	.oui = { 0x00, 0x0d, 0xb6 },
	.entry = tk_entries,
	.n = sizeof tk_entries / sizeof tk_entries[0],
	.stock = 60,
};

const struct pair_table pairs_kt = {
	.name = "kt",
	.oui = { 0xaa, 0xaa, 0xaa },
	.entry = kt_entries,
	.n = sizeof kt_entries / sizeof kt_entries[0],
	.stock = 2,
};

/* ---- the hex text of an entry -------------------------------------------- */

static int hex_digit(char ch)
{
	if (ch >= '0' && ch <= '9')
		return ch - '0';
	if (ch >= 'a' && ch <= 'f')
		return ch - 'a' + 10;
	return -1;
}

/* The next byte of a hex text, *p moved past it; -1 at its end. */
static int hex_next(const char **p)
{
	const char *s = *p;
	int hi, lo;

	while (*s == ' ')
		s++;
	if (!*s)
		return -1;
	hi = hex_digit(s[0]);
	lo = hi < 0 ? -1 : hex_digit(s[1]);
	if (lo < 0)
		return -1;
	*p = s + 2;
	return (hi << 4) | lo;
}

unsigned pair_hex_len(const char *hex)
{
	unsigned n = 0;

	while (hex_next(&hex) >= 0)
		n++;
	return n;
}

unsigned pair_hex_bytes(const char *hex, uint8_t *out, unsigned max)
{
	unsigned n = 0;
	int b;

	while (n < max && (b = hex_next(&hex)) >= 0)
		out[n++] = (uint8_t)b;
	return n;
}

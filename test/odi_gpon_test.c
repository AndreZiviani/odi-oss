/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_gpon_test.c -- host-side unit test for odi_gpon_ploam.c/odi_gpon_fsm.c,
 * checked against ITU-T G.984.3 clauses 9 and 10 (see docs/REFERENCES.md
 * for the edition and how to fetch a local copy of the standard).
 *
 * Covers: PLOAM wire codec round trips, a full O1-O5 activation scenario
 * asserting the recorded action sequence, TO1 timeout reverting to O2,
 * Deactivate, Disable_Serial_Number to O7 and re-enable, the O6 POPUP
 * state entered by LOS and left by a directed POPUP message or by TO2 to
 * O1, the LOS/LOF row of Table 10-1 in every state and the level-to-event
 * map the driver line sampling feeds (odi_gpon_fsm_line_event()), Request_Key
 * producing the 2 Encryption_Key fragments an AES-128 key needs per
 * clause 9.2.4.5, Key_switching_time scheduling, and the cause and side
 * odi_gpon_fsm_cause() reports for every event the driver logs.
 *
 * The FSM own every side effect goes through struct odi_gpon_fsm_ops; this
 * file own "mock" is a plain action recorder (kind + scalar payload +,
 * for send_us_ploam, the full wire message) rather than a register model --
 * there is no odi_gpon_hw.c leaf layer yet for the FSM to drive, so
 * recording the ops calls in order is the whole test contract for now.
 */
#include <stdio.h>
#include <string.h>
#include "../kernel/extra/drivers/net/ethernet/odi/odi_gpon_hw.h"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_gpon_ploam.h"
#include "../kernel/extra/drivers/net/ethernet/odi/odi_gpon_fsm.h"

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

/* ---- Action recorder: the test own odi_gpon_fsm_ops implementation ---- */

enum action_kind {
	ACT_SET_STATE,
	ACT_SET_ONU_ID,
	ACT_SET_EQD,
	ACT_SET_UPSTREAM_OVERHEAD,
	ACT_SEND_US_PLOAM,
	ACT_NEW_KEY,
	ACT_LOAD_KEY,
	ACT_SWITCH_KEY,
	ACT_LINK_FORCE_UP,
	ACT_FLUSH_US_PLOAM_BUF,
	ACT_SET_PRERANGED,
};

struct action {
	enum action_kind kind;
	uint32_t a;
	uint32_t b;
	struct odi_gpon_ploam ploam;	/* valid for ACT_SEND_US_PLOAM */
	uint8_t key[16];		/* valid for ACT_NEW_KEY and ACT_LOAD_KEY */
};

#define MAX_ACTIONS 256

struct recorder {
	struct action log[MAX_ACTIONS];
	unsigned int n;
};

static void rec_push(struct recorder *r, enum action_kind kind, uint32_t a, uint32_t b,
		      const struct odi_gpon_ploam *ploam, const uint8_t *key)
{
	struct action *act;

	if (r->n >= MAX_ACTIONS) {
		fprintf(stderr, "recorder overflow\n");
		failures++;
		return;
	}
	act = &r->log[r->n++];
	memset(act, 0, sizeof(*act));
	act->kind = kind;
	act->a = a;
	act->b = b;
	if (ploam)
		act->ploam = *ploam;
	if (key)
		memcpy(act->key, key, 16U);
}

static void rec_reset(struct recorder *r)
{
	r->n = 0;
}

static void cb_set_state(void *ctx, enum odi_gpon_state state)
{
	rec_push((struct recorder *)ctx, ACT_SET_STATE, (uint32_t)state, 0, NULL, NULL);
}
static void cb_set_onu_id(void *ctx, uint8_t onu_id)
{
	rec_push((struct recorder *)ctx, ACT_SET_ONU_ID, onu_id, 0, NULL, NULL);
}
static void cb_set_eqd(void *ctx, uint32_t eqd_bits)
{
	rec_push((struct recorder *)ctx, ACT_SET_EQD, eqd_bits, 0, NULL, NULL);
}
static void cb_set_upstream_overhead(void *ctx, uint8_t guard_bits, uint8_t type1_preamble_bits,
				      uint8_t type2_preamble_bits, uint8_t type3_pattern,
				      const uint8_t delimiter[3], uint16_t preassigned_delay,
				      uint8_t power_level_mode)
{
	/* Packs enough of the fields to assert on without a dedicated
	 * struct field per argument: a = guard_bits:type1:type2:type3
	 * (8 bits each), b = preassigned_delay:power_level_mode. delimiter
	 * is intentionally not packed here (not asserted on by name below).
	 */
	uint32_t a = ((uint32_t)guard_bits << 24) | ((uint32_t)type1_preamble_bits << 16) |
		     ((uint32_t)type2_preamble_bits << 8) | (uint32_t)type3_pattern;
	uint32_t b = ((uint32_t)preassigned_delay << 8) | (uint32_t)power_level_mode;

	(void)delimiter;
	rec_push((struct recorder *)ctx, ACT_SET_UPSTREAM_OVERHEAD, a, b, NULL, NULL);
}
static void cb_send_us_ploam(void *ctx, const struct odi_gpon_ploam *msg)
{
	rec_push((struct recorder *)ctx, ACT_SEND_US_PLOAM, msg->type, msg->onu_id, msg, NULL);
}
/* What the next new_key() call hands the FSM, as the kernel RNG would. */
static uint8_t next_key[16];

static void cb_new_key(void *ctx, uint8_t key[16])
{
	memcpy(key, next_key, 16U);
	rec_push((struct recorder *)ctx, ACT_NEW_KEY, 0, 0, NULL, key);
}
static void cb_load_key(void *ctx, unsigned int slot, const uint8_t key[16])
{
	rec_push((struct recorder *)ctx, ACT_LOAD_KEY, (uint32_t)slot, 0, NULL, key);
}
static void cb_switch_key(void *ctx, uint32_t switch_superframe)
{
	rec_push((struct recorder *)ctx, ACT_SWITCH_KEY, switch_superframe, 0, NULL, NULL);
}
static void cb_link_force_up(void *ctx, int up)
{
	rec_push((struct recorder *)ctx, ACT_LINK_FORCE_UP, (uint32_t)up, 0, NULL, NULL);
}
static void cb_flush_us_ploam_buf(void *ctx)
{
	rec_push((struct recorder *)ctx, ACT_FLUSH_US_PLOAM_BUF, 0, 0, NULL, NULL);
}

static void cb_set_preranged(void *ctx, uint16_t preassigned_delay)
{
	rec_push((struct recorder *)ctx, ACT_SET_PRERANGED, preassigned_delay, 0, NULL, NULL);
}

static const struct odi_gpon_fsm_ops test_ops = {
	.set_state = cb_set_state,
	.set_onu_id = cb_set_onu_id,
	.set_eqd = cb_set_eqd,
	.set_upstream_overhead = cb_set_upstream_overhead,
	.send_us_ploam = cb_send_us_ploam,
	.new_key = cb_new_key,
	.load_key = cb_load_key,
	.switch_key = cb_switch_key,
	.link_force_up = cb_link_force_up,
	.flush_us_ploam_buf = cb_flush_us_ploam_buf,
	.set_preranged = cb_set_preranged,
};

/* Finds the index of the first action of the given kind at or after
 * `from`, or -1 if none. Lets a test assert relative order without
 * hard-coding absolute action indices for every intervening call.
 */
static int find_action(const struct recorder *r, unsigned int from, enum action_kind kind)
{
	unsigned int i;

	for (i = from; i < r->n; i++)
		if (r->log[i].kind == kind)
			return (int)i;
	return -1;
}

/* ---- DS wire-message builders, matching each message own G.984.3
 * clause 9.2.3.x content layout (content[] index = octet-3, since octet 1
 * is the wire onu_id field and octet 2 the wire type field, both already
 * struct odi_gpon_ploam members). Serial_Number_Mask has no such clause
 * to follow (deprecated, content undefined by the standard) -- not built
 * here since this pass FSM does not act on it either.
 */

static struct odi_gpon_ploam make_ds(uint8_t onu_id, uint8_t type)
{
	struct odi_gpon_ploam m;

	memset(&m, 0, sizeof(m));
	m.onu_id = onu_id;
	m.type = type;
	return m;
}

/* Not a real G.984.3 message -- see ODI_GPON_SN_REQUEST_GRANT own comment
 * in odi_gpon_ploam.h. Kept only to assert that this FSM no longer acts
 * on it (odi_gpon_fsm.c own header comment, "the Serial_Number_ONU reply
 * is NOT sent by this FSM at all" -- hardware answers it autonomously,
 * with zero software involvement per grant).
 */
static struct odi_gpon_ploam ds_sn_request_grant(void)
{
	return make_ds(0, ODI_GPON_SN_REQUEST_GRANT);
}

static struct odi_gpon_ploam ds_upstream_overhead(void)
{
	struct odi_gpon_ploam m = make_ds(ODI_GPON_ONU_ID_BROADCAST, ODI_GPON_DS_UPSTREAM_OVERHEAD);

	m.content[0] = 8U;	/* guard bits */
	m.content[1] = 4U;	/* type1 (all-ones) preamble bits */
	m.content[2] = 4U;	/* type2 (all-zeroes) preamble bits */
	m.content[3] = 0x55U;	/* type3 pattern byte */
	m.content[4] = 0xb5U;	/* delimiter byte 1 */
	m.content[5] = 0x98U;	/* delimiter byte 2 */
	m.content[6] = 0x30U;	/* delimiter byte 3 */
	m.content[7] = 0x20U;	/* xxemsspp: e=1 (use pre-assigned delay), m=0, ss=0, pp=0 */
	m.content[8] = 0x00U;	/* pre-assigned delay MSB */
	m.content[9] = 0x10U;	/* pre-assigned delay LSB */
	return m;
}

static struct odi_gpon_ploam ds_assign_onu_id(uint8_t onu_id, const uint8_t sn[8])
{
	struct odi_gpon_ploam m = make_ds(ODI_GPON_ONU_ID_BROADCAST, ODI_GPON_DS_ASSIGN_ONU_ID);

	m.content[0] = onu_id;
	memcpy(&m.content[1], sn, 8U);
	return m;
}

static struct odi_gpon_ploam ds_ranging_time(uint8_t onu_id, uint32_t eqd)
{
	struct odi_gpon_ploam m = make_ds(onu_id, ODI_GPON_DS_RANGING_TIME);

	m.content[0] = 0U;	/* main path */
	m.content[1] = (uint8_t)(eqd >> 24);
	m.content[2] = (uint8_t)(eqd >> 16);
	m.content[3] = (uint8_t)(eqd >> 8);
	m.content[4] = (uint8_t)(eqd & 0xffU);
	return m;
}

static struct odi_gpon_ploam ds_deactivate_onu_id(uint8_t onu_id)
{
	return make_ds(onu_id, ODI_GPON_DS_DEACTIVATE_ONU_ID);	/* content unspecified, clause 9.2.3.5 */
}

static struct odi_gpon_ploam ds_disable_serial_number(uint8_t code, const uint8_t sn[8])
{
	struct odi_gpon_ploam m = make_ds(ODI_GPON_ONU_ID_BROADCAST,
					  ODI_GPON_DS_DISABLE_SERIAL_NUMBER);

	m.content[0] = code;
	memcpy(&m.content[1], sn, 8U);
	return m;
}

static struct odi_gpon_ploam ds_popup(uint8_t onu_id)
{
	return make_ds(onu_id, ODI_GPON_DS_POPUP);	/* content unspecified, clause 9.2.3.12 */
}

static struct odi_gpon_ploam ds_request_key(uint8_t onu_id)
{
	return make_ds(onu_id, ODI_GPON_DS_REQUEST_KEY);	/* content unspecified, clause 9.2.3.13 */
}

static struct odi_gpon_ploam ds_key_switching_time(uint8_t onu_id, uint32_t ssf30)
{
	struct odi_gpon_ploam m = make_ds(onu_id, ODI_GPON_DS_KEY_SWITCHING_TIME);

	m.content[0] = (uint8_t)((ssf30 >> 24) & 0x3fU);
	m.content[1] = (uint8_t)(ssf30 >> 16);
	m.content[2] = (uint8_t)(ssf30 >> 8);
	m.content[3] = (uint8_t)(ssf30 & 0xffU);
	return m;
}

/* ---- Codec round trips ---- */

static void test_wire_pack_unpack_roundtrip(void)
{
	struct odi_gpon_ploam msg, back;
	uint16_t words[6];
	unsigned int i;

	msg.onu_id = 0xa5U;
	msg.type = ODI_GPON_DS_ASSIGN_ONU_ID;
	for (i = 0; i < ODI_GPON_PLOAM_CONTENT_LEN; i++)
		msg.content[i] = (uint8_t)(0x10U + i);

	odi_gpon_ploam_pack_words(&msg, words);

	/* Big-endian, 2 bytes per word: word[0] = onu_id:type. */
	CHECK(words[0] == ((uint16_t)msg.onu_id << 8 | msg.type),
	      "word 0 packs onu_id (high byte) and type (low byte)");
	CHECK(words[1] == ((uint16_t)msg.content[0] << 8 | msg.content[1]),
	      "word 1 packs content bytes 0-1 big-endian");

	odi_gpon_ploam_unpack_words(words, &back);
	CHECK(back.onu_id == msg.onu_id, "unpack restores onu_id");
	CHECK(back.type == msg.type, "unpack restores type");
	CHECK(memcmp(back.content, msg.content, ODI_GPON_PLOAM_CONTENT_LEN) == 0,
	      "unpack restores content bytes");
}

static void test_ds_decoders(void)
{
	static const uint8_t sn[8] = {0x01, 0x02, 0x03, 0x04, 0x41, 0x42, 0x43, 0x44};
	struct odi_gpon_ploam msg;
	struct odi_gpon_ds_assign_onu_id assign;
	struct odi_gpon_ds_ranging_time ranging;
	struct odi_gpon_ds_disable_serial_number dsn;
	struct odi_gpon_ds_key_switching_time kst;
	struct odi_gpon_ds_upstream_overhead boh;
	struct odi_gpon_ds_pon_id pid;
	unsigned int i;

	msg = ds_upstream_overhead();
	odi_gpon_decode_upstream_overhead(&msg, &boh);
	CHECK(boh.guard_bits == 8U, "upstream_overhead decodes guard_bits");
	CHECK(boh.type3_pattern == 0x55U, "upstream_overhead decodes the type3 pattern byte");
	CHECK(boh.preassigned_delay_en == 1U, "upstream_overhead decodes the e flag bit");
	CHECK(boh.preassigned_delay == 0x0010U, "upstream_overhead decodes the 16-bit pre-assigned delay");

	msg = ds_assign_onu_id(0x07U, sn);
	odi_gpon_decode_assign_onu_id(&msg, &assign);
	CHECK(assign.onu_id == 0x07U, "assign_onu_id decodes the assigned ID from content[0]");
	CHECK(memcmp(assign.serial_number, sn, 8U) == 0,
	      "assign_onu_id decodes the serial number from content[1..8]");

	msg = ds_ranging_time(0x07U, 0x001a2b3cU);
	odi_gpon_decode_ranging_time(&msg, &ranging);
	CHECK(ranging.protection_path == 0U, "ranging_time decodes the main/protection path bit");
	CHECK(ranging.eqd == 0x001a2b3cU, "ranging_time decodes the 32-bit eqd value");

	msg = ds_disable_serial_number(ODI_GPON_DISABLE_SN_DISABLE, sn);
	odi_gpon_decode_disable_serial_number(&msg, &dsn);
	CHECK(dsn.code == ODI_GPON_DISABLE_SN_DISABLE, "disable_serial_number decodes the code byte");
	CHECK(memcmp(dsn.serial_number, sn, 8U) == 0,
	      "disable_serial_number decodes the serial number from content[1..8]");

	msg = ds_key_switching_time(0x07U, 0x3fffffffU);
	odi_gpon_decode_key_switching_time(&msg, &kst);
	CHECK(kst.switch_superframe == 0x3fffffffU,
	      "key_switching_time decodes the full 30-bit superframe count");

	/* PON-ID (Annex C.2.2): class B+ from the OLT at +3.4 dBm, the type
	 * byte and TOL of a reporter's line; then a reach extender on class C+
	 * that does not report TOL.
	 */
	memset(&msg, 0, sizeof(msg));
	msg.onu_id = ODI_GPON_ONU_ID_BROADCAST;
	msg.type = ODI_GPON_DS_PON_ID;
	msg.content[0] = 0x20U;
	for (i = 0; i < ODI_GPON_PON_ID_LEN; i++)
		msg.content[1 + i] = (uint8_t)(0xa1U + i);
	msg.content[8] = 0x01U;
	msg.content[9] = 0x4eU;
	odi_gpon_decode_pon_id(&msg, &pid);
	CHECK(pid.odn_class == 2U && pid.reach_extender == 0U, "pon_id decodes class B+ from the OLT");
	CHECK(pid.tol == 334U, "pon_id decodes TOL, 334 = +3.4 dBm");
	CHECK(pid.id[0] == 0xa1U && pid.id[6] == 0xa7U, "pon_id decodes the 7-byte identifier from content[1..7]");
	msg.content[0] = 0xc0U;
	msg.content[8] = 0xffU;
	msg.content[9] = 0xffU;
	odi_gpon_decode_pon_id(&msg, &pid);
	CHECK(pid.odn_class == 4U && pid.reach_extender == 1U, "pon_id decodes class C+ from a reach extender");
	CHECK(pid.tol == ODI_GPON_PON_ID_TOL_NONE, "pon_id keeps 0xffff, TOL not reported");
}

static void test_us_encoders(void)
{
	static const uint8_t pw[10] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
	static const uint8_t key[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
	struct odi_gpon_ploam msg;
	unsigned int i;
	uint8_t rebuilt[16];

	odi_gpon_encode_password(0x07U, pw, &msg);
	CHECK(msg.type == ODI_GPON_US_PASSWORD, "password encodes the right type");
	CHECK(memcmp(msg.content, pw, ODI_GPON_PLOAM_CONTENT_LEN) == 0,
	      "password content carries all 10 bytes");

	/* Clause 9.2.4.5 Note: "Currently, only two fragments are required
	 * for AES-128" -- 8 key bytes per fragment, 16/8 = 2.
	 */
	CHECK(ODI_GPON_KEY_FRAGMENTS == 2U, "a 16-byte AES-128 key needs 2 fragments of 8 bytes");
	memset(rebuilt, 0, sizeof(rebuilt));
	for (i = 0; i < ODI_GPON_KEY_FRAGMENTS; i++) {
		unsigned int off = i * ODI_GPON_KEY_FRAGMENT_BYTES;

		odi_gpon_encode_encryption_key_fragment(0x07U, 0U, key, i, &msg);
		CHECK(msg.type == ODI_GPON_US_ENCRYPTION_KEY, "encryption_key encodes the right type");
		CHECK(msg.content[0] == 0U, "encryption_key content[0] carries Key_Index");
		CHECK(msg.content[1] == i, "encryption_key content[1] carries Frag_Index");
		memcpy(&rebuilt[off], &msg.content[2], ODI_GPON_KEY_FRAGMENT_BYTES);
	}
	CHECK(memcmp(rebuilt, key, 16U) == 0, "the 2 fragments reassemble the original 16-byte key");
}

/* ---- FSM scenarios ---- */

static const uint8_t test_sn[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
static const uint8_t test_pw[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
static const uint8_t test_key[16] = {
	0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
	0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
};
#define TEST_ASSIGNED_ONU_ID	0x2aU

static void fsm_setup(struct odi_gpon_fsm *fsm, struct recorder *rec)
{
	odi_gpon_fsm_init(fsm);
	odi_gpon_fsm_set_serial_number(fsm, test_sn);
	odi_gpon_fsm_set_password(fsm, test_pw);
	memcpy(next_key, test_key, sizeof(next_key));
	rec_reset(rec);
}

/* Drives fsm from O1 all the way to O5, per G.984.3 Table 10-1: LOS_CLEAR
 * (O1->O2), Upstream_Overhead (O2->O3), the bandwidth-map
 * SN-request grant abstraction (O3, produces nothing -- see
 * ds_sn_request_grant() own comment), Assign_ONU-ID (O3->O4), Ranging_Time
 * (O4->O5).
 */
static void drive_to_o5(struct odi_gpon_fsm *fsm, struct recorder *rec)
{
	struct odi_gpon_ploam msg;

	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_ACTIVATE, NULL);
	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_LOS_CLEAR, NULL);

	msg = ds_upstream_overhead();
	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_PLOAM_RX, &msg);

	/* The SN-request grant is fed here too, asserted (below) to produce
	 * no action at all -- hardware answers it on its own now, not this
	 * FSM (see ds_sn_request_grant() own comment).
	 */
	msg = ds_sn_request_grant();
	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_PLOAM_RX, &msg);

	msg = ds_assign_onu_id(TEST_ASSIGNED_ONU_ID, test_sn);
	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_PLOAM_RX, &msg);

	msg = ds_ranging_time(TEST_ASSIGNED_ONU_ID, 0x00050001U);	/* an arbitrary raw eqd bit-delay */
	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
}

static void test_activation_scenario(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	int i_overhead, i_o3, i_onu_id, i_o4;
	int i_eqd, i_flush, i_o5, i_link_up;

	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);

	CHECK(fsm.state == ODI_GPON_STATE_O5, "activation scenario ends in O5");
	CHECK(fsm.onu_id == TEST_ASSIGNED_ONU_ID, "the OLT-assigned ONU-ID stuck");

	/* Upstream_Overhead: set_upstream_overhead, => O3, both
	 * from the one message (G.984.3 Table 10-1 own Standby row).
	 */
	i_overhead = find_action(&rec, 0, ACT_SET_UPSTREAM_OVERHEAD);
	CHECK(i_overhead >= 0, "Upstream_Overhead produced a set_upstream_overhead action");
	i_o3 = find_action(&rec, (unsigned int)(i_overhead + 1), ACT_SET_STATE);
	CHECK(i_o3 >= 0 && rec.log[i_o3].a == ODI_GPON_STATE_O3,
	      "Upstream_Overhead own transition sets state O3");

	/* The SN-request grant abstraction produces nothing at all now --
	 * hardware answers it autonomously (this file own header comment,
	 * odi_gpon_fsm.c own header comment): the very next action after the
	 * O2->O3 transition is Assign_ONU-ID own set_onu_id, with nothing
	 * (in particular no ACT_SEND_US_PLOAM) from the grant in between.
	 */
	CHECK((unsigned int)(i_o3 + 1) < rec.n && rec.log[i_o3 + 1].kind == ACT_SET_ONU_ID,
	      "the SN-request grant produces no action (hardware answers it, not this FSM)");

	/* Assign_ONU-ID: set_onu_id then => O4 (this driver own documented ordering). */
	i_onu_id = find_action(&rec, (unsigned int)(i_o3 + 1), ACT_SET_ONU_ID);
	CHECK(i_onu_id >= 0 && rec.log[i_onu_id].a == TEST_ASSIGNED_ONU_ID,
	      "Assign_ONU-ID writes the assigned ID");
	i_o4 = find_action(&rec, (unsigned int)(i_onu_id + 1), ACT_SET_STATE);
	CHECK(i_o4 >= 0 && rec.log[i_o4].a == ODI_GPON_STATE_O4,
	      "the ONU-ID write is followed by the O3->O4 transition");

	/* Ranging_Time: set_eqd, flush, => O5, link up, in order. */
	i_eqd = find_action(&rec, (unsigned int)(i_o4 + 1), ACT_SET_EQD);
	i_flush = find_action(&rec, (unsigned int)(i_o4 + 1), ACT_FLUSH_US_PLOAM_BUF);
	i_o5 = find_action(&rec, (unsigned int)(i_o4 + 1), ACT_SET_STATE);
	i_link_up = find_action(&rec, (unsigned int)(i_o4 + 1), ACT_LINK_FORCE_UP);

	CHECK(i_eqd >= 0 && i_flush >= 0 && i_o5 >= 0 && i_link_up >= 0,
	      "Ranging_Time produces set_eqd, flush, set_state(O5) and link_force_up");
	CHECK(i_eqd < i_flush && i_flush < i_o5 && i_o5 < i_link_up,
	      "Ranging_Time own O4->O5 actions run in this driver own documented order");
	CHECK(rec.log[i_o5].a == ODI_GPON_STATE_O5, "the O4->O5 transition sets state O5");
	CHECK(rec.log[i_link_up].a == 1U, "the port link is forced up entering O5");
	CHECK(rec.log[i_eqd].a == 0x00050001U,
	      "set_eqd receives the raw ranging-time delay bits, unsplit (odi_gpon_hw.c splits it)");
}

static void test_to1_timeout_reverts(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	int i_state;

	fsm_setup(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_ACTIVATE, NULL);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS_CLEAR, NULL);
	msg = ds_upstream_overhead();
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O3, "setup reaches O3 before the O3 timeout test");

	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_TO1_EXPIRE, NULL);

	CHECK(fsm.state == ODI_GPON_STATE_O2, "TO1 expiry in O3 reverts to O2 (Table 10-1)");
	i_state = find_action(&rec, 0, ACT_SET_STATE);
	CHECK(i_state >= 0 && rec.log[i_state].a == ODI_GPON_STATE_O2,
	      "TO1 expiry writes state O2");

	/* Re-enter O3, then reach O4, then expire TO1 again there. */
	msg = ds_upstream_overhead();
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	msg = ds_assign_onu_id(TEST_ASSIGNED_ONU_ID, test_sn);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O4, "setup reaches O4 before the O4 timeout test");

	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_TO1_EXPIRE, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O2, "TO1 expiry in O4 also reverts to O2 (Table 10-1)");
}

static void test_deactivate(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	int i_link_down, i_onu_id, i_state;

	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	CHECK(fsm.state == ODI_GPON_STATE_O5, "setup reaches O5 before the deactivate test");

	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_DEACTIVATE, NULL);

	/* Clause 9.2.3.5 own "Effect of receipt": ONU-ID
	 * discarded, moves to Standby (O2) -- not O1.
	 */
	CHECK(fsm.state == ODI_GPON_STATE_O2, "deactivate from O5 forces O2 (Standby), not O1");
	CHECK(fsm.onu_id == 0U, "deactivate clears the ONU-ID");
	i_link_down = find_action(&rec, 0, ACT_LINK_FORCE_UP);
	i_onu_id = find_action(&rec, 0, ACT_SET_ONU_ID);
	i_state = find_action(&rec, 0, ACT_SET_STATE);
	CHECK(i_link_down >= 0 && rec.log[i_link_down].a == 0U,
	      "deactivate from O5 forces the port link down");
	CHECK(i_onu_id >= 0 && rec.log[i_onu_id].a == ODI_GPON_ONU_ID_BROADCAST,
	      "deactivate writes the broadcast ID to hardware, not a bare 0"
	      " (every capture shows 0xff, never 0x00, as the unassigned ONU-ID)");
	CHECK(i_state >= 0 && rec.log[i_state].a == ODI_GPON_STATE_O2,
	      "deactivate writes state O2");

	/* A Deactivate_ONU-ID PLOAM addressed to this ONU does the same
	 * thing from O5.
	 */
	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	rec_reset(&rec);
	{
		struct odi_gpon_ploam msg = ds_deactivate_onu_id(TEST_ASSIGNED_ONU_ID);

		odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	}
	CHECK(fsm.state == ODI_GPON_STATE_O2, "a Deactivate_ONU-ID PLOAM also forces O2");
	CHECK(fsm.deact_directed == 1U, "a Deactivate_ONU-ID for our ONU-ID is counted");

	/* Only those for our own ONU-ID count: a broadcast one deactivates
	 * this ONU too, but on a shared PON it is not a refusal of ours, and
	 * one for another ONU-ID is neither acted on nor counted.
	 */
	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	{
		struct odi_gpon_ploam other = ds_deactivate_onu_id((uint8_t)(TEST_ASSIGNED_ONU_ID + 1U));
		struct odi_gpon_ploam bcast = ds_deactivate_onu_id(ODI_GPON_ONU_ID_BROADCAST);

		odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &other);
		CHECK(fsm.state == ODI_GPON_STATE_O5 && fsm.deact_directed == 0U,
		      "a Deactivate_ONU-ID for another ONU is neither acted on nor counted");
		odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &bcast);
		CHECK(fsm.state == ODI_GPON_STATE_O2 && fsm.deact_directed == 0U,
		      "a broadcast Deactivate_ONU-ID deactivates but is not counted");
		/* In O2 the ONU holds no ONU-ID: one for ONU-ID 0 is not ours. */
		other = ds_deactivate_onu_id(0U);
		odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &other);
		CHECK(fsm.deact_directed == 0U, "without an ONU-ID nothing is counted");
	}

	/* ...but is a no-op from O2/O3 (Table 10-1 shows dashes there). */
	fsm_setup(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_ACTIVATE, NULL);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS_CLEAR, NULL);
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_DEACTIVATE, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O2, "deactivate from O2 is a no-op (Table 10-1 dash)");
	CHECK(rec.n == 0, "deactivate from O2 produces no actions at all");
}

static void test_disable_serial_number_to_o7_and_reenable(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	int i_state_o7, i_state_o2;

	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	rec_reset(&rec);

	msg = ds_disable_serial_number(ODI_GPON_DISABLE_SN_DISABLE, test_sn);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);

	CHECK(fsm.state == ODI_GPON_STATE_O7, "Disable_Serial_Number(disable) forces O7");
	i_state_o7 = find_action(&rec, 0, ACT_SET_STATE);
	CHECK(i_state_o7 >= 0 && rec.log[i_state_o7].a == ODI_GPON_STATE_O7,
	      "entering O7 writes state O7");
	CHECK(fsm.onu_id == 0U && find_action(&rec, 0, ACT_SET_ONU_ID) >= 0 &&
	      rec.log[find_action(&rec, 0, ACT_SET_ONU_ID)].a == ODI_GPON_ONU_ID_BROADCAST,
	      "disabling from O5 gives up the ONU-ID (re-enable re-examines it, 10.2.2 g))");

	rec_reset(&rec);
	msg = ds_disable_serial_number(ODI_GPON_DISABLE_SN_ENABLE, test_sn);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);

	CHECK(fsm.state == ODI_GPON_STATE_O2, "Disable_Serial_Number(enable) from O7 re-enables to O2");
	i_state_o2 = find_action(&rec, 0, ACT_SET_STATE);
	CHECK(i_state_o2 >= 0 && rec.log[i_state_o2].a == ODI_GPON_STATE_O2,
	      "re-enable writes state O2");
}

/* G.984.3 clause 9.2.3.6: code 0x0F re-enables every ONU that was denied
 * upstream access, whatever serial number bytes 4-11 carry; Table 10-1, the
 * enable row: Emergency Stop (O7) => O2. In any other state it does
 * nothing.
 */
static void test_enable_all_serial_numbers(void)
{
	static const uint8_t other_sn[8] = {0xde, 0xad, 0xbe, 0xef, 0, 0, 0, 0};
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	int i_state_o2;

	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	msg = ds_disable_serial_number(ODI_GPON_DISABLE_SN_DISABLE, test_sn);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O7, "setup: disabled into O7");

	rec_reset(&rec);
	msg = ds_disable_serial_number(ODI_GPON_DISABLE_SN_ENABLE_ALL, other_sn);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O2, "enable-all (0x0F) from O7 re-enables to O2, whatever the SN bytes");
	i_state_o2 = find_action(&rec, 0, ACT_SET_STATE);
	CHECK(i_state_o2 >= 0 && rec.log[i_state_o2].a == ODI_GPON_STATE_O2, "enable-all writes state O2");

	/* Outside O7 it is a dash in Table 10-1. */
	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	rec_reset(&rec);
	msg = ds_disable_serial_number(ODI_GPON_DISABLE_SN_ENABLE_ALL, other_sn);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O5 && rec.n == 0U, "enable-all in O5 does nothing");
}

/* Puts the FSM in a state with the ONU-ID that state holds. */
static void fsm_in(struct odi_gpon_fsm *fsm, struct recorder *rec, enum odi_gpon_state st)
{
	fsm_setup(fsm, rec);
	fsm->state = st;
	fsm->onu_id = st >= ODI_GPON_STATE_O4 && st <= ODI_GPON_STATE_O6 ? TEST_ASSIGNED_ONU_ID : 0U;
	rec_reset(rec);
}

static int same_actions(const struct recorder *x, const struct recorder *y)
{
	unsigned int i;

	if (x->n != y->n)
		return 0;
	for (i = 0; i < x->n; i++)
		if (x->log[i].kind != y->log[i].kind || x->log[i].a != y->log[i].a ||
		    x->log[i].b != y->log[i].b)
			return 0;
	return 1;
}

/* Both forms of Disable_Serial_Number, every code in every state, with our
 * serial number and another, broadcast and directed. What each form does is
 * written out here, not taken from the driver.
 *
 * Type 0x06 (G.984.3): 0xff disables and 0x00 enables on our serial number,
 * 0x0f enables whatever the serial number; the ONU-ID byte is not looked at.
 * Type 0x81 (vendor-specific form, stock kernel): 0x11 disables, 0x0f and
 * 0x10 enable, always broadcast and with our serial number.
 * A disable acts in O2 to O6, an enable in O7 only.
 */
static void test_disable_forms_every_code_and_state(void)
{
	static const uint8_t ids[] = { ODI_GPON_ONU_ID_BROADCAST, TEST_ASSIGNED_ONU_ID, 0U, 0xfeU };
	static const uint8_t types[] = { 0x06U, 0x81U };
	struct odi_gpon_fsm fsm;
	struct recorder rec, ref[8];
	unsigned int t, code, st, own, k, bad = 0;
	uint8_t other_sn[8];

	/* Last byte only: every byte of the serial number counts. */
	memcpy(other_sn, test_sn, sizeof other_sn);
	other_sn[7] ^= 1U;

	/* The writes of a standard disable from each state, to compare. */
	memset(ref, 0, sizeof ref);
	for (st = ODI_GPON_STATE_O2; st <= ODI_GPON_STATE_O6; st++) {
		struct odi_gpon_ploam m = ds_disable_serial_number(0xffU, test_sn);

		fsm_in(&fsm, &ref[st], (enum odi_gpon_state)st);
		odi_gpon_fsm_handle_event(&fsm, &test_ops, &ref[st], ODI_GPON_EVENT_PLOAM_RX, &m);
		CHECK(ref[st].n > 0U, "the reference disable writes something");
	}

	for (t = 0; t < 2U; t++)
	for (code = 0; code < 256U; code++)
	for (st = ODI_GPON_STATE_O1; st <= ODI_GPON_STATE_O7; st++)
	for (own = 0; own < 2U; own++)
	for (k = 0; k < sizeof ids; k++) {
		struct odi_gpon_ploam m = ds_disable_serial_number((uint8_t)code, own ? test_sn : other_sn);
		int vs = types[t] == 0x81U, dis, en, want;

		m.type = types[t];
		m.onu_id = ids[k];
		if (vs) {
			int ours = own && ids[k] == 0xffU;

			dis = ours && code == 0x11U;
			en = ours && (code == 0x0fU || code == 0x10U);
		} else {
			dis = own && code == 0xffU;
			en = (own && code == 0x00U) || code == 0x0fU;
		}
		want = (int)st;
		if (dis && st >= ODI_GPON_STATE_O2 && st <= ODI_GPON_STATE_O6)
			want = ODI_GPON_STATE_O7;
		if (en && st == ODI_GPON_STATE_O7)
			want = ODI_GPON_STATE_O2;

		fsm_in(&fsm, &rec, (enum odi_gpon_state)st);
		odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &m);
		if ((int)fsm.state != want || (want == (int)st && rec.n != 0U) ||
		    (want == ODI_GPON_STATE_O7 && want != (int)st &&
		     (fsm.onu_id != 0U || !same_actions(&rec, &ref[st]))) ||
		    (want == ODI_GPON_STATE_O2 && want != (int)st &&
		     (rec.n != 1U || rec.log[0].kind != ACT_SET_STATE || rec.log[0].a != ODI_GPON_STATE_O2))) {
			if (bad++ < 10U)
				printf("      type 0x%02x code 0x%02x O%u own %u id 0x%02x: O%d, want O%d, %u writes\n",
				       types[t], code, st, own, ids[k], (int)fsm.state, want, rec.n);
		}
	}
	CHECK(bad == 0U, "both disable forms: every code, state, serial number and ONU-ID");
}

/* Either form undoes the other. */
static void test_disable_forms_mixed(void)
{
	static const struct { uint8_t dis_type, dis, en_type, en; } rows[] = {
		{ 0x06U, 0xffU, 0x81U, 0x10U }, { 0x06U, 0xffU, 0x81U, 0x0fU },
		{ 0x81U, 0x11U, 0x06U, 0x00U }, { 0x81U, 0x11U, 0x06U, 0x0fU },
		{ 0x81U, 0x11U, 0x81U, 0x10U },
	};
	unsigned int i;

	for (i = 0; i < sizeof rows / sizeof rows[0]; i++) {
		struct odi_gpon_fsm fsm;
		struct recorder rec;
		struct odi_gpon_ploam m = ds_disable_serial_number(rows[i].dis, test_sn);

		fsm_setup(&fsm, &rec);
		drive_to_o5(&fsm, &rec);
		m.type = rows[i].dis_type;
		odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &m);
		CHECK(fsm.state == ODI_GPON_STATE_O7, "mixed forms: disabled from O5");
		m = ds_disable_serial_number(rows[i].en, test_sn);
		m.type = rows[i].en_type;
		odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &m);
		CHECK(fsm.state == ODI_GPON_STATE_O2, "mixed forms: enabled again");
	}
}

static void test_popup_to_o6_and_back(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	int i_o6, i_pre, i_o5;

	/* G.984.3 Table 10-1: LOS/LOF from Operation (O5) is what enters
	 * POPUP (O6), not a POPUP PLOAM -- a POPUP message is what the OLT
	 * sends to ONUs already sitting in O6 to bring them back out.
	 */
	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	rec_reset(&rec);

	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);

	CHECK(fsm.state == ODI_GPON_STATE_O6, "LOS from O5 enters O6 (POPUP state)");
	i_o6 = find_action(&rec, 0, ACT_SET_STATE);
	CHECK(i_o6 >= 0 && rec.log[i_o6].a == ODI_GPON_STATE_O6, "entering O6 writes state O6");

	/* A directed POPUP message (this ONU own ID) returns straight to
	 * Operation (O5), keeping EqD/ONU-ID/Alloc-IDs.
	 */
	rec_reset(&rec);
	msg = ds_popup(TEST_ASSIGNED_ONU_ID);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);

	CHECK(fsm.state == ODI_GPON_STATE_O5, "a directed POPUP from O6 returns to O5");
	i_o5 = find_action(&rec, 0, ACT_SET_STATE);
	CHECK(i_o5 >= 0 && rec.log[i_o5].a == ODI_GPON_STATE_O5, "leaving O6 writes state O5");
	CHECK(find_action(&rec, 0, ACT_SET_PRERANGED) < 0, "a directed POPUP keeps the ranged burst and EqD");

	/* A broadcast POPUP (onu_id = 0xFF) instead sends O6 to O4 (Ranging).
	 */
	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O6, "setup reaches O6 before the broadcast-POPUP test");
	rec_reset(&rec);
	msg = ds_popup(ODI_GPON_ONU_ID_BROADCAST);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O4, "a broadcast POPUP from O6 moves to O4 (Ranging)");
	/* Ranged again from O4: the pre-ranged burst and the pre-assigned
	 * delay of the Upstream_Overhead (e = 1, 0x0010 in
	 * ds_upstream_overhead()), before the O4 state write. The ONU-ID
	 * stays.
	 */
	i_pre = find_action(&rec, 0, ACT_SET_PRERANGED);
	i_o5 = find_action(&rec, 0, ACT_SET_STATE);
	CHECK(i_pre >= 0 && rec.log[i_pre].a == 0x10U,
	      "a broadcast POPUP restores the pre-ranged burst with the pre-assigned delay");
	CHECK(i_pre >= 0 && i_o5 > i_pre, "the pre-ranged burst is set before the O4 state write");
	CHECK(fsm.onu_id == TEST_ASSIGNED_ONU_ID, "a broadcast POPUP keeps the ONU-ID");

	/* TO2 expiry (failed to reacquire sync in time) falls all the way
	 * back to O1, not O5 (clause 10.2.2 f)).
	 */
	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O6, "setup reaches O6 before the TO2 expiry test");
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_TO2_EXPIRE, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O1, "TO2 expiry in O6 falls back to O1, not O5");
}

/* One Request_Key, checked against what new_key() handed out: a new key,
 * reported in the 6 fragment sends with one Key_Index, then loaded into
 * the next slot. Returns the Key_Index the fragments carried.
 */
static unsigned int check_one_request_key(struct odi_gpon_fsm *fsm, struct recorder *rec,
					  const uint8_t key[16])
{
	struct odi_gpon_ploam msg;
	unsigned int i, count = 0, expect_idx = 0, key_index = 0;
	uint8_t rebuilt[16];
	int i_new, i_load = -1;

	memcpy(next_key, key, sizeof(next_key));
	rec_reset(rec);
	msg = ds_request_key(TEST_ASSIGNED_ONU_ID);
	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_PLOAM_RX, &msg);

	CHECK(fsm->state == ODI_GPON_STATE_O5, "Request_Key does not change state");
	i_new = find_action(rec, 0, ACT_NEW_KEY);
	CHECK(i_new == 0, "a new key is drawn first, before any fragment is sent (G.984.3 12.3)");
	CHECK(find_action(rec, (unsigned int)i_new + 1U, ACT_NEW_KEY) < 0,
	      "exactly one new key per Request_Key");

	/* Each of the 2 fragments sent 3x, alternating (0,1,0,1,0,1) -- the
	 * observed order, not the 2-total order this driver sent before this
	 * pass.
	 */
	memset(rebuilt, 0, sizeof(rebuilt));
	for (i = 0; i < rec->n; i++) {
		if (rec->log[i].kind == ACT_SEND_US_PLOAM &&
		    rec->log[i].ploam.type == ODI_GPON_US_ENCRYPTION_KEY) {
			unsigned int idx = rec->log[i].ploam.content[1];	/* Frag_Index */
			unsigned int off = idx * ODI_GPON_KEY_FRAGMENT_BYTES;

			if (count == 0)
				key_index = rec->log[i].ploam.content[0];
			CHECK(rec->log[i].ploam.content[0] == key_index,
			      "all six fragments of one key carry the same Key_Index");
			CHECK(rec->log[i].ploam.content[0] == fsm->key_index,
			      "and it is the Key_Index the FSM holds for that key");
			CHECK(idx == expect_idx % ODI_GPON_KEY_FRAGMENTS,
			      "the fragments alternate 0,1,0,1,0,1, not 3 of 0 then 3 of 1");
			expect_idx++;
			memcpy(&rebuilt[off], &rec->log[i].ploam.content[2],
			       ODI_GPON_KEY_FRAGMENT_BYTES);
			count++;
		} else if (rec->log[i].kind == ACT_LOAD_KEY) {
			i_load = (int)i;
		}
	}
	CHECK(count == 3U * ODI_GPON_KEY_FRAGMENTS,
	      "Request_Key produces exactly 6 Encryption_Key fragment sends (2 fragments x3)");
	CHECK(memcmp(rebuilt, key, 16U) == 0,
	      "the fragments reassemble the key new_key() drew for this request");
	CHECK(memcmp(fsm->aes_key, key, 16U) == 0, "the FSM keeps that key as the one reported");
	CHECK(i_load >= 0 && (unsigned int)i_load == rec->n - 1U,
	      "load_key runs last, after all six fragment sends (the observed order)");
	CHECK(i_load >= 0 && rec->log[i_load].a == ODI_GPON_DSK_SLOT_NEXT,
	      "the generated key is loaded into the inactive (next) hardware slot");
	CHECK(i_load >= 0 && memcmp(rec->log[i_load].key, key, 16U) == 0,
	      "load_key receives the same key the fragments reported upstream");
	return key_index;
}

static void test_request_key_two_fragments(void)
{
	static const uint8_t second_key[16] = {
		0xf0, 0xe1, 0xd2, 0xc3, 0xb4, 0xa5, 0x96, 0x87,
		0x78, 0x69, 0x5a, 0x4b, 0x3c, 0x2d, 0x1e, 0x0f,
	};
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	unsigned int first, second;

	fsm_setup(&fsm, &rec);
	CHECK(fsm.key_index == 0U, "no key generated yet: Key_Index 0");
	drive_to_o5(&fsm, &rec);

	/* G.984.3 clause 12.3: the Key_Index is incremented for each key the
	 * ONU generates on request, so the OLT can tell one key from the next.
	 */
	first = check_one_request_key(&fsm, &rec, test_key);
	second = check_one_request_key(&fsm, &rec, second_key);
	CHECK(first == 1U, "the first key carries Key_Index 1");
	CHECK(second == first + 1U, "the next Request_Key reports its key under the next Key_Index");
}

/* G.984.3 9.2.3 (Request_Password: "Send the password message 3 times")
 * and 9.2.4 (Password: the OLT wants three identical copies): one
 * Request_Password in O5 gets three Password messages, all the same.
 */
static void test_request_password_three_copies(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	unsigned int i, n = 0, same = 1;
	const struct odi_gpon_ploam *first = NULL;

	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	rec_reset(&rec);
	msg = make_ds(TEST_ASSIGNED_ONU_ID, ODI_GPON_DS_REQUEST_PASSWORD);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	for (i = 0; i < rec.n; i++) {
		if (rec.log[i].kind != ACT_SEND_US_PLOAM ||
		    rec.log[i].ploam.type != ODI_GPON_US_PASSWORD)
			continue;
		if (!first)
			first = &rec.log[i].ploam;
		else if (memcmp(first, &rec.log[i].ploam, sizeof(*first)))
			same = 0;
		n++;
	}
	CHECK(n == 3U, "Request_Password answered with three Password messages");
	CHECK(same, "the three copies are identical");
}

/* True when the rendered ring content holds any key byte at its place as
 * two hex digits, or the key's hex anywhere in it.
 */
static int render_shows_key(const char *out, const uint8_t key[16], unsigned int frag)
{
	static const char hex[] = "0123456789abcdef";
	unsigned int i;

	for (i = 0; i < ODI_GPON_KEY_FRAGMENT_BYTES; i++) {
		uint8_t b = key[frag * ODI_GPON_KEY_FRAGMENT_BYTES + i];
		const char *o = &out[3U * (2U + i)];

		if (o[0] == hex[b >> 4] && o[1] == hex[b & 0xfU])
			return 1;
	}
	return 0;
}

/* /proc/odi_gpon/ploam is world-readable: its PLOAM ring must never print the
 * key an Encryption_Key carries, nor the password a Password carries. Every
 * message one Request_Key sends is rendered as the ring renders it.
 */
static void test_ring_masks_key(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	char out[ODI_GPON_PLOAM_RING_CONTENT_CHARS], want[ODI_GPON_PLOAM_RING_CONTENT_CHARS];
	unsigned int i, n = 0;

	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	rec_reset(&rec);
	msg = ds_request_key(TEST_ASSIGNED_ONU_ID);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);

	for (i = 0; i < rec.n; i++) {
		const struct odi_gpon_ploam *m = &rec.log[i].ploam;

		if (rec.log[i].kind != ACT_SEND_US_PLOAM || m->type != ODI_GPON_US_ENCRYPTION_KEY)
			continue;
		odi_gpon_ploam_ring_content(1, m->type, m->content, out);
		CHECK(!render_shows_key(out, test_key, m->content[1]),
		      "no key byte of an Encryption_Key reaches the ring");
		snprintf(want, sizeof(want), "%02x %02x xx xx xx xx xx xx xx xx",
			 m->content[0], m->content[1]);
		CHECK(strcmp(out, want) == 0,
		      "Key_Index and Frag_Index stay readable, the eight key bytes print as xx");
		n++;
	}
	CHECK(n == 6U, "all six fragments rendered");

	/* Every other message prints in full, including a downstream type
	 * 0x05 (another message type downstream).
	 */
	memset(&msg, 0, sizeof(msg));
	for (i = 0; i < ODI_GPON_PLOAM_CONTENT_LEN; i++)
		msg.content[i] = (uint8_t)(0xa0U + i);
	odi_gpon_ploam_ring_content(0, ODI_GPON_US_ENCRYPTION_KEY, msg.content, out);
	CHECK(strcmp(out, "a0 a1 a2 a3 a4 a5 a6 a7 a8 a9") == 0, "a downstream 0x05 prints in full");
	odi_gpon_ploam_ring_content(1, ODI_GPON_US_REI, msg.content, out);
	CHECK(strcmp(out, "a0 a1 a2 a3 a4 a5 a6 a7 a8 a9") == 0, "another upstream type prints in full");

	/* The Password message carries the PLOAM password in all ten bytes:
	 * none of them reaches the ring. A downstream 0x02 (Serial_Number_Mask)
	 * is not a password and prints in full.
	 */
	{
		static const uint8_t pw[10] = { 'S', 'E', 'C', 'R', 'E', 'T', 'P', 'W', '0', '1' };

		odi_gpon_encode_password(TEST_ASSIGNED_ONU_ID, pw, &msg);
		odi_gpon_ploam_ring_content(1, msg.type, msg.content, out);
		CHECK(strcmp(out, "xx xx xx xx xx xx xx xx xx xx") == 0,
		      "the ten password bytes of an upstream Password print as xx");
		odi_gpon_ploam_ring_content(0, msg.type, msg.content, out);
		CHECK(strcmp(out, "53 45 43 52 45 54 50 57 30 31") == 0,
		      "a downstream 0x02 prints in full");
	}
}

static void test_key_switching_time(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	int i_switch;

	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	rec_reset(&rec);

	msg = ds_key_switching_time(TEST_ASSIGNED_ONU_ID, 0x00123456U);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);

	CHECK(fsm.state == ODI_GPON_STATE_O5, "Key_switching_time does not change state");
	i_switch = find_action(&rec, 0, ACT_SWITCH_KEY);
	CHECK(i_switch >= 0 && rec.log[i_switch].a == 0x00123456U,
	      "Key_switching_time schedules the switch at the OLT-supplied superframe count");
}

/* The cause the driver logs with every event=onu_state line
 * (odi_gpon_fsm_cause()): the name and the side that started it, for
 * every event, and for each downstream message that moves the FSM. The
 * side is the whole point of the line -- an outage that starts with
 * side=olt was the ISP, one with side=local was this stick.
 */
/* Drives fsm from O1 to `target` (O2, O3 or O4), the same messages as
 * drive_to_o5() up to that point.
 */
static void drive_to(struct odi_gpon_fsm *fsm, struct recorder *rec, enum odi_gpon_state target)
{
	struct odi_gpon_ploam msg;

	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_ACTIVATE, NULL);
	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_LOS_CLEAR, NULL);
	if (target == ODI_GPON_STATE_O2)
		return;
	msg = ds_upstream_overhead();
	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	if (target == ODI_GPON_STATE_O3)
		return;
	msg = ds_assign_onu_id(TEST_ASSIGNED_ONU_ID, test_sn);
	odi_gpon_fsm_handle_event(fsm, &test_ops, rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
}

/* The index of the first set_state action writing `state`, or -1. */
static int find_state(const struct recorder *r, unsigned int from, enum odi_gpon_state state)
{
	int i = (int)from;

	while ((i = find_action(r, (unsigned int)i, ACT_SET_STATE)) >= 0) {
		if (r->log[i].a == (uint32_t)state)
			return i;
		i++;
	}
	return -1;
}

/* G.984.3 Table 10-1, "ONU detects LOS or LOF": O2 and O3 => O1;
 * O4 => O1 and gives up the ONU-ID it was ranging with (the next one comes
 * from a new Assign_ONU-ID).
 */
static void test_los_before_o5_falls_to_o1(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	int i_id, i_o1;

	fsm_setup(&fsm, &rec);
	drive_to(&fsm, &rec, ODI_GPON_STATE_O2);
	CHECK(fsm.state == ODI_GPON_STATE_O2, "setup reaches O2 before the O2 LOS test");
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O1, "LOS in O2 falls back to O1 (Table 10-1)");
	CHECK(find_state(&rec, 0, ODI_GPON_STATE_O1) >= 0, "LOS in O2 writes state O1");
	CHECK(find_action(&rec, 0, ACT_SET_ONU_ID) < 0, "LOS in O2 has no ONU-ID to give up");

	fsm_setup(&fsm, &rec);
	drive_to(&fsm, &rec, ODI_GPON_STATE_O3);
	CHECK(fsm.state == ODI_GPON_STATE_O3, "setup reaches O3 before the O3 LOS test");
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);
	i_o1 = find_state(&rec, 0, ODI_GPON_STATE_O1);
	CHECK(fsm.state == ODI_GPON_STATE_O1, "LOS in O3 falls back to O1 (Table 10-1)");
	CHECK(i_o1 >= 0, "LOS in O3 writes O1");
	CHECK(find_action(&rec, 0, ACT_SET_ONU_ID) < 0, "LOS in O3 has no ONU-ID to give up");

	fsm_setup(&fsm, &rec);
	drive_to(&fsm, &rec, ODI_GPON_STATE_O4);
	CHECK(fsm.state == ODI_GPON_STATE_O4 && fsm.onu_id == TEST_ASSIGNED_ONU_ID,
	      "setup reaches O4 with an ONU-ID before the O4 LOS test");
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);
	i_id = find_action(&rec, 0, ACT_SET_ONU_ID);
	i_o1 = find_state(&rec, 0, ODI_GPON_STATE_O1);
	CHECK(fsm.state == ODI_GPON_STATE_O1, "LOS in O4 falls back to O1 (Table 10-1)");
	CHECK(fsm.onu_id == 0U, "LOS in O4 gives up the ONU-ID");
	CHECK(i_id >= 0 && i_o1 > i_id, "LOS in O4: discard the ONU-ID, then write O1");
	CHECK(i_id >= 0 && rec.log[i_id].a == ODI_GPON_ONU_ID_BROADCAST,
	      "the ONU-ID is discarded as the broadcast ID");

	/* O1, O6 and O7 are dashes in that row. */
	fsm_setup(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_ACTIVATE, NULL);
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O1 && rec.n == 0U, "LOS in O1 does nothing (dash)");
}

/* Table 10-1, TO1 expiry from O4: => O2, the ONU-ID assigned in O3 given
 * up, so a stale ID (and the default Alloc-ID row the leaf ties to it)
 * does not outlive the attempt that got it.
 */
static void test_to1_in_o4_discards_onu_id(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	int i_id, i_o2;

	fsm_setup(&fsm, &rec);
	drive_to(&fsm, &rec, ODI_GPON_STATE_O4);
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_TO1_EXPIRE, NULL);
	i_id = find_action(&rec, 0, ACT_SET_ONU_ID);
	i_o2 = find_state(&rec, 0, ODI_GPON_STATE_O2);
	CHECK(fsm.state == ODI_GPON_STATE_O2 && fsm.onu_id == 0U, "TO1 in O4: O2, no ONU-ID");
	CHECK(i_id >= 0 && rec.log[i_id].a == ODI_GPON_ONU_ID_BROADCAST && i_o2 > i_id,
	      "TO1 in O4 discards the ONU-ID before writing O2");

	/* From O3 there is none to discard. */
	fsm_setup(&fsm, &rec);
	drive_to(&fsm, &rec, ODI_GPON_STATE_O3);
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_TO1_EXPIRE, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O2 && find_action(&rec, 0, ACT_SET_ONU_ID) < 0,
	      "TO1 in O3: O2, no ONU-ID write");
}

/* A fibre pull in O5 and the light back inside TO2: O5 => O6 on LOS (link
 * down); the LOS clearing leaves the ONU in O6 (Table 10-1,
 * PSync row: "remain in O6"), waiting for the OLT; a directed POPUP then
 * returns it to O5 with everything it had, the port link forced up again.
 */
static void test_los_in_o5_recovers_by_popup(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	int i_link, i_o6, i_o5;

	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);
	i_link = find_action(&rec, 0, ACT_LINK_FORCE_UP);
	i_o6 = find_state(&rec, 0, ODI_GPON_STATE_O6);
	CHECK(fsm.state == ODI_GPON_STATE_O6, "LOS in O5 enters O6");
	CHECK(i_link >= 0 && rec.log[i_link].a == 0U, "LOS in O5 forces the port link down");
	CHECK(i_link < i_o6, "O5 -> O6: link down, then write O6");
	CHECK(fsm.onu_id == TEST_ASSIGNED_ONU_ID, "O6 keeps the ONU-ID (POPUP may bring it back)");
	CHECK(find_action(&rec, 0, ACT_SET_ONU_ID) < 0, "O5 -> O6 writes no ONU-ID");

	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS_CLEAR, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O6 && rec.n == 0U,
	      "the LOS clearing inside TO2 leaves the ONU in O6, no action (PSync row)");

	rec_reset(&rec);
	msg = ds_popup(TEST_ASSIGNED_ONU_ID);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	i_o5 = find_state(&rec, 0, ODI_GPON_STATE_O5);
	i_link = find_action(&rec, 0, ACT_LINK_FORCE_UP);
	CHECK(fsm.state == ODI_GPON_STATE_O5, "a directed POPUP after the clear returns to O5");
	CHECK(i_o5 >= 0 && i_link > i_o5 && rec.log[i_link].a == 1U,
	      "back in O5 the port link is forced up again, after the state write");
	CHECK(fsm.onu_id == TEST_ASSIGNED_ONU_ID, "the ONU-ID survives a directed POPUP");

	/* A POPUP addressed to another ONU does nothing here. */
	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);
	rec_reset(&rec);
	msg = ds_popup(TEST_ASSIGNED_ONU_ID + 1U);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O6 && rec.n == 0U, "a POPUP for another ONU leaves O6 alone");
}

/* No POPUP inside TO2: TO2 expiry => O1, the ONU-ID given up; the light
 * back then takes O1 to O2 and the ONU ranges again from scratch.
 */
static void test_to2_expiry_falls_to_o1_and_reranges(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	int i_id, i_o1;

	fsm_setup(&fsm, &rec);
	drive_to_o5(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS, NULL);
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_TO2_EXPIRE, NULL);
	i_id = find_action(&rec, 0, ACT_SET_ONU_ID);
	i_o1 = find_state(&rec, 0, ODI_GPON_STATE_O1);
	CHECK(fsm.state == ODI_GPON_STATE_O1 && fsm.onu_id == 0U, "TO2 expiry: O1, no ONU-ID");
	CHECK(i_id >= 0 && i_o1 > i_id, "TO2 expiry: discard the ONU-ID, then write O1");
	CHECK(i_id >= 0 && rec.log[i_id].a == ODI_GPON_ONU_ID_BROADCAST,
	      "TO2 expiry writes the broadcast ONU-ID");
	CHECK(find_action(&rec, 0, ACT_LINK_FORCE_UP) < 0, "the link stays down from O6, no second write");

	/* A second TO2 (a stale timer) in O1 is a dash. */
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_TO2_EXPIRE, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O1 && rec.n == 0U, "TO2 expiry outside O6 does nothing");

	/* The light back: O1 => O2, and a full ranging. */
	rec_reset(&rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS_CLEAR, NULL);
	CHECK(fsm.state == ODI_GPON_STATE_O2, "the LOS clearing in O1 moves to O2");
	msg = ds_upstream_overhead();
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	msg = ds_assign_onu_id(TEST_ASSIGNED_ONU_ID + 1U, test_sn);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	msg = ds_ranging_time(TEST_ASSIGNED_ONU_ID + 1U, 0x00050001U);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O5 && fsm.onu_id == TEST_ASSIGNED_ONU_ID + 1U,
	      "re-ranged to O5 on the ONU-ID the OLT gave this time");
}

/* odi_gpon_fsm_line_event(): the LOS/LOF level against every state, the
 * table the line sampling of odi_gpon.c feeds the FSM through.
 */
static void test_line_event_levels(void)
{
	static const struct {
		enum odi_gpon_state state;
		int alarm;
		int fed;
		enum odi_gpon_event event;
	} rows[] = {
		{ ODI_GPON_STATE_O1, 1, 0, 0 },
		{ ODI_GPON_STATE_O1, 0, 1, ODI_GPON_EVENT_LOS_CLEAR },
		{ ODI_GPON_STATE_O2, 1, 1, ODI_GPON_EVENT_LOS },
		{ ODI_GPON_STATE_O2, 0, 0, 0 },
		{ ODI_GPON_STATE_O3, 1, 1, ODI_GPON_EVENT_LOS },
		{ ODI_GPON_STATE_O3, 0, 0, 0 },
		{ ODI_GPON_STATE_O4, 1, 1, ODI_GPON_EVENT_LOS },
		{ ODI_GPON_STATE_O4, 0, 0, 0 },
		{ ODI_GPON_STATE_O5, 1, 1, ODI_GPON_EVENT_LOS },
		{ ODI_GPON_STATE_O5, 0, 0, 0 },
		{ ODI_GPON_STATE_O6, 1, 0, 0 },
		{ ODI_GPON_STATE_O6, 0, 0, 0 },
		{ ODI_GPON_STATE_O7, 1, 0, 0 },
		{ ODI_GPON_STATE_O7, 0, 0, 0 },
	};
	struct odi_gpon_fsm fsm;
	enum odi_gpon_event ev;
	unsigned int i;
	char what[96];

	for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
		odi_gpon_fsm_init(&fsm);
		fsm.state = rows[i].state;
		ev = ODI_GPON_EVENT_ACTIVATE;
		snprintf(what, sizeof(what), "line level %d in O%d", rows[i].alarm, (int)rows[i].state);
		CHECK(odi_gpon_fsm_line_event(&fsm, rows[i].alarm, &ev) == rows[i].fed, what);
		if (rows[i].fed)
			CHECK(ev == rows[i].event, what);
	}
}

static void check_cause(enum odi_gpon_event ev, const struct odi_gpon_ploam *msg,
			const char *name, const char *side, const char *what)
{
	struct odi_gpon_fsm_cause c;

	odi_gpon_fsm_cause(ev, msg, &c);
	CHECK(c.name && strcmp(c.name, name) == 0, what);
	CHECK(c.side && strcmp(c.side, side) == 0, what);
}

static void test_transition_causes(void)
{
	struct odi_gpon_ploam msg;

	check_cause(ODI_GPON_EVENT_ACTIVATE, NULL, "activate", "local", "activate is local");
	check_cause(ODI_GPON_EVENT_DEACTIVATE, NULL, "deactivate", "local", "deactivate is local");
	check_cause(ODI_GPON_EVENT_TO1_EXPIRE, NULL, "to1_expired", "timer", "TO1 is a timer");
	check_cause(ODI_GPON_EVENT_TO2_EXPIRE, NULL, "to2_expired", "timer", "TO2 is a timer");
	check_cause(ODI_GPON_EVENT_NO_GRANTS, NULL, "no_grants", "timer", "no grants is a timer");
	check_cause(ODI_GPON_EVENT_LOS, NULL, "los", "line", "LOS is the line");
	check_cause(ODI_GPON_EVENT_LOS_CLEAR, NULL, "los_cleared", "line", "LOS clear is the line");
	check_cause(ODI_GPON_EVENT_PLOAM_RX, NULL, "ploam_unknown", "olt",
		    "a PLOAM that was not captured is still the OLT");

	msg = ds_upstream_overhead();
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "upstream_overhead", "olt", "Upstream_Overhead");
	msg = ds_assign_onu_id(TEST_ASSIGNED_ONU_ID, test_sn);
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "assign_onu_id", "olt", "Assign_ONU-ID");
	msg = ds_ranging_time(TEST_ASSIGNED_ONU_ID, 0x1234U);
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "ranging_time", "olt", "Ranging_Time");
	msg = ds_deactivate_onu_id(TEST_ASSIGNED_ONU_ID);
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "deactivate_onu_id", "olt", "Deactivate_ONU-ID");
	msg = ds_popup(ODI_GPON_ONU_ID_BROADCAST);
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "popup", "olt", "POPUP");
	msg = ds_disable_serial_number(ODI_GPON_DISABLE_SN_DISABLE, test_sn);
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "disable_serial_number", "olt",
		    "Disable_Serial_Number, disable");
	msg = ds_disable_serial_number(ODI_GPON_DISABLE_SN_ENABLE, test_sn);
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "enable_serial_number", "olt",
		    "Disable_Serial_Number, enable");
	msg = ds_disable_serial_number(ODI_GPON_DISABLE_SN_ENABLE_ALL, test_sn);
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "enable_all_serial_numbers", "olt",
		    "Disable_Serial_Number, enable all");
	msg.type = ODI_GPON_DS_DISABLE_SERIAL_NUMBER_VS;	/* code 0x0f still */
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "enable_serial_number", "olt",
		    "vendor-specific form, 0x0f is an enable for one ONU");
	msg.content[0] = 0x10U;
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "enable_serial_number", "olt",
		    "vendor-specific form, enable");
	msg.content[0] = 0x11U;
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "disable_serial_number", "olt",
		    "vendor-specific form, disable");
	msg.content[0] = 0xffU;
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "ploam_other", "olt",
		    "vendor-specific form, a code that does nothing");
	msg = ds_request_key(TEST_ASSIGNED_ONU_ID);
	check_cause(ODI_GPON_EVENT_PLOAM_RX, &msg, "ploam_other", "olt",
		    "a message that never moves the FSM");
}

/* G.984.3 9.2.3.4: a Ranging_Time with the protection path bit set carries
 * the protection path EqD. The FSM leaves O4 alone for it, writes no EqD,
 * and still takes the main path message that follows.
 */
static void test_ranging_protection_path_ignored(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;

	fsm_setup(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_ACTIVATE, NULL);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS_CLEAR, NULL);
	msg = ds_upstream_overhead();
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	msg = ds_assign_onu_id(TEST_ASSIGNED_ONU_ID, test_sn);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O4, "setup reaches O4 before the protection path test");

	rec_reset(&rec);
	msg = ds_ranging_time(TEST_ASSIGNED_ONU_ID, 0x00050001U);
	msg.content[0] = 1U;	/* protection path */
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O4, "a protection path Ranging_Time leaves the ONU in O4");
	CHECK(rec.n == 0U, "a protection path Ranging_Time produces no action at all (no EqD write)");

	msg = ds_ranging_time(TEST_ASSIGNED_ONU_ID, 0x00050001U);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	CHECK(fsm.state == ODI_GPON_STATE_O5, "the main path Ranging_Time that follows takes the ONU to O5");
	CHECK(find_action(&rec, 0, ACT_SET_EQD) >= 0, "the main path Ranging_Time writes the EqD");
}

/* G.984.3 9.2.3.1: the pre-assigned delay is handed to the leaf only when
 * the e flag is set, 0 otherwise.
 */
static void test_preassigned_delay_flag(void)
{
	struct odi_gpon_fsm fsm;
	struct recorder rec;
	struct odi_gpon_ploam msg;
	int i;

	fsm_setup(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_ACTIVATE, NULL);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS_CLEAR, NULL);
	msg = ds_upstream_overhead();	/* e=1, delay 0x0010 */
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	i = find_action(&rec, 0, ACT_SET_UPSTREAM_OVERHEAD);
	CHECK(i >= 0 && (rec.log[i].b >> 8) == 0x0010U, "e flag set: the pre-assigned delay reaches the leaf");

	fsm_setup(&fsm, &rec);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_ACTIVATE, NULL);
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_LOS_CLEAR, NULL);
	msg = ds_upstream_overhead();
	msg.content[7] = 0x00U;	/* e=0 */
	odi_gpon_fsm_handle_event(&fsm, &test_ops, &rec, ODI_GPON_EVENT_PLOAM_RX, &msg);
	i = find_action(&rec, 0, ACT_SET_UPSTREAM_OVERHEAD);
	CHECK(i >= 0 && (rec.log[i].b >> 8) == 0U, "e flag clear: the leaf gets a zero pre-assigned delay");
	CHECK(fsm.preassigned_delay == 0U, "e flag clear: a broadcast POPUP would restore a zero delay");
}

int main(void)
{
	test_wire_pack_unpack_roundtrip();
	test_ds_decoders();
	test_us_encoders();
	test_activation_scenario();
	test_to1_timeout_reverts();
	test_ranging_protection_path_ignored();
	test_preassigned_delay_flag();
	test_deactivate();
	test_disable_serial_number_to_o7_and_reenable();
	test_disable_forms_every_code_and_state();
	test_disable_forms_mixed();
	test_enable_all_serial_numbers();
	test_popup_to_o6_and_back();
	test_los_before_o5_falls_to_o1();
	test_to1_in_o4_discards_onu_id();
	test_los_in_o5_recovers_by_popup();
	test_to2_expiry_falls_to_o1_and_reranges();
	test_line_event_levels();
	test_request_key_two_fragments();
	test_request_password_three_copies();
	test_ring_masks_key();
	test_key_switching_time();
	test_transition_causes();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("odi_gpon_test: all checks passed\n");
	return 0;
}

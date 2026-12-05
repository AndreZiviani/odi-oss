/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_init_test.c -- host-side unit test for odi_init.c own
 * verb-bucket dispatch (odi_init_apply()), against STUB
 * odi_switch_sdkinit_verb()/odi_gpon_verb() definitions -- the real ones
 * pull in the whole switch/GPON driver (odi_switch_sdkinit_test.c and
 * odi_gpon_test.c already cover those directly); this test only checks
 * that odi_init.c routes each verb name to the right one of the
 * three buckets its own file header documents, and that a verb neither
 * bucket recognises AND that odi_switch_sdkinit_verb() refuses becomes
 * -ENOSYS rather than silently succeeding.
 */
#include <stdio.h>
#include <string.h>
#include <errno.h>

static int stub_sdkinit_calls;
static char stub_sdkinit_last[64];
static int stub_sdkinit_ret = -1; /* -ENOENT-shaped default: "no data" */

static int stub_gpon_calls;
static char stub_gpon_last_verb[64];
static char stub_gpon_last_arg[64];
static int stub_gpon_ret;

/* odi_init.c's own two #includes declare these; defining them here
 * before including the .c file (unity build, same posture as
 * odi_gpon_irq_test.c) is what makes this a link, not a redeclaration
 * conflict -- odi_init.c never defines them itself.
 */
int odi_switch_sdkinit_verb(const char *verb)
{
	stub_sdkinit_calls++;
	strncpy(stub_sdkinit_last, verb, sizeof(stub_sdkinit_last) - 1);
	return stub_sdkinit_ret;
}

int odi_gpon_verb(const char *verb, const char *arg)
{
	stub_gpon_calls++;
	strncpy(stub_gpon_last_verb, verb, sizeof(stub_gpon_last_verb) - 1);
	stub_gpon_last_arg[0] = 0;
	if (arg)
		strncpy(stub_gpon_last_arg, arg, sizeof(stub_gpon_last_arg) - 1);
	return stub_gpon_ret;
}

static int stub_epon_calls;
static char stub_epon_last_verb[64];
static char stub_epon_last_arg[64];
static int stub_epon_ret;

int odi_epon_verb(const char *verb, const char *arg)
{
	stub_epon_calls++;
	strncpy(stub_epon_last_verb, verb, sizeof(stub_epon_last_verb) - 1);
	stub_epon_last_arg[0] = 0;
	if (arg)
		strncpy(stub_epon_last_arg, arg, sizeof(stub_epon_last_arg) - 1);
	return stub_epon_ret;
}

static int stub_optics_calls;
static int stub_laser_calls;
static const char *stub_laser_last_arg;

int odi_board_laser(const char *arg)
{
	stub_laser_last_arg = arg;
	stub_laser_calls++;
	return 0;
}

int odi_board_optics(void)
{
	stub_optics_calls++;
	return 0;
}

#include "../kernel/extra/drivers/net/ethernet/odi/odi_init.c"

static int failures;
#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

static void reset(void)
{
	stub_sdkinit_calls = 0;
	stub_sdkinit_last[0] = 0;
	stub_sdkinit_ret = -1;
	stub_gpon_calls = 0;
	stub_gpon_last_verb[0] = 0;
	stub_gpon_last_arg[0] = 0;
	stub_gpon_ret = 0;
	stub_epon_calls = 0;
	stub_epon_last_verb[0] = 0;
	stub_epon_last_arg[0] = 0;
	stub_epon_ret = 0;
	odi_init_pon = ODI_INIT_PON_NONE;
}

int main(void)
{
	int rc;

	/* intr/irq: documented no-op, neither stub called. */
	reset();
	rc = odi_init_apply("intr", NULL);
	CHECK(rc == 0, "intr returns 0");
	CHECK(stub_sdkinit_calls == 0 && stub_gpon_calls == 0, "intr calls neither stub");

	reset();
	rc = odi_init_apply("irq", NULL);
	CHECK(rc == 0, "irq returns 0");
	CHECK(stub_sdkinit_calls == 0 && stub_gpon_calls == 0, "irq calls neither stub");

	/* optics: the board function, neither replay. */
	reset();
	stub_optics_calls = 0;
	rc = odi_init_apply("optics", NULL);
	CHECK(rc == 0 && stub_optics_calls == 1, "optics calls odi_board_optics() once");
	rc = odi_init_apply("laser", "unverified");
	CHECK(rc == 0 && stub_laser_calls == 1 && stub_optics_calls == 1 && stub_laser_last_arg &&
	      !strcmp(stub_laser_last_arg, "unverified"), "laser calls odi_board_laser() with its argument");
	CHECK(stub_sdkinit_calls == 0 && stub_gpon_calls == 0, "optics calls neither replay");

	/* Every PON-step verb routes to odi_gpon_verb(), arg passed through. */
	{
		static const char *const gpon_verbs[] = {
			"gpondrv", "gpondev", "gponsn", "gponpw", "gpondg", "gponkeep", "gponhold",
			"gponact", "gpondeact", "gponstat",
		};
		unsigned int i;

		for (i = 0; i < sizeof(gpon_verbs) / sizeof(gpon_verbs[0]); i++) {
			reset();
			stub_gpon_ret = 0;
			rc = odi_init_apply(gpon_verbs[i], "argtext");
			CHECK(rc == 0, "gpon verb returns the stub's ret");
			CHECK(stub_gpon_calls == 1, "gpon verb calls odi_gpon_verb once");
			CHECK(stub_sdkinit_calls == 0, "gpon verb never calls odi_switch_sdkinit_verb");
			CHECK(!strcmp(stub_gpon_last_verb, gpon_verbs[i]), "gpon verb name passed through");
			CHECK(!strcmp(stub_gpon_last_arg, "argtext"), "gpon verb arg passed through");
		}
	}

	/* A negative odi_gpon_verb() return is passed straight back. */
	reset();
	stub_gpon_ret = -EIO;
	rc = odi_init_apply("gponact", NULL);
	CHECK(rc == -EIO, "gpon verb failure code passed through");

	/* Every switch-table / PON-step-sharing-the-node verb routes to
	 * odi_switch_sdkinit_verb(); a 0 return there becomes 0 here. */
	{
		static const char *const replay_verbs[] = {
			"switch", "svlan", "stp", "oam", "acl", "qos", "sec",
			"rate", "classify", "stat", "trunk", "l2", "vlan",
			"port", "mirror", "cpu", "rldp", "trap", "gpio",
			"time", "ponmac", "i2c", "i2cen", "gpon", "rxsd",
		};
		unsigned int i;

		for (i = 0; i < sizeof(replay_verbs) / sizeof(replay_verbs[0]); i++) {
			reset();
			stub_sdkinit_ret = 0;
			rc = odi_init_apply(replay_verbs[i], NULL);
			CHECK(rc == 0, "replay verb returns 0 on replayed data");
			CHECK(stub_sdkinit_calls == 1, "replay verb calls odi_switch_sdkinit_verb once");
			CHECK(stub_gpon_calls == 0, "replay verb never calls odi_gpon_verb");
			CHECK(!strcmp(stub_sdkinit_last, replay_verbs[i]), "replay verb name passed through");
		}
	}

	/* No vendor fallback: a verb odi_switch_sdkinit_verb() refuses (no
	 * data this boot, or an outright unknown name) is -ENOSYS, never a
	 * silent success. */
	reset();
	stub_sdkinit_ret = -1;
	rc = odi_init_apply("switch", NULL);
	CHECK(rc == -ENOSYS, "no replay data -> -ENOSYS, no vendor fallback exists");

	reset();
	stub_sdkinit_ret = -1;
	rc = odi_init_apply("nonsense_verb", NULL);
	CHECK(rc == -ENOSYS, "unknown verb name -> -ENOSYS the same way");

	/* Every EPON verb routes to odi_epon_verb(), arg passed through. */
	{
		static const char *const epon_verbs[] = {
			"epon", "eponsw", "eponact", "epondeact", "epondg", "epondata", "eponstat",
		};
		unsigned int i;

		for (i = 0; i < sizeof(epon_verbs) / sizeof(epon_verbs[0]); i++) {
			reset();
			rc = odi_init_apply(epon_verbs[i], "1");
			CHECK(rc == 0, "epon verb returns the stub's ret");
			CHECK(stub_epon_calls == 1, "epon verb calls odi_epon_verb once");
			CHECK(stub_sdkinit_calls == 0 && stub_gpon_calls == 0,
			      "epon verb calls nothing else");
			CHECK(!strcmp(stub_epon_last_verb, epon_verbs[i]), "epon verb name passed through");
			CHECK(!strcmp(stub_epon_last_arg, "1"), "epon verb arg passed through");
		}
		reset();
		stub_epon_ret = -EPERM;
		rc = odi_init_apply("eponact", NULL);
		CHECK(rc == -EPERM, "epon verb failure code passed through");
	}

	/* One PON mode a boot: after the GPON mode set no EPON verb runs. */
	reset();
	stub_sdkinit_ret = 0;
	CHECK(odi_init_apply("gpon", NULL) == 0, "the GPON mode set runs");
	CHECK(odi_init_apply("epon", NULL) == -EBUSY, "epon is refused after gpon");
	CHECK(odi_init_apply("eponact", NULL) == -EBUSY, "and so is every EPON verb");
	CHECK(stub_epon_calls == 0, "none of them reached odi_epon_verb");
	CHECK(odi_init_apply("gponact", NULL) == 0 && stub_gpon_calls == 1,
	      "the GPON verbs still run");

	/* And after the EPON mode set neither the GPON mode set nor a GPON verb. */
	reset();
	stub_sdkinit_ret = 0;
	CHECK(odi_init_apply("epon", NULL) == 0, "the EPON mode set runs");
	CHECK(odi_init_apply("gpon", NULL) == -EBUSY, "gpon is refused after epon");
	CHECK(stub_sdkinit_calls == 0, "its replay never ran");
	CHECK(odi_init_apply("gponact", NULL) == -EBUSY && stub_gpon_calls == 0,
	      "and so is every GPON verb");
	CHECK(odi_init_apply("rxsd", NULL) == 0 && stub_sdkinit_calls == 1,
	      "the other sdkinit verbs still run");
	CHECK(odi_init_apply("eponsw", NULL) == 0, "the EPON verbs still run");

	/* A mode set that failed decides nothing. */
	reset();
	stub_epon_ret = -ENOENT;
	CHECK(odi_init_apply("epon", NULL) == -ENOENT, "a failed EPON mode set says so");
	stub_sdkinit_ret = 0;
	CHECK(odi_init_apply("gpon", NULL) == 0, "and leaves the GPON one free to run");
	reset();
	stub_sdkinit_ret = -1;
	CHECK(odi_init_apply("gpon", NULL) == -ENOSYS, "a GPON mode set with no data is -ENOSYS");
	CHECK(odi_init_apply("epon", NULL) == 0, "and leaves the EPON one free to run");

	if (failures)
		fprintf(stderr, "%d check(s) failed\n", failures);
	else
		printf("ok\n");
	return failures ? 1 : 0;
}

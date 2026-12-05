/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_switch_epon_platform_test.c -- the switch settings of an EPON boot
 * (odi_switch_init_platform_epon(), odi_switch_init_epon_flood()) against
 * the register mock: which of the GPON platform steps run and which do
 * not, the isolation masks with the PON port left open toward the CPU for
 * the OAM trap, and the flood mask.
 */
#include <stdio.h>
#include <string.h>

#include "odi_switch_unity.h"

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

#define PON	2U
#define CPU	3U
#define ISOLATION_WORD	0x27004U	/* ports 2 and 3 */

static uint32_t reg(uint32_t off) { return odi_mock.regs[odi_mock_slot(off)]; }
static void set_reg(uint32_t off, uint32_t v) { odi_mock.regs[odi_mock_slot(off)] = v; }

static uint32_t iso_mask(uint32_t port)
{
	return (reg(0x27000U + 4U * (port / 2U)) >> (11U * (port % 2U))) & 0x7ffU;
}

static unsigned int writes_to(uint32_t off)
{
	unsigned int i, n = 0;

	for (i = 0; i < odi_mock.log_n; i++)
		if (odi_mock.log[i].kind == 'W' && odi_mock.log[i].addr == off)
			n++;
	return n;
}

static unsigned int table_writes(void)
{
	unsigned int i, n = 0;

	for (i = 0; i < odi_mock.log_n; i++)
		if (odi_mock.log[i].kind == 'T')
			n++;
	return n;
}

static void fresh(void)
{
	odi_mock_reset();
	odi_mock_port_isolation_reset_state();
	odi_mock_flood_boot_state();
	odi_sw_pon_isolate = true;
	odi_sw_pon_trap_open = false;
	odi_sw_host_pause = false;
}

static void test_platform(void)
{
	fresh();
	set_reg(ODI_SW_L2_LOOKUP_SETUP_OFF, 0xffffffffU);
	set_reg(0x1106cU, 0x5U);	/* the L3 engine left on by whatever ran before */
	odi_sw_pon_trap_open = true;
	mutex_lock(&odi_switch_lock);
	odi_switch_init_platform_epon();
	mutex_unlock(&odi_switch_lock);

	/* What runs. */
	CHECK((reg(ODI_SW_ACL_PORT_ENABLE_OFF) & 0x5U) == 0x5U, "ACL ingress on for the UNI and PON ports");
	CHECK(reg(0x1106cU) == 0x4U, "the L3 engine is turned off");
	CHECK(ODI_SW_L2_LOOKUP_SETUP_CAM_OFF_SET(reg(ODI_SW_L2_LOOKUP_SETUP_OFF), 1) == 0xffffffffU &&
	      reg(ODI_SW_L2_LOOKUP_SETUP_OFF) != 0xffffffffU, "the L2 CAM is on, the rest of the word kept");
	CHECK(table_writes() > 0, "the ACL tables are cleaned");

	/* What does not: the data path is the table's, not the GPON steps'. */
	CHECK(writes_to(ODI_SW_CLASSIFY_SETUP_OFF) == 0, "no classify step");
	CHECK(writes_to(ODI_SW_VLAN_SETUP_OFF) == 0, "no vlan and no reserved vid step");
	CHECK(writes_to(ODI_SW_SVLAN_SETUP_OFF) == 0, "no S-VLAN set-up either");
	CHECK(writes_to(ODI_SW_PORT_VLAN_INDEX(0)) == 0, "no PVID write");

	/* Isolation with the trap left open: the PON port still reaches the
	 * CPU, the CPU port does not reach the PON by lookup. */
	CHECK(iso_mask(PON) == 0x7ffU, "the PON port keeps the CPU side");
	CHECK(iso_mask(CPU) == 0x7fbU, "the CPU port loses the PON");
	CHECK(reg(ISOLATION_WORD) == 0x003fdfffU, "one word: 0x003fffff becomes 0x003fdfff");
	CHECK(writes_to(ISOLATION_WORD) == 1, "in one write");
	CHECK(odi_mock_locks_idle(), "no lock left held");
}

static void test_isolation_modes(void)
{
	/* The GPON boot is as it was: both halves. */
	fresh();
	mutex_lock(&odi_switch_lock);
	odi_sw_pon_isolate_apply();
	mutex_unlock(&odi_switch_lock);
	CHECK(reg(ISOLATION_WORD) == 0x003fd807U, "GPON: the PON port never reaches the CPU");

	/* An EPON boot after it, on the same word: the PON half opens again. */
	odi_sw_pon_trap_open = true;
	mutex_lock(&odi_switch_lock);
	odi_sw_pon_isolate_apply();
	mutex_unlock(&odi_switch_lock);
	CHECK(reg(ISOLATION_WORD) == 0x003fdfffU, "EPON: the PON half is open, the CPU half is not");

	/* odi_switch.pon_isolate=N opens both, whatever the PON is. */
	odi_sw_pon_isolate = false;
	mutex_lock(&odi_switch_lock);
	odi_sw_pon_isolate_apply();
	mutex_unlock(&odi_switch_lock);
	CHECK(reg(ISOLATION_WORD) == 0x003fffffU, "isolation off: all open");
	odi_sw_pon_isolate = true;
	mutex_lock(&odi_switch_lock);
	odi_sw_pon_isolate_apply();
	odi_sw_pon_isolate_apply();
	mutex_unlock(&odi_switch_lock);
	CHECK(reg(ISOLATION_WORD) == 0x003fdfffU, "and on again, applied twice: the same word");
}

static void test_flood(void)
{
	fresh();
	set_reg(ODI_SW_FLOOD_UNKN_MCAST_PORTS_BASE, 0xfU);	/* as the SDK init leaves it */
	set_reg(0x1c020U, 0xfU);
	set_reg(0x1c028U, 0xfU);
	mutex_lock(&odi_switch_lock);
	odi_switch_init_epon_flood();
	mutex_unlock(&odi_switch_lock);
	CHECK(reg(ODI_SW_FLOOD_UNKN_MCAST_PORTS_BASE) == 0x7U, "unknown multicast is not flooded to the CPU");
	CHECK(reg(0x1c020U) == 0xfU, "broadcast still is");
	CHECK(reg(0x1c028U) == 0xfU, "and unknown unicast");
	CHECK(odi_mock.log_n == 1, "one write");
}

int main(void)
{
	test_platform();
	test_isolation_modes();
	test_flood();
	if (failures) {
		fprintf(stderr, "odi_switch_epon_platform_test: %d FAILED\n", failures);
		return 1;
	}
	printf("odi_switch_epon_platform_test: ok\n");
	return 0;
}

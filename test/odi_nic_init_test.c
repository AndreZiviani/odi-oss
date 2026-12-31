/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_nic_init_test.c -- every NIC register write odi_nic.c makes to bring
 * the NIC up, in order (the clock-gate cycle of odi_reset_hw(), a write
 * outside the NIC block, is a stub). odi_init_hw() and what it calls, and odi_start_hw(), are
 * the driver text (cut out by the .sh); the MMIO accessors record. The NIC
 * carries the management path, so a change here is one to try on a stick
 * with a way back.
 */
#include <stdint.h>
#include <stdio.h>

#include "../kernel/extra/drivers/net/ethernet/odi/odi_nic_hw.h"

typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;

struct net_device { u8 dev_addr[6]; };
static struct { u32 rx_ring_dma, tx_ring_dma; } odi = { 0x01000000U, 0x02000000U };

struct write { unsigned int width, off; u32 val; };
static struct write got[64];
static unsigned int ngot;

static void put(unsigned int width, u32 off, u32 val)
{
	if (ngot < sizeof(got) / sizeof(got[0]))
		got[ngot] = (struct write){ width, off, val };
	ngot++;
}

static void odi_w32(u32 off, u32 val) { put(32, off, val); }
static void odi_w16(u32 off, u16 val) { put(16, off, val); }
static void odi_w8(u32 off, u8 val) { put(8, off, val); }
static u8 odi_r8(u32 off) { return off == ODI_NIC_MSR ? 0x10 : 0; }
static void odi_reset_hw(void) { }
static u32 get_unaligned_be32(const u8 *p)
{
	return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}
#define DRV_NAME "odi_nic"
#define pr_info(...) ((void)0)

#include "odi_init_hw_mac.inc"
#include "odi_init_hw_rings.inc"
#include "odi_set_station.inc"
#include "odi_init_hw_rx.inc"
#include "odi_init_hw.inc"
#include "odi_start_hw.inc"

static const struct write want[] = {
	{ 8, 0x3b, 0x0a },
	{ 16, 0x3e, 0xffff },
	{ 32, 0xd8, 0xffffffff },
	{ 32, 0xd0, 0 },
	{ 32, 0x40, 0x0c00 },
	{ 32, 0x48, 0 },
	{ 32, 0x48, 0x901eff04 },
	{ 32, 0x50, 0x4000 },
	{ 32, 0x1300, 0x02000000 },	/* the TX ring */
	{ 32, 0x1304, 0 },
	{ 32, 0x13f0, 0x01000000 },	/* RX ring 1 */
	{ 8, 0x13f6, 63 },
	{ 8, 0x13f7, 0 },
	{ 8, 0x1431, 16 },
	{ 8, 0x1432, 48 },
	{ 8, 0x1430, 63 },
	{ 32, 0x13fc, 0 },
	{ 8, 0x58, 0xf0 },
	{ 32, 0x00, 0x02000000 },	/* the station address */
	{ 32, 0x04, 0x00010000 },
	{ 32, 0x4c, 0x20000000 },
	{ 32, 0x1370, 0x65432100 },
	{ 32, 0x1374, 0x65432100 },
	{ 32, 0x1378, 0x65432100 },
	{ 32, 0x137c, 0x65432100 },
	{ 32, 0x1380, 0x65432100 },
	{ 32, 0x1384, 0x65432100 },
	{ 32, 0x08, 0xffffffff },
	{ 32, 0x0c, 0xffffffff },
	{ 32, 0x44, 0x0f },
	{ 16, 0x3c, 0x75 },
	{ 32, 0x1438, 0x30010001 },	/* bit 25, multi-ring RX, clear */
	{ 32, 0x1434, 0xd059f130 },	/* the stock word + early TX, or a frame over 1806 bytes jams the ring */
};

int main(void)
{
	struct net_device dev = { { 0x02, 0, 0, 0, 0, 0x01 } };
	unsigned int i, n = sizeof(want) / sizeof(want[0]), bad = 0;

	odi_init_hw(&dev);
	odi_start_hw();
	if (ngot != n) {
		fprintf(stderr, "FAIL: %u register writes, expected %u\n", ngot, n);
		bad++;
	}
	for (i = 0; i < n && i < ngot; i++)
		if (got[i].width != want[i].width || got[i].off != want[i].off ||
		    got[i].val != want[i].val) {
			fprintf(stderr, "FAIL: write %u: w%u 0x%04x = 0x%08x, expected w%u 0x%04x = 0x%08x\n",
				i, got[i].width, got[i].off, got[i].val,
				want[i].width, want[i].off, want[i].val);
			bad++;
		}
	if (bad)
		return 1;
	printf("odi_nic_init_test: ok\n");
	return 0;
}

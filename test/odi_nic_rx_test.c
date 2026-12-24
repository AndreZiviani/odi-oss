/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_nic_rx_test.c -- the RX path and the error counters of odi_nic.c.
 * odi_rx_ring(), odi_mib_fold_locked(), odi_mib_fold() and
 * odi_ndo_get_stats64() are the driver text (cut out by the .sh); the kernel
 * calls around them are stubs that count what happened.
 *
 * Covers: a good frame reaches the stack; a frame with a DMA error is
 * dropped and counted, never reaches a hook or the stack, and its buffer
 * goes back to the hardware as it was. The 16-bit hardware counters are
 * summed across a wrap, show on eth0 alone in their own netdev statistic,
 * and are not read with the hardware down.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../kernel/extra/drivers/net/ethernet/odi/odi_nic_hw.h"

typedef uint32_t u32;
typedef uint16_t u16;
typedef uintptr_t dma_addr_t;

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

struct device { int x; };
static struct { struct device dev; } pdev, *odi_pdev = &pdev;
struct rtnl_link_stats64 {
	unsigned long rx_packets, rx_bytes, rx_errors, rx_dropped, rx_length_errors,
		      rx_fifo_errors, rx_frame_errors, rx_missed_errors, tx_errors,
		      tx_aborted_errors, tx_fifo_errors;
};
struct net_device {
	struct rtnl_link_stats64 stats;
};
struct sk_buff {
	struct net_device *dev;
	unsigned short protocol;
	unsigned char data[ODI_NIC_RX_BUF_SIZE];
};

#define ETH_HLEN 14
#define ETH_FCS_LEN 4
#define DEPTH 4
enum { ODI_RXR_DATA, ODI_RXR_OMCI, ODI_RXR_NUM };
struct odi_rxr {
	struct odi_rx_desc *desc;
	struct sk_buff **skb;
	unsigned int depth, head;
	u32 taken;
};

static struct {
	struct odi_rxr rx[ODI_RXR_NUM];
	u32 rx_taken, rx_pon, rx_pon_dropped, rx_split_dropped, rx_dma_errors, rx2_other;
	u32 mib[ODI_NIC_MIB_NUM];
	u16 mib_last[ODI_NIC_MIB_NUM];
	int lock;
	_Bool tx_up;
	struct { struct net_device *dev; } ports[1];
} odi;

static u16 regs[0x40];
static u16 odi_r16(u32 off) { return regs[off]; }
#define spin_lock_irqsave(l, f) ((void)(l), (f) = 0)
#define spin_unlock_irqrestore(l, f) ((void)(l), (void)(f))
#define netdev_stats_to_stats64(s, d) (*(s) = *(d))

#define ODI_PORT_CATCHALL 99
static struct net_device eth0;
static struct net_device *odi_dev_for_port(unsigned int port) { (void)port; return &eth0; }

static _Bool odi_nic_debug;
static unsigned int odi_rx_log_count;
#define DRV_NAME "odi_nic"
#define DMA_FROM_DEVICE 0
#define pr_info(...) ((void)0)
#define pr_warn_once(...) ((void)0)
#define dev_alloc_skb(n) calloc(1, sizeof(struct sk_buff))
#define dev_kfree_skb(s) free(s)
#define dma_map_single(d, p, n, dir) ((void)(d), (dma_addr_t)(p))
#define dma_mapping_error(d, a) 0
#define dma_unmap_single(d, a, n, dir) ((void)0)
#define skb_reserve(s, n) ((void)(s))
#define skb_put(s, n) ((void)(s))
#define eth_type_trans(s, d) 0
#define odi_dma_wmb() ((void)0)
#define odi_rx_cpu_idx_update(r) ((void)(r))

static int hooked, delivered;
static int odi_dispatch_rxhooks(const struct odi_rx_desc *d, unsigned int port, struct sk_buff *skb)
{
	(void)d; (void)port; (void)skb;
	hooked++;
	return 0;
}
static void netif_receive_skb(struct sk_buff *skb)
{
	delivered++;
	free(skb);
}

#include "odi_rx_ring.inc"
#include "odi_mib_fold_locked.inc"
#include "odi_mib_fold.inc"
#include "odi_ndo_get_stats64.inc"

/* Every counter at its own offset, the values apart so a swap shows. */
static void set_regs(u16 base)
{
	unsigned int i;

	for (i = 0; i < ODI_NIC_MIB_NUM; i++)
		regs[odi_nic_mib_off[i]] = (u16)(base + i);
}

static void test_counters(void)
{
	static struct net_device other;
	struct rtnl_link_stats64 s;
	unsigned int i;

	odi.ports[0].dev = &eth0;
	memset(&eth0.stats, 0, sizeof(eth0.stats));
	eth0.stats.rx_errors = 100;

	set_regs(0xfff0);
	for (i = 0; i < ODI_NIC_MIB_NUM; i++)
		odi.mib_last[i] = regs[odi_nic_mib_off[i]];
	/* 0x20 more on each, across the 16-bit wrap. */
	set_regs(0x0010);

	odi_ndo_get_stats64(&eth0, &s);
	CHECK(s.rx_errors == 100, "hardware down: the counters are not read");

	odi.tx_up = 1;
	odi_ndo_get_stats64(&eth0, &s);
	CHECK(s.tx_errors == 0x20 && s.rx_errors == 100 + 0x20 && s.rx_fifo_errors == 0x20 &&
	      s.rx_frame_errors == 0x20 && s.tx_aborted_errors == 0x20 && s.tx_fifo_errors == 0x20 &&
	      s.rx_missed_errors == 0x20, "each counter in its statistic, summed across the wrap");
	regs[0x16] += 3;
	regs[0x18] += 5;
	odi_ndo_get_stats64(&eth0, &s);
	CHECK(s.rx_errors == 100 + 0x23 && s.rx_fifo_errors == 0x25 && s.tx_errors == 0x20,
	      "a second read adds only what is new");
	odi_ndo_get_stats64(&other, &s);
	CHECK(s.rx_errors == 0 && s.tx_errors == 0 && s.rx_missed_errors == 0,
	      "another device has no hardware counters");
}

static struct odi_rx_desc desc[DEPTH];
static struct sk_buff *skbs[DEPTH];

/* One 64-byte frame in the next descriptor, the given opts1 bits added. */
static unsigned int arrive(uint32_t bits)
{
	struct odi_rxr *r = &odi.rx[ODI_RXR_DATA];
	unsigned int i = r->head;

	desc[i].opts1 = ODI_RXD_FIRST | ODI_RXD_LAST | bits | 64U;
	return i;
}

int main(void)
{
	struct odi_rxr *r = &odi.rx[ODI_RXR_DATA];
	struct sk_buff *held;
	uint32_t addr;
	unsigned int i;

	for (i = 0; i < DEPTH; i++) {
		skbs[i] = dev_alloc_skb(0);
		desc[i].addr = (uint32_t)(uintptr_t)skbs[i]->data;
		desc[i].opts1 = ODI_RXD_HW;
	}
	r->desc = desc;
	r->skb = skbs;
	r->depth = DEPTH;

	arrive(0);
	CHECK(odi_rx_ring(ODI_RXR_DATA, DEPTH) == 1, "one frame taken");
	CHECK(delivered == 1 && eth0.stats.rx_packets == 1, "a good frame reaches the stack");

	hooked = delivered = 0;
	i = arrive(ODI_RXD_BIT24);
	held = skbs[i];
	addr = desc[i].addr;
	CHECK(odi_rx_ring(ODI_RXR_DATA, DEPTH) == 1, "the DMA error descriptor is taken");
	CHECK(!hooked && !delivered, "a DMA error frame reaches no hook and no stack");
	CHECK(odi.rx_dma_errors == 1 && eth0.stats.rx_errors == 1 && eth0.stats.rx_fifo_errors == 1,
	      "a DMA error is counted");
	CHECK(eth0.stats.rx_packets == 1, "and not as a received packet");
	CHECK(skbs[i] == held && desc[i].addr == addr, "the same buffer stays in the ring");
	CHECK(desc[i].opts1 == ODI_RXD_HANDOFF(0), "and goes back to the hardware");

	for (i = 0; i < DEPTH; i++)
		free(skbs[i]);
	test_counters();
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("odi_nic_rx_test: ok\n");
	return 0;
}

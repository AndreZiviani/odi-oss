/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_nic_rx_test.c -- the RX path of odi_nic.c. odi_rx_ring() is the
 * driver text (cut out by the .sh); the kernel calls around it are stubs
 * that count what happened.
 *
 * Covers: a good frame reaches the stack; a frame with a DMA error is
 * dropped and counted, never reaches a hook or the stack, and its buffer
 * goes back to the hardware as it was.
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
struct net_device {
	struct {
		unsigned long rx_packets, rx_bytes, rx_errors, rx_dropped,
			      rx_length_errors, rx_fifo_errors;
	} stats;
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
} odi;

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
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("odi_nic_rx_test: ok\n");
	return 0;
}

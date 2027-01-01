/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_nic_rx_test.c -- the RX path and the error counters of odi_nic.c.
 * odi_rx(), odi_mib_fold_locked(), odi_mib_fold(), odi_poll(),
 * odi_ndo_open() and odi_ndo_get_stats64() are the driver text (cut out by
 * the .sh); the kernel calls around them are stubs that count what happened.
 *
 * Covers: a good frame reaches the stack; a frame with a DMA error is
 * dropped and counted, never reaches a hook or the stack, and its buffer
 * goes back to the hardware as it was. An Ethernet frame is handed on without
 * its FCS, an OMCI frame whole. The 16-bit hardware counters are
 * summed across a wrap, show on eth0 alone in their own netdev statistic,
 * and are not read with the hardware down. The poll sums them once a jiffy,
 * and the first open does not count what the registers already hold.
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
	const char *name;
};
struct sk_buff {
	struct net_device *dev;
	unsigned short protocol;
	unsigned char data[ODI_NIC_RX_BUF_SIZE];
};

#define ETH_HLEN 14
#define ETH_FCS_LEN 4
#define DEPTH ODI_RX_RING_DEPTH
static struct {
	struct odi_rx_desc *rx_ring;
	struct sk_buff **rx_skb;
	unsigned int rx_head;
	u32 rx_taken, rx_pon, rx_pon_dropped, rx_split_dropped, rx_dma_errors;
	u32 mib[ODI_NIC_MIB_NUM];
	u16 mib_last[ODI_NIC_MIB_NUM];
	int lock;
	_Bool tx_up;
	struct { struct net_device *dev; } ports[1];
	/* What odi_poll() and odi_ndo_open() touch besides. */
	unsigned long mib_jiffy;
	unsigned int napi_polls, irq_entries, tok_irqs, tok_work, tok_idle, backstop_reclaims;
	unsigned int tok_seen_queued, tx_queued, tx_tail, tx_reclaim;
	int irq_requested, irq_storm_tripped;
	struct { int count; } irq_storm;
	struct net_device *napi_dev;
	int napi;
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
static char info[256];	/* the last pr_info() line */
#define pr_info(...) ((void)snprintf(info, sizeof(info), __VA_ARGS__))
#define pr_warn_once(...) ((void)0)
#define dev_alloc_skb(n) calloc(1, sizeof(struct sk_buff))
#define dev_kfree_skb(s) free(s)
#define dma_map_single(d, p, n, dir) ((void)(d), (dma_addr_t)(p))
#define dma_mapping_error(d, a) 0
#define dma_unmap_single(d, a, n, dir) ((void)0)
#define skb_reserve(s, n) ((void)(s))
static unsigned int put_len;	/* bytes of the last frame handed on */
#define skb_put(s, n) ((void)(s), put_len = (n))
#define eth_type_trans(s, d) 0
#define odi_dma_wmb() ((void)0)
#define odi_rx_cpu_idx_update() ((void)0)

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

static unsigned long jiffies;
struct napi_struct { int x; };
#define odi_tx_reclaim() ((void)0)
#define napi_complete(n) ((void)(n))
#define odi_w16(a, v) ((void)0)

/* odi_nic_report() reads registers of every width and logs one line. */
static u32 odi_r32(u32 off) { return off == ODI_NIC_RUN ? ODI_NIC_RUN_VAL : 0; }
static uint8_t odi_r8(u32 off) { (void)off; return 0; }
static char report[1024];
#define pr_emerg(...) snprintf(report, sizeof(report), __VA_ARGS__)

static int open_count, odi_irq_log_count;
#define odi_open_count open_count
#define atomic_read(v) (*(v))
#define atomic_inc_return(v) (++*(v))
#define atomic_dec(v) (--*(v))
#define ODI_NIC_IRQ_NUM 7
#define IRQF_SHARED 0
#define pr_err(...) ((void)0)
#define odi_rings_alloc(d) ((void)(d), 0)
#define odi_rings_free(d) ((void)(d))
#define odi_init_hw(d) ((void)(d))
#define request_irq(i, h, f, n, p) 0
#define napi_enable(n) ((void)(n))
#define odi_start_hw() ((void)0)
#define schedule_delayed_work(w, t) ((void)(w))
#define msecs_to_jiffies(t) (t)
#define netif_carrier_on(d) ((void)(d))
#define netif_start_queue(d) ((void)(d))
#define READ_ONCE(x) (x)

#include "odi_rx.inc"
#include "odi_mib_fold_locked.inc"
#include "odi_mib_fold.inc"
#include "odi_ndo_get_stats64.inc"
#include "odi_poll.inc"
#include "odi_ndo_open.inc"
#include "odi_nic_report.inc"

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
	/* Across the 16-bit wrap, each register by its offset and with an
	 * amount of its own, so a swap shows. */
	regs[0x14] += 0x21;	/* transmit errors */
	regs[0x16] += 0x22;	/* receive errors */
	regs[0x18] += 0x23;	/* missed, FIFO full */
	regs[0x1A] += 0x24;	/* frame alignment */
	regs[0x26] += 0x25;	/* transmit aborts */
	regs[0x28] += 0x26;	/* transmit underruns */
	regs[ODI_NIC_RX_NO_DESC_CNT] += 0x27;

	odi_ndo_get_stats64(&eth0, &s);
	CHECK(s.rx_errors == 100, "hardware down: the counters are not read");

	odi.tx_up = 1;
	odi_ndo_get_stats64(&eth0, &s);
	CHECK(s.tx_errors == 0x21 && s.rx_errors == 100 + 0x22 && s.rx_fifo_errors == 0x23 &&
	      s.rx_frame_errors == 0x24 && s.tx_aborted_errors == 0x25 && s.tx_fifo_errors == 0x26 &&
	      s.rx_missed_errors == 0x27, "each counter in its statistic, summed across the wrap");
	regs[0x16] += 3;
	regs[0x18] += 5;
	odi_ndo_get_stats64(&eth0, &s);
	CHECK(s.rx_errors == 100 + 0x25 && s.rx_fifo_errors == 0x28 && s.tx_errors == 0x21,
	      "a second read adds only what is new");
	odi_ndo_get_stats64(&other, &s);
	CHECK(s.rx_errors == 0 && s.tx_errors == 0 && s.rx_missed_errors == 0,
	      "another device has no hardware counters");
}

/* The poll folds by itself, at most once a jiffy: with nothing reading the
 * statistics the 16-bit registers would wrap unseen.
 */
static void test_poll_fold(void)
{
	struct napi_struct napi = { 0 };
	u32 was = odi.mib[ODI_NIC_MIB_RX_NO_DESC];

	jiffies = 1000;
	regs[ODI_NIC_RX_NO_DESC_CNT] += 7;
	odi_poll(&napi, 0);
	CHECK(odi.mib[ODI_NIC_MIB_RX_NO_DESC] == was + 7, "a poll sums the counters");
	regs[ODI_NIC_RX_NO_DESC_CNT] += 2;
	odi_poll(&napi, 0);
	CHECK(odi.mib[ODI_NIC_MIB_RX_NO_DESC] == was + 7, "once a jiffy only");
	jiffies++;
	odi_poll(&napi, 0);
	CHECK(odi.mib[ODI_NIC_MIB_RX_NO_DESC] == was + 9, "and again in the next one");
}

/* A reopen: the registers hold something else than at the last stop, and
 * none of it is counted.
 */
static void test_open_baseline(void)
{
	static struct net_device dev = { .name = "eth0" };
	u32 was[ODI_NIC_MIB_NUM];
	unsigned int i;

	odi.tx_up = 0;
	memcpy(was, odi.mib, sizeof(was));
	set_regs(0);
	CHECK(odi_ndo_open(&dev) == 0 && odi.tx_up, "the first open brings the hardware up");
	odi_mib_fold();
	for (i = 0; i < ODI_NIC_MIB_NUM; i++)
		CHECK(odi.mib[i] == was[i], "the registers as they stand at open are not counted");
}

/* The line before a watchdog reset says whether the transmitter is stuck. */
static void test_report(void)
{
	odi.tx_tail = 9;
	odi.tx_reclaim = 4;
	odi_nic_report();
	CHECK(strstr(report, " run=0xd059f130 "), "the report has the start word");
	CHECK(strstr(report, " tx_tail=9 tx_reclaim=4 "), "and the transmit ring positions");
}

static struct odi_rx_desc desc[DEPTH];
static struct sk_buff *skbs[DEPTH];

/* One 64-byte frame in the next descriptor, the given opts1 bits added. */
static unsigned int arrive(uint32_t bits)
{
	unsigned int i = odi.rx_head;

	desc[i].opts1 = ODI_RXD_FIRST | ODI_RXD_LAST | bits | 64U;
	return i;
}

int main(void)
{
	struct sk_buff *held;
	uint32_t addr;
	unsigned int i;

	for (i = 0; i < DEPTH; i++) {
		skbs[i] = dev_alloc_skb(0);
		desc[i].addr = (uint32_t)(uintptr_t)skbs[i]->data;
		desc[i].opts1 = ODI_RXD_HW;
	}
	odi.rx_ring = desc;
	odi.rx_skb = skbs;

	arrive(0);
	CHECK(odi_rx(DEPTH) == 1, "one frame taken");
	CHECK(delivered == 1 && eth0.stats.rx_packets == 1, "a good frame reaches the stack");
	CHECK(eth0.stats.rx_bytes == 60, "its bytes are counted without the FCS, as on the way out");

	hooked = delivered = 0;
	i = arrive(ODI_RXD_BIT24);
	held = skbs[i];
	addr = desc[i].addr;
	CHECK(odi_rx(DEPTH) == 1, "the DMA error descriptor is taken");
	CHECK(!hooked && !delivered, "a DMA error frame reaches no hook and no stack");
	CHECK(odi.rx_dma_errors == 1 && eth0.stats.rx_errors == 1 && eth0.stats.rx_fifo_errors == 1,
	      "a DMA error is counted");
	CHECK(eth0.stats.rx_packets == 1, "and not as a received packet");
	CHECK(skbs[i] == held && desc[i].addr == addr, "the same buffer stays in the ring");
	CHECK(desc[i].opts1 == ODI_RXD_HANDOFF(0), "and goes back to the hardware");

	/* The debug line shows the frame from its EtherType on, none of the
	 * two addresses before it. */
	i = arrive(0);
	memset(skbs[i]->data + ODI_NIC_RX_OFFSET, 0xee, 12);
	for (addr = 0; addr < 16; addr++)
		skbs[i]->data[ODI_NIC_RX_OFFSET + 12 + addr] = (unsigned char)(0x10 + addr);
	odi_nic_debug = 1;
	CHECK(odi_rx(DEPTH) == 1, "a frame with the trace on");
	odi_nic_debug = 0;
	CHECK(strstr(info, "bytes 12-23 10111213 14151617 18191a1b\n") != NULL,
	      "the debug line starts after the two addresses");

	/* An extended OMCI message from the PON: 10 header, 103 contents, 4
	 * checksum. There is no FCS to take off. */
	{
		unsigned long bytes = eth0.stats.rx_bytes;

		i = arrive(0);
		desc[i].opts1 = 0x3600c000U | 117U;
		desc[i].opts3 = 0x203edc00U;
		put_len = 0;
		CHECK(odi_rx(DEPTH) == 1, "an OMCI frame is taken");
		CHECK(put_len == 117, "a long OMCI frame is handed on with its checksum");
		CHECK(eth0.stats.rx_bytes - bytes == 117, "and counted whole");
	}

	for (i = 0; i < DEPTH; i++)
		free(skbs[i]);
	test_counters();
	test_poll_fold();
	test_open_baseline();
	test_report();
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("odi_nic_rx_test: ok\n");
	return 0;
}

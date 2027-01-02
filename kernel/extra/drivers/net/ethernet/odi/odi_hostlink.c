// SPDX-FileCopyrightText: 2026 Andre Ziviani
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * odi_hostlink.c -- odi_hostlink.h. The counting is plain C, host tested
 * (test/odi_hostlink_test.c); the kernel part is a delayed work that reads
 * one register a second and writes nothing.
 */
#include "odi_hostlink.h"

#ifdef __KERNEL__
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/workqueue.h>
#include "odi_switch_reg.h"
#else
#include <stdio.h>
#include <string.h>
#endif
#include "odi_switch_dal.h"

int odi_hostlink_sample(void)
{
	if (odi_sw_host_forced)
		return !!(odi_reg_read(ODI_SW_HOST_SERDES_MODE_OFF) & ODI_SW_HOST_SERDES_MODE_LINK_OK);
	return !!odi_sw_host_link_up();
}

void odi_hostlink_init(struct odi_hostlink *h)
{
	memset(h, 0, sizeof(*h));
	h->tokens = ODI_HOSTLINK_BURST;
}

int odi_hostlink_tick(struct odi_hostlink *h, int up, char *out, unsigned int len)
{
	uint32_t now = up ? 1U : 0U;
	int n;

	if (h->tokens < ODI_HOSTLINK_BURST && ++h->refill_s >= ODI_HOSTLINK_REFILL_S) {
		h->tokens++;
		h->refill_s = 0;
	}
	h->for_s++;
	if (h->known && now == h->up) {
		h->held = 0;
	} else if (++h->held >= (now ? ODI_HOSTLINK_UP_S : ODI_HOSTLINK_DOWN_S)) {
		h->was_s = h->known ? h->for_s - h->held : 0U;
		h->for_s = h->held;
		h->held = 0;
		h->up = now;
		h->known = 1;
		h->changes++;
	}
	if (!h->changes || !h->tokens)
		return 0;
	h->tokens--;
	n = snprintf(out, len, "host port link %s", h->up ? "up" : "down");
	if (h->changes > 1)
		snprintf(out + n, len - n, ", %u changes since the last line", (unsigned int)h->changes);
	else if (h->for_s > ODI_HOSTLINK_UP_S)
		/* Held back by the limit: the line is late, so say by how much. */
		snprintf(out + n, len - n, " since %u s ago", (unsigned int)h->for_s);
	else if (h->was_s)
		snprintf(out + n, len - n, " (%s for %u s before)", h->up ? "down" : "up",
			 (unsigned int)h->was_s);
	h->changes = 0;
	return 1;
}

#ifdef __KERNEL__

static struct odi_hostlink odi_hostlink_state;
static struct delayed_work odi_hostlink_work;

static void odi_hostlink_poll(struct work_struct *w)
{
	char line[ODI_HOSTLINK_LINE];

	if (odi_hostlink_tick(&odi_hostlink_state, odi_hostlink_sample(), line, sizeof(line)))
		pr_notice("odi_switch: %s\n", line);
	schedule_delayed_work(&odi_hostlink_work, HZ);
}

/* late_initcall: after the device_initcall of the switch driver. */
static int __init odi_hostlink_start(void)
{
	if (odi_switch_mmio_ensure())
		return 0;
	odi_hostlink_init(&odi_hostlink_state);
	INIT_DELAYED_WORK(&odi_hostlink_work, odi_hostlink_poll);
	schedule_delayed_work(&odi_hostlink_work, HZ);
	return 0;
}
late_initcall(odi_hostlink_start);

#endif /* __KERNEL__ */

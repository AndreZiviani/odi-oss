/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_hostlink.h -- one kernel log line for each loss and return of the
 * link to the router, on the host port, in every host mode.
 *
 * The link is PORT_ABILITY(0).LINK_UP in Fiber 1G. A forced host port
 * (odi_sw_host_forced: 2500BASE-X, HiSGMII, SGMII) reads it as up whatever
 * the host does, so there it is bit 17 of the host SerDes mode word, the
 * lane in sync (docs/SWITCH.md, "The link a mode can see").
 *
 * The link is sampled once a second. A change has to hold for DOWN_S
 * samples (a loss) or UP_S samples (a return): a lane out of sync reads bit
 * 17 set for a sample now and then. A flapping link is counted, not logged
 * line by line: BURST lines, then one every REFILL_S, each saying how many
 * changes it stands for, so the ring that keeps the log is not pushed out.
 */
#ifndef ODI_HOSTLINK_H
#define ODI_HOSTLINK_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define ODI_HOSTLINK_DOWN_S	2U
#define ODI_HOSTLINK_UP_S	3U
#define ODI_HOSTLINK_BURST	6U
#define ODI_HOSTLINK_REFILL_S	600U
#define ODI_HOSTLINK_LINE	96U

struct odi_hostlink {
	uint32_t known;		/* a state has been taken */
	uint32_t up;		/* the state */
	uint32_t held;		/* samples in a row that differ from it */
	uint32_t for_s;		/* seconds in the state */
	uint32_t was_s;		/* seconds in the state before it */
	uint32_t changes;	/* changes no line has counted yet */
	uint32_t tokens;
	uint32_t refill_s;
};

/* The link now: 1 or 0, as the host port mode can see it. */
int odi_hostlink_sample(void);

void odi_hostlink_init(struct odi_hostlink *h);

/* One sample, a second after the one before. Returns 1 with a line in out
 * (ODI_HOSTLINK_LINE bytes, no newline) when there is one to log.
 */
int odi_hostlink_tick(struct odi_hostlink *h, int up, char *out, unsigned int len);

#endif /* ODI_HOSTLINK_H */

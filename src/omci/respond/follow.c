/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Whether the router tags its frames, for the class 171 tables that leave it
 * open (docs/SWITCH.md, "When the table does not say who tags").
 *
 * Such a table takes untagged frames and adds a VLAN, and takes frames that
 * have that VLAN already and leaves them as they are. Coming down, a frame of
 * the VLAN may be for either kind of router, and only the router knows which
 * it is. So omcid looks at what it sends: the tag comes off for a router that
 * sends untagged frames, which is where it starts, and stays on once a frame
 * with the tag came from it. apply_bridge.c says which VLANs are followed
 * (ev_follow()) and builds the rule; this file keeps the answer.
 *
 * The frames are counted by the switch, in rules that count and decide
 * nothing (odi_switch_mc_count.h, the tag slots): one for each VLAN followed
 * and one for the frames with no tag. They are there only while a VLAN is
 * followed and belong to the open file, so they go with omcid however it
 * ends, and a respawned one puts its own in.
 */
#include "omcid.h"
#include "odi_sw_ioctl.h"

#define FOLLOW_LINK_LIMIT_S 300         /* docs/SWITCH.md says about 5 minutes */
#define FOLLOW_LIMIT_MAX_S  9600
#define FOLLOW_RETRY_S      60
#define FOLLOW_SLOT(i)      (ODI_SW_MCC_SLOTS + (uint32_t)(i))

_Static_assert(FOLLOW_MAX < ODI_SW_MCC_TAG_SLOTS, "a slot for each VLAN and one for no tag");

struct follow_state follow;             /* in the snapshot */

static struct {
	uint32_t count;                 /* the counter at the last look */
	long tag_s;                     /* when the last tagged frame came */
	uint8_t untag;                  /* an untagged one came since */
} seen[FOLLOW_MAX + 1];                 /* the last: frames with no tag */
static uint8_t wanted[FOLLOW_MAX];
static long sw_fd = -1;
static int counting;                    /* the counters are in */
static long retry_s = -1;               /* when to try for them again */
static int failed_said;

const char *follow_count_path;          /* -e, test only */

static void counters_out(void)
{
	if (sw_fd >= 0)
		sys_close((int)sw_fd);  /* the close takes the rules out */
	sw_fd = -1;
	counting = 0;
}

/* What the stand-in file holds for `vid`, as lines "<vid> <count>"; -1
 * without the file. */
static int count_from_file(uint32_t vid, uint32_t *n)
{
	char b[256];
	long fd = sys_open(follow_count_path, O_RDONLY), len;
	uint32_t v[2] = { 0, 0 };
	int k = 0;

	if (fd < 0)
		return -1;
	len = sys_read((int)fd, b, sizeof b);
	sys_close((int)fd);
	*n = 0;
	for (long i = 0; i < len; i++) {
		if (b[i] >= '0' && b[i] <= '9') {
			v[k] = v[k] * 10 + (uint32_t)(b[i] - '0');
		} else if (b[i] == ' ') {
			k = 1;
		} else {
			if (k && v[0] == vid)
				*n = v[1];
			v[0] = v[1] = 0;
			k = 0;
		}
	}
	return 0;
}

static int counter(uint32_t op, int i, uint32_t *n)
{
	const uint32_t vid = i < FOLLOW_MAX ? follow.v[i].vid : 0;
	struct odi_sw_mc_count c = { 0 };
	long rc;

	if (follow_count_path)
		return count_from_file(vid, n);
	c.op = op;
	c.slot = FOLLOW_SLOT(i);
	c.match = ODI_SW_MCC_MATCH_CTAG;
	c.dst = vid;
	rc = sys_ioctl((int)sw_fd, ODI_SW_IOC_MC_COUNT, &c);
	if (rc || !c.in_use)
		return -1;
	*n = c.total_lo;
	return 0;
}

static int counters_in(long now)
{
	if (!follow_count_path) {
		sw_fd = sys_open("/dev/odi_sw", O_RDWR);
		if (sw_fd < 0)
			return -1;
	}
	for (int i = 0; i <= FOLLOW_MAX; i++) {
		if (i < FOLLOW_MAX && !follow.v[i].vid)
			continue;
		if (counter(ODI_SW_MCC_SET, i, &seen[i].count) != 0)
			return -1;
		seen[i].tag_s = now;
		seen[i].untag = 0;
	}
	counting = 1;
	failed_said = 0;
	return 0;
}

static int answer(struct follow_vid *f, int tagged, const char *why)
{
	if (f->tagged == tagged)
		return 0;
	f->tagged = (uint8_t)tagged;
	out_fmt("   ext vlan: VLAN %d: %s: the tag %s downstream\n", (long)f->vid, why,
		tagged ? "stays on" : "comes off");
	return 1;
}

/* No counters, so nothing says what the router does: the last answer stays,
 * which is the start when there was none, and another try now and then. A
 * router that tags must not lose its tag because a counter did not go in. */
static void counters_failed(long now)
{
	counters_out();
	retry_s = now + FOLLOW_RETRY_S;
	if (!failed_said)
		out("   ext vlan: the switch does not count tagged frames, so what the router sends is not known\n");
	failed_said = 1;
}

/* One look at the counters; 1 when an answer changed. */
static int look(long now)
{
	const int down = uni_link_state() == 0;
	uint32_t n, untagged;
	int changed = 0;

	if (counter(ODI_SW_MCC_GET, FOLLOW_MAX, &n) != 0) {
		counters_failed(now);
		return 0;
	}
	untagged = n - seen[FOLLOW_MAX].count;
	seen[FOLLOW_MAX].count = n;
	for (int i = 0; i < FOLLOW_MAX; i++) {
		struct follow_vid *f = &follow.v[i];

		if (!f->vid)
			continue;
		if (counter(ODI_SW_MCC_GET, i, &n) != 0) {
			counters_failed(now);
			return changed;
		}
		seen[i].untag |= untagged != 0;
		if (n != seen[i].count) {
			seen[i].count = n;
			seen[i].tag_s = now;
			seen[i].untag = 0;
			if (!down)
				changed |= answer(f, 1, "the router sends it tagged");
		}
		/* Another router may be behind a link that comes back. */
		if (down) {
			f->limit = FOLLOW_LINK_LIMIT_S;
			changed |= answer(f, 0, "the link to the router is down");
		}
		/* The router may be set up anew with no link change, behind a
		 * switch. One that tags and has nothing to say looks the same
		 * when it also sends an untagged frame now and then: its next
		 * tagged frame shows it, and the next wait is twice as long. */
		if (f->tagged && seen[i].untag && now - seen[i].tag_s >= f->limit) {
			f->limit = (uint16_t)(f->limit * 2 > FOLLOW_LIMIT_MAX_S ?
					      FOLLOW_LIMIT_MAX_S : f->limit * 2);
			changed |= answer(f, 0, "only untagged frames from the router for some minutes");
		}
	}
	return changed;
}

/* Once a second, from the main loop. */
void follow_tick(void)
{
	long now;
	int changed = 0, any = 0;

	for (int i = 0; i < FOLLOW_MAX; i++)
		any |= follow.v[i].vid;
	/* A dry run writes nothing to the switch, these rules included. */
	if (!any || (!apply_hw && !follow_count_path)) {
		counters_out();
		retry_s = -1;
		return;
	}
	now = pm_now();
	if (counting)
		changed = look(now);
	else if ((retry_s < 0 || now >= retry_s) && counters_in(now) != 0)
		counters_failed(now);
	/* With a rebuild to come anyway, that one takes the new answer. */
	if (changed && !conn_dirty) {
		bdgconn_rebuild();
		snapshot_save();
	}
}

/* ---- from a rebuild */

void follow_plan_begin(void)
{
	for (int i = 0; i < FOLLOW_MAX; i++)
		wanted[i] = 0;
}

/* `vid` is followed by the rules being planned. 0 when there is no room for
 * one more. */
int follow_plan_vid(int vid)
{
	int at = -1;

	for (int i = 0; i < FOLLOW_MAX; i++) {
		if (follow.v[i].vid == vid) {
			wanted[i] = 1;
			return 1;
		}
		if (at < 0 && !follow.v[i].vid)
			at = i;
	}
	if (at < 0)
		return 0;
	follow.v[at].vid = (uint16_t)vid;
	follow.v[at].tagged = 0;
	follow.v[at].limit = FOLLOW_LINK_LIMIT_S;
	wanted[at] = 1;
	counters_out();                 /* in again with this one, next second */
	retry_s = -1;
	return 1;
}

/* A VLAN no rule follows any more is forgotten. */
void follow_plan_end(void)
{
	for (int i = 0; i < FOLLOW_MAX; i++)
		if (follow.v[i].vid && !wanted[i]) {
			follow.v[i].vid = 0;
			follow.v[i].tagged = 0;
			counters_out();
			retry_s = -1;
		}
}

int follow_tagged(int vid)
{
	for (int i = 0; i < FOLLOW_MAX; i++)
		if (vid && follow.v[i].vid == vid)
			return follow.v[i].tagged;
	return 0;
}

/* The lines of `omcli services`. */
void follow_show(void)
{
	for (int i = 0; i < FOLLOW_MAX; i++)
		if (follow.v[i].vid)
			out_fmt("follow vid=%d router=%s counting=%d\n", (long)follow.v[i].vid,
				follow.v[i].tagged ? "tagged" : "untagged", (long)counting);
}

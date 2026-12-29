/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Mutate the real MIB between an upstream rebuild and qos_check(), without
 * a daemon loop or a timer that could rebuild it first. The proc files are
 * a synthetic two-queue chip, and no driver is opened. */
#include "omcid.h"

static char captured[16384];
static unsigned used;
static int failures;

static void capture(const char *s, int n)
{
	while (n-- > 0 && used + 1 < sizeof captured)
		captured[used++] = *s++;
	captured[used] = 0;
}

static int contains(const char *s)
{
	for (unsigned i = 0; captured[i]; i++) {
		unsigned j = 0;

		while (s[j] && captured[i + j] == s[j])
			j++;
		if (!s[j])
			return 1;
	}
	return 0;
}

static void check(const char *name, const char *want)
{
	used = 0;
	captured[0] = 0;
	out_set_sink(capture);
	qos_check();
	out_flush();
	out_set_sink(0);
	if (contains(want))
		out_fmt("ok    %s\n", name);
	else {
		out_fmt("FAIL  %s\n%s", name, captured);
		failures++;
	}
}

static int file(const char *path, const char *text)
{
	unsigned n = 0;
	long fd = sys_create(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);

	if (fd < 0)
		return 0;
	while (text[n])
		n++;
	long written = sys_write((int)fd, text, n);
	sys_close((int)fd);
	return written == (long)n;
}

static void put(struct mib_row *r, unsigned k, uint32_t v)
{
	const struct omci_class *c = find_class(r->classId);
	unsigned n = attr_width(c, k), o = attr_offset(c, k);

	for (unsigned i = 0; i < n; i++)
		r->data[o + n - 1 - i] = (uint8_t)(v >> (8 * i));
	r->written |= (uint16_t)(1u << (16 - k));
}

/* Where `s` starts in the captured output, or -1. */
static int at(const char *s)
{
	for (unsigned i = 0; captured[i]; i++) {
		unsigned j = 0;

		while (s[j] && captured[i + j] == s[j])
			j++;
		if (!s[j])
			return (int)i;
	}
	return -1;
}

static void rebuild(void)
{
	used = 0;
	captured[0] = 0;
	out_set_sink(capture);
	us_qos_rebuild();
	out_flush();
	out_set_sink(0);
}

static void expect(const char *name, int ok)
{
	if (ok) {
		out_fmt("ok    %s\n", name);
		return;
	}
	out_fmt("FAIL  %s\n%s", name, captured);
	failures++;
}

static void add_ctp(uint16_t inst, uint16_t gem, uint16_t tcont, uint16_t queue)
{
	struct mib_row *r = mib_add(268, inst);

	put(r, 1, gem);
	put(r, 2, tcont);
	put(r, 3, 1);
	put(r, 4, queue);
}

/* CTPs that name a queue of T-CONT 0x8000 from another T-CONT, with no queue
 * written by the OLT: the queues are the ones the ONU created, eight per
 * T-CONT with priority 7 first. */
static void stand_in(void)
{
	mib_reset_all();
	file(gpon_proc_path, "state 5 (O5)\nalloc_ids 3 1024 1025 1026\n");
	alloc_ids_refresh();
	qos_full = 0;
	add_ctp(1, 101, 0x8000, 0x8000);
	add_ctp(2, 102, 0x8001, 0x8001);
	add_ctp(3, 103, 0x8001, 0x8002);
	add_ctp(4, 104, 0x8001, 0x8001);
	rebuild();
	expect("a queue the ONU created stands in, one per priority",
	       contains("tcont me 8001 alloc 1025 queues 2") &&
	       contains("gem 102 us flow 1 tcont me 32769 index 1 queue 0") &&
	       contains("gem 103 us flow 2 tcont me 32769 index 1 queue 1") &&
	       contains("gem 104 us flow 3 tcont me 32769 index 1 queue 0"));

	add_ctp(5, 105, 0x8002, 0x8010);
	rebuild();
	expect("another T-CONT is built before the one on stand-in queues",
	       at("us priq 32777 ordinal 0 tcont 1 delete") >= 0 &&
	       at("us priq 32784 ordinal 0") >
	       at("us priq 32777 ordinal 0 tcont 1 delete") &&
	       at("us priq 32777 ordinal 0 tcont 1 weight") > at("us priq 32784 ordinal 0") &&
	       !contains("has no queue"));
	rebuild();
	expect("and an unchanged MIB leaves both alone", contains("3 T-CONTs kept, 0 built"));

	add_ctp(6, 106, 0x8002, 0x8001);
	rebuild();
	expect("a T-CONT with a queue of its own is not touched for a stand-in",
	       contains("gem 106 has no queue 8001 on tcont 8002") &&
	       contains("3 T-CONTs kept, 0 built"));

	/* The OLT writes the queues that stand in: they are planned as any
	 * other now, so the T-CONT is placed with the others, once. T-CONT
	 * 0x8000 gives up the queue that serves no CTP. */
	put(mib_add(277, 0x8009), 6, 0x80010006);
	put(mib_add(277, 0x800a), 6, 0x80010005);
	rebuild();
	expect("a stand-in queue the OLT writes is placed again",
	       contains("tcont me 8001 alloc 1025 queues 2") &&
	       contains("1 T-CONTs kept, 2 built"));
	rebuild();
	expect("and then kept", contains("3 T-CONTs kept, 0 built"));

	/* The other way round: the T-CONT keeps the queue it was placed with,
	 * as a stand-in now, until a CTP names it again. */
	mib_reset_all();
	add_ctp(1, 101, 0x8000, 0x8000);
	add_ctp(2, 102, 0x8001, 0x8008);
	add_ctp(3, 103, 0x8001, 0x8000);
	rebuild();
	mib_del(268, 2);
	rebuild();
	expect("a T-CONT left on a stand-in keeps its queue", contains("2 T-CONTs kept, 0 built"));
	add_ctp(2, 102, 0x8001, 0x8008);
	rebuild();
	expect("and is placed again when a CTP names it",
	       contains("1 T-CONTs kept, 1 built") && contains("tcont me 8001 alloc 1025 queues 1"));

	/* The OLT Set the policy of T-CONT 0x8001 to WRR and gave the queues
	 * of T-CONT 0x8000 weights: neither the type nor the weight of the
	 * queues named is one an untouched queue of 0x8001 can have. */
	mib_reset_all();
	put(mib_add(262, 0x8001), 3, 2);
	put(mib_add(277, 0x8001), 8, 5);
	add_ctp(1, 101, 0x8000, 0x8000);
	add_ctp(2, 102, 0x8001, 0x8001);
	add_ctp(3, 103, 0x8001, 0x8002);
	rebuild();
	expect("a stand-in needs the priority of the queue named, not its type",
	       contains("us priq 32777 ordinal 0 tcont 1 weight 1 wrr 1") &&
	       contains("gem 102 us flow 1 tcont me 32769 index 1 queue 0") &&
	       contains("gem 103 us flow 2 tcont me 32769 index 1 queue 1"));

	/* Two T-CONTs, each named a queue of the other one, of a priority
	 * nothing on its own side has in the plan. The queues named are placed
	 * for no CTP, so they do not count as queues of a T-CONT. */
	mib_reset_all();
	add_ctp(1, 101, 0x8000, 0x8008);
	add_ctp(2, 102, 0x8001, 0x8001);
	rebuild();
	expect("two T-CONTs named the queues of each other are both served",
	       contains("gem 101 us flow 0 tcont me 32768 index 0 queue 0") &&
	       contains("gem 102 us flow 1 tcont me 32769 index 1 queue 0") &&
	       contains("us priq 32768 ordinal 0 tcont 0") &&
	       contains("us priq 32777 ordinal 0 tcont 1") &&
	       !contains("priq 32769") && !contains("priq 32776"));
	rebuild();
	expect("and left alone after that", contains("2 T-CONTs kept, 0 built"));

	/* T-CONT 0x8001 gets the Alloc-ID, and so the driver index, of
	 * T-CONT 0x8000. */
	mib_reset_all();
	put(mib_add(262, 0x8000), 1, 1024);
	put(mib_add(262, 0x8001), 1, 1024);
	add_ctp(1, 101, 0x8000, 0x8000);
	add_ctp(2, 102, 0x8001, 0x8001);
	rebuild();
	expect("no stand-in on the driver index of another T-CONT",
	       contains("gem 101 us flow") && !contains("tcont me 8001 alloc") &&
	       contains("gem 102 has no queue"));

	/* T-CONT 0x8000 has no Alloc-ID the driver takes: it is planned,
	 * since a CTP names a queue of it, and never built. */
	put(mib_find(262, 0x8000), 1, 5000);
	rebuild();
	rebuild();
	expect("a T-CONT that cannot be built does not disturb one on stand-ins",
	       contains("gem 102") == 0 && !contains("tcont me 8001"));
}

int main(void)
{
	struct mib_row *tc, *q, *q2, *ctp;

	gpon_proc_path = "/tmp/qos-check-status";
	if (!file(gpon_proc_path, "state 5 (O5)\nalloc_ids 1 1024\n") ||
	    !file("/tmp/cam", "alloc_cam 0 hw 1024 recorded 1024\n") ||
	    !file("/tmp/ponq",
		"tcont 0 en 1 qmap 0x00000003 block 0+2\n"
		"queue 0 wfq 0 weight 1 cir 0 pir 262143\n"
		"queue 1 wfq 0 weight 1 cir 0 pir 262143\n"
		"flow 0 valid 1 gem 1562 queue 0 recorded 1\n"
		"flow 1 valid 1 gem 1563 queue 1 recorded 1\n") ||
	    !file("/tmp/classifier", "row 255 ok\nrows_read 256\n"))
		return 1;
	apply_hw = 0;
	aut_rebuild();
	tc = mib_add(262, 0x8000);
	put(tc, 1, 1024);
	q = mib_add(277, 0x8006);
	put(q, 6, 0x80000001);
	q2 = mib_add(277, 0x8007);
	put(q2, 6, 0x80000000);
	for (unsigned i = 0; i < 2; i++) {
		ctp = mib_add(268, 2 + i);
		put(ctp, 1, 1562 + i);
		put(ctp, 2, 0x8000);
		put(ctp, 3, 1);
		put(ctp, 4, 0x8006 + i);
	}
	us_qos_rebuild();
	check("unchanged MIB matches both programmed queues", "6 ok, 0 differ");
	put(q, 6, 0x80010001);
	check("pending RelatedPort move is a difference",
	      "mib t-cont 8001 ordinal 0, programmed t-cont 8000 ordinal 0");
	check("flow cannot accept the old queue mapping",
	      "us gem 1562 (ctp 0002) flow 0: differs: mib queue mapping has changed");
	put(q, 6, 0x80000002);
	check("priority change without reordering still matches", "6 ok, 0 differ");
	put(q2, 6, 0x80000003);
	check("a higher priority sibling moves the first queue",
	      "mib t-cont 8000 ordinal 1, programmed t-cont 8000 ordinal 0");
	check("the sibling moves too",
	      "mib t-cont 8000 ordinal 0, programmed t-cont 8000 ordinal 1");
	put(q, 6, 0x80000001);
	put(q2, 6, 0x80000000);
	check("restoring the MIB matches without programming", "6 ok, 0 differ");
	put(q, 7, 0x8001);
	check("scheduler pointer also changes the queue owner",
	      "mib t-cont 8001 ordinal 0, programmed t-cont 8000 ordinal 0");
	put(q, 7, 0);
	ctp = mib_find(268, 2);
	put(ctp, 4, 0x8007);
	check("unreferenced programmed queue is a difference",
	      "mib no longer references this upstream queue");
	put(ctp, 4, 0x8006);
	for (unsigned i = 0; i < 7; i++) {
		struct mib_row *extra = mib_add(277, 0x8010 + i);

		put(extra, 6, 0x80000000);
		ctp = mib_add(268, 10 + i);
		put(ctp, 1, 1700 + i);
		put(ctp, 2, 0x8000);
		put(ctp, 3, 1);
		put(ctp, 4, 0x8010 + i);
	}
	check("a ninth queue invalidates the whole T-CONT plan",
	      "mib needs more than 8 queues on this t-cont; rebuild drops it");
	stand_in();
	out_flush();
	return failures ? 1 : 0;
}

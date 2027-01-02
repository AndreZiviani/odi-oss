// SPDX-FileCopyrightText: 2026 Andre Ziviani
// SPDX-License-Identifier: GPL-2.0-or-later

/* When did the line last work, and with which settings (docs/SETTINGS.md,
 * "The identity snapshot").
 *
 * identity.sh keeps the files; omcid only says when. Each time it applies the
 * settings it has identity.sh note them in RAM (candidate), and after
 * GOOD_S seconds in O5 with services, with GEM frames in both directions in
 * that time, it has identity.sh save the note (good). The script writes flash
 * only when the note differs from what is saved, so asking again every GOOD_S
 * costs no write.
 *
 * The script runs as a child under busybox timeout. Nothing here waits for
 * it: the main loop reaps it, so the watchdog ping goes on. */
#include "omcid.h"

#define GOOD_S     600
#define CHILD_S    "30"
#define CAND_PATH  "/var/run/identity.candidate"

const char *goodline_script = "/etc/scripts/identity.sh";   /* -x, test only */

static long child;              /* the script running, 0 none */
static int want_note, want_good;
static int dropped;             /* the running child writes a note to discard */
static long since = -1;         /* pm_now() at the start of the window */
static uint64_t ds0, us0;

static void run(const char *verb)
{
	const char *argv[] = { "timeout", CHILD_S, goodline_script, verb, 0 };
	const char *envp[] = { "PATH=/sbin:/usr/sbin:/bin:/usr/bin", 0 };
	long pid = sys_fork();

	if (pid == 0) {
		/* The netlink socket and the files of omcid stay here. */
		for (int fd = 3; fd < 64; fd++)
			sys_close(fd);
		sys_execve("/bin/timeout", argv, envp);
		sys_exit(127);
	}
	if (pid > 0)
		child = pid;
	else
		out_fmt("%% identity.sh %s: fork failed (%d)\n", verb, (long)pid);
}

void goodline_poll(void)
{
	if (child) {
		int status = 0;
		long rc = sys_wait4(child, &status, 1 /* WNOHANG */);

		if (rc == 0)
			return;
		child = 0;
		if (rc > 0 && status)
			out_fmt("%% identity.sh failed (wait status %d)\n",
				(long)status);
		if (dropped)
			sys_unlink(CAND_PATH);
		dropped = 0;
	}
	if (want_note) {
		want_note = 0;
		run("candidate");
	} else if (want_good) {
		want_good = 0;
		run("good");
	}
}

static void forget(void)
{
	since = -1;
	want_good = 0;
	/* Gone at once: an older note must never be saved for these values. */
	sys_unlink(CAND_PATH);
}

void goodline_applied(void)
{
	forget();
	want_note = 1;
}

void goodline_drop(void)
{
	forget();
	want_note = 0;
	dropped = child != 0;
}

/* Once a second. */
void goodline_tick(void)
{
	uint64_t ds, us;
	long now;

	if (onu_state_now() != 5 || !services_in_use()) {
		since = -1;
		return;
	}
	now = pm_now();
	if (since >= 0 && now >= since && now - since < GOOD_S)
		return;
	if (pm_flow_totals(&ds, &us) != 0) {
		since = -1;
		return;
	}
	if (since >= 0 && now >= since && ds > ds0 && us > us0)
		want_good = 1;
	since = now;
	ds0 = ds;
	us0 = us;
}

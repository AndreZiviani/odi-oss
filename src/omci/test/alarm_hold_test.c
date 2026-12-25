/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The hold of the measured ANI-G alarms (respond/alarm.c), with the times the
 * image ships: a hold counts evaluations, so one alarm_tick() here is one
 * second there and 22 hours of a flapping value take a moment. The DDM reads
 * are answered here, the ONU state and the link come from files in /tmp, and
 * what is sent is caught where it is kept for the capture. alarms-test.sh
 * has the same alarms in a whole omcid, with a short clear hold. */
#include "omcid.h"

#define GPON   "/tmp/alarm_hold_test.gpon"
#define LINK   "/tmp/alarm_hold_test.link"
#define ANI_G  0x8001

/* Powers in 0.1 uW: the limits are -28 and -8 dBm for the received power, -8
 * and +3 dBm (19953) for the transmit power. */
#define TX_OK    5000             /* -3 dBm */
#define TX_OVER  21000            /* +3.2 dBm */
#define TX_BAND  18800            /* +2.7 dBm, inside by less than 0.5 dB */
#define TX_OFF   1                /* -40 dBm, a laser that is off */
#define RX_OK    100              /* -20 dBm */

static uint16_t rx = RX_OK, tx = TX_OK;
static uint8_t flags;
static int ddm_fails;

static unsigned sent;             /* alarm notifications */
static uint8_t last_bits, last_seq;
static uint16_t last_cls;
static unsigned lines;            /* event=alarm log lines */
static int bad;

int __wrap_omci_drv_call_quiet(uint32_t cmd, void *buf, uint32_t len)
{
	uint8_t *b = buf;
	uint16_t w;

	if (cmd != 10 || len < 12 || ddm_fails)
		return -1;
	if (b[3] == 7) {
		b[6] = flags;
		return 0;
	}
	w = b[3] == 6 ? rx : tx;
	b[4] = (uint8_t)(w >> 8);
	b[5] = (uint8_t)w;
	return 0;
}

void __wrap_frames_note(int dir, const uint8_t *f, uint32_t len)
{
	(void)dir; (void)len;
	if (f[2] != 16)
		return;
	sent++;
	last_cls = nl_get16(f + 4);
	last_bits = f[8];
	last_seq = f[39];
}

void __wrap_ev_alarm(uint16_t cls, uint16_t inst, const char *name, int up)
{
	(void)name; (void)up;
	if (cls == OMCI_ME_ANI_G && inst == ANI_G)
		lines++;
}

int __wrap_snapshot_save(void)
{
	return 0;
}

static void put(const char *path, const char *text)
{
	long fd = sys_create(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);

	if (fd < 0 || sys_write((int)fd, text, (unsigned long)str_len(text)) < 0)
		sys_exit(90);
	sys_close((int)fd);
}

static void check(const char *what, int ok)
{
	out(ok ? "ok    " : "FAIL  ");
	out(what);
	out_char('\n');
	if (!ok)
		bad++;
}

static void ticks(int n)
{
	while (n-- > 0)
		alarm_tick();
}

/* The first bitmap byte of the ANI-G as Get All Alarms gives it. Like the one
 * of an OLT, it takes the sequence number back to 1. */
static uint8_t table(void)
{
	uint16_t n = alarm_get_all();
	uint8_t body[32];

	for (uint16_t i = 0; i < n; i++)
		if (alarm_get_next(i, body) == 0 && nl_get16(body) == OMCI_ME_ANI_G)
			return body[4];
	return 0;
}

/* A fresh MIB with nothing raised, in O5. */
static void fresh(void)
{
	rx = RX_OK;
	tx = TX_OK;
	flags = 0;
	ddm_fails = 0;
	put(GPON, "state 5 (O5)\n");
	put(LINK, "1\n");
	alarm_mib_reset();
	ticks(2);
	sent = lines = 0;
}

int main(void)
{
	static struct alarm_state st;

	gpon_proc_path = GPON;
	uni_link_path = LINK;
	aut_rebuild();

	/* The first second of O5: the values of a laser that was off. */
	fresh();
	tx = TX_OFF;
	flags = 0x04;
	ticks(3);
	tx = TX_OK;
	flags = 0;
	ticks(400);
	check("a low power and bias read for three seconds is not told", sent == 0 && table() == 0);

	fresh();
	tx = TX_OFF;
	flags = 0x04;
	ticks(3);
	check("nothing before the raise hold is over", sent == 0 && table() == 0);
	ticks(1);
	check("a condition that stays 3 s is raised, both alarms in one message",
	      sent == 1 && last_bits == 0x0a && last_seq == 1);
	check("one log line for each of the two", lines == 2);

	/* The clear hold, and that it is the shipped 300 s. */
	tx = TX_OK;
	flags = 0;
	ticks(300);
	check("not cleared before the clear hold is over", sent == 1 && table() == 0x0a);
	ticks(1);
	check("cleared after 300 s", sent == 2 && last_bits == 0 && last_seq == 1);

	/* The line this is for, about 22 hours of it: 24 s over the limit, then
	 * back for 54 s, the medians; and the longer gap nine in ten are under. */
	fresh();
	for (int i = 0; i < 1000; i++) {
		tx = TX_OVER;
		ticks(24);
		tx = TX_OK;
		ticks(i % 10 ? 54 : 194);
	}
	check("a value that crosses its limit 1000 times is one alarm", sent == 1 && last_bits == 0x04);
	check("and one log line", lines == 1);
	ticks(300);
	check("cleared once it stays back", sent == 2 && last_bits == 0);

	/* One reading over the limit now and then is not a condition. */
	fresh();
	for (int i = 0; i < 100; i++) {
		tx = TX_OVER;
		ticks(3);
		tx = TX_BAND;
		ticks(1);
	}
	check("a value that never stays over its limit is not raised", sent == 0);

	/* The 0.5 dB band. */
	tx = TX_OVER;
	ticks(4);
	tx = TX_BAND;
	ticks(1000);
	check("just inside the limit, the alarm stays", sent == 1 && table() == 0x04);
	tx = TX_OK;
	ticks(1);
	tx = TX_BAND;
	ticks(299);
	check("a clear hold goes on in the band", sent == 1);
	ticks(1);
	check("and ends there", sent == 2 && last_bits == 0);

	/* A module that does not answer. */
	fresh();
	tx = TX_OVER;
	ticks(3);
	ddm_fails = 1;
	ticks(10);
	ddm_fails = 0;
	ticks(3);
	check("a failed read starts the raise hold again", sent == 0);
	ticks(1);
	check("and does not stop it", sent == 1);
	tx = TX_OK;
	ticks(200);
	ddm_fails = 1;
	ticks(400);
	check("a failed read clears nothing", sent == 1);

	/* Out of O5 nothing is evaluated: the hold starts again in it. */
	fresh();
	tx = TX_OVER;
	ticks(3);
	put(GPON, "state 2 (O2)\n");
	ticks(10);
	put(GPON, "state 5 (O5)\n");
	ticks(3);
	check("the hold starts again on reaching O5", sent == 0);
	ticks(1);
	check("and the standing condition is raised", sent == 1);

	/* A MIB reset: the bitmap is clear at both ends, the sequence is 1. */
	alarm_mib_reset();
	check("MIB reset: the table is empty", table() == 0);
	ticks(3);
	check("MIB reset: the hold starts again", sent == 1);
	ticks(1);
	check("MIB reset: the standing condition is raised with sequence 1",
	      sent == 2 && last_bits == 0x04 && last_seq == 1);

	/* A respawned omcid knows what was sent, not how far a hold was. */
	tx = TX_OK;
	ticks(200);
	alarm_state_get(&st);
	alarm_init();
	alarm_state_put(&st);
	ticks(300);
	check("respawn: a standing alarm is not raised again", sent == 2);
	ticks(1);
	check("respawn: it clears after a whole hold, with the next sequence number",
	      sent == 3 && last_bits == 0 && last_seq == 2);
	check("respawn: a line for the clear only", lines == 3);

	/* What is not held. */
	fresh();
	put(GPON, "state 5 (O5)\nsignal sf 1 threshold 5\nsignal sd 1 threshold 9\n");
	ticks(1);
	check("signal fail and degrade are told at once",
	      sent == 1 && last_cls == OMCI_ME_ANI_G && last_bits == 0x30);
	put(GPON, "state 5 (O5)\nsignal sf 0 threshold 5\nsignal sd 0 threshold 9\n");
	ticks(1);
	check("and their end too", sent == 2 && last_bits == 0);
	put(LINK, "0\n");
	ticks(1);
	check("a LAN link that goes down is told at once",
	      sent == 3 && last_cls == OMCI_ME_PPTP_ETH_UNI && last_bits == 0x80);
	put(LINK, "1\n");
	ticks(1);
	check("and that it is back", sent == 4 && last_bits == 0);
	check("the alarms that are not held have no log line", lines == 0);

	sys_unlink(GPON);
	sys_unlink(LINK);
	if (bad)
		out_fmt("FAILED (%d)\n", (long)bad);
	return bad ? 1 : 0;
}

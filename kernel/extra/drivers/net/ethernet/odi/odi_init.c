// SPDX-FileCopyrightText: 2026 Andre Ziviani
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * odi_init.c -- /proc/odi_init: rcS writes one verb at a time, and a
 * read returns the result of the last one. Each verb is one of three:
 *
 *   - "intr", "irq": no-ops; odi_gpon already reset the switch
 *     interrupt registers and requested the line at boot;
 *   - "optics": odi_board_optics(), the first PON step;
 *   - "laser": odi_board_laser(), after i2c/i2cen ("laser unverified" forces
 *     the laser on, odi_board.h);
 *   - "laserpwr <steps> [<made>]": odi_board_laser_power(), the power the
 *     laser driver regulates to, raised (PON_LASER_POWER); a boot writes
 *     it with that key and not otherwise (odi_board.h), and an orderly
 *     reboot puts the set-point back (the end of this file);
 *   - the seven GPON verbs (gpondrv gpondev gponsn gponpw gponact
 *     gpondeact gponstat): odi_gpon_verb();
 *   - every other verb (the 23 switch steps rcS runs and the PON steps i2c, i2cen,
 *     gpon, rxsd): odi_switch_sdkinit_verb(), the replay of sdkinit.bin.
 *
 * A verb with no data returns -ENOSYS and logs, so a capture gap shows in
 * the boot log and the read-back instead of passing quietly. A misspelt
 * verb gets the same answer. trunk and gpio are the exception: the capture
 * holds no writes for them by design, and they return 0
 * (odi_switch_sdkinit.c).
 */
#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/string.h>
#include <linux/errno.h>
#else
#include <stddef.h>
#include <string.h>
#include <errno.h>
#endif

#include "odi_switch_sdkinit.h"
#include "odi_gpon.h"
#include "odi_board.h"

/* ---- portable core: which bucket a verb name falls into --------------
 * Host-tested (test/odi_init_test.c, unity build) against stub
 * odi_switch_sdkinit_verb()/odi_gpon_verb() definitions -- the real ones
 * pull in the whole switch/GPON driver, out of scope for this file's own
 * test.
 */
static const char *const odi_init_gpon_verbs[] = {
	"gpondrv", "gpondev", "gponsn", "gponpw", "gpondg", "gponkeep", "gponhold", "gponact", "gpondeact",
	"gponstat",
};

static int odi_init_is_gpon_verb(const char *name)
{
	unsigned int i;

	for (i = 0; i < sizeof(odi_init_gpon_verbs) / sizeof(odi_init_gpon_verbs[0]); i++)
		if (!strcmp(name, odi_init_gpon_verbs[i]))
			return 1;
	return 0;
}

/* Returns 0 on success, -ENOSYS when the verb is unknown or this boot has
 * nothing to serve it (see file header) -- never calls into anything
 * outside this file's own dependencies.
 */
static int odi_init_apply(const char *name, const char *arg)
{
	if (!strcmp(name, "intr") || !strcmp(name, "irq"))
		return 0;
	if (!strcmp(name, "optics"))
		return odi_board_optics();
	if (!strcmp(name, "laser"))
		return odi_board_laser(arg);
	if (!strcmp(name, "laserpwr")) {
		unsigned int v[2] = { 0, 0 }, n = 0, digits = 0, i;

		/* "<steps>" or "<steps> <made>", both decimal. */
		if (!arg || !arg[0])
			return -EINVAL;
		for (i = 0; arg[i]; i++) {
			if (arg[i] == ' ' && digits && n == 0U && arg[i + 1] != ' ' && arg[i + 1]) {
				n = 1;
				digits = 0;
				continue;
			}
			if (arg[i] < '0' || arg[i] > '9' || digits >= 3U)
				return -EINVAL;
			v[n] = v[n] * 10U + (unsigned int)(arg[i] - '0');
			digits++;
		}
		return odi_board_laser_power(v[0], n ? (int)v[1] : -1);
	}
	if (odi_init_is_gpon_verb(name))
		return odi_gpon_verb(name, arg);
	if (odi_switch_sdkinit_verb(name) == 0)
		return 0;
	return -ENOSYS;
}

/* ---- __KERNEL__ only: /proc/odi_init itself ---------------------------
 * A 64-byte
 * line, verb and an optional argument split on the first space, trailing
 * newline/spaces stripped. single_open() is fine here (unlike
 * /proc/rtk_regtrace) -- the read side is one decimal number, the last
 * verb's return value.
 */
#ifdef __KERNEL__
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/printk.h>
#include <linux/reboot.h>
#include <linux/notifier.h>

#include "odi_switch_reg.h" /* odi_switch_lock */
#include "odi_soc.h"

static int odi_init_last_ret;

static int odi_init_proc_show(struct seq_file *seq, void *v)
{
	(void)v;
	seq_printf(seq, "%d\n", odi_init_last_ret);
	return 0;
}

static int odi_init_proc_open(struct inode *inode, struct file *file)
{
	(void)inode;
	return single_open(file, odi_init_proc_show, NULL);
}

static ssize_t odi_init_proc_write(struct file *file, const char __user *buffer,
				       size_t count, loff_t *pos)
{
	char name[64];
	char *arg = NULL;
	unsigned long n = count < sizeof(name) - 1 ? count : sizeof(name) - 1;
	int ret;

	(void)file;
	(void)pos;
	if (copy_from_user(name, buffer, n))
		return -EFAULT;
	name[n] = 0;
	while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == ' '))
		name[--n] = 0;
	arg = strchr(name, ' ');
	if (arg) {
		*arg++ = 0;
		while (*arg == ' ')
			arg++;
	}
	/* Every verb replays into the switch core, the GPON ones included
	 * (gponact writes gpon_init.bin through the table engine), so each
	 * one runs whole under odi_switch_lock (odi_switch.c). rcS writes
	 * the verbs one at a time; the lock is for any other writer.
	 */
	pr_info("odi_init step %s: start\n", name);
	mutex_lock(&odi_switch_lock);
	ret = odi_init_apply(name, arg);
	odi_init_last_ret = ret;
	mutex_unlock(&odi_switch_lock);
	pr_info("odi_init step %s: ret %d\n", name, ret);
	/* A refused verb fails the write, so a writer sees it without a
	 * second read (which another writer could overtake); the result
	 * also stays readable, as rcS logs it. */
	return ret < 0 ? ret : count;
}

static const struct proc_ops odi_init_proc_fops = {
	.proc_open = odi_init_proc_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
	.proc_write = odi_init_proc_write,
};

/* The laser driver keeps what the laserpwr verb wrote across a reset of
 * the SoC, and the boot that follows a reboot may be one without the key:
 * the set-point goes back to the made one here (odi_board.h). After the
 * other notifiers, so that what the boot still sends on its way down (the
 * Dying_Gasp) goes out with the power the link was held with. Not waited for: a lock somebody holds
 * while the system goes down is left alone, and the set-point then stays
 * raised until the stick loses power, which the made set-point the boot
 * keeps on file allows for (rcs-lib.sh).
 */
static int odi_init_reboot(struct notifier_block *nb, unsigned long action, void *data)
{
	(void)nb; (void)action; (void)data;
	if (mutex_trylock(&odi_switch_lock)) {
		(void)odi_board_laser_power_restore();
		mutex_unlock(&odi_switch_lock);
	}
	return NOTIFY_DONE;
}

static struct notifier_block odi_init_reboot_nb = {
	.notifier_call = odi_init_reboot,
	.priority = -1,
};

static int __init odi_init_init(void)
{
	/* The sdkinit replay has SoC records (the gpon verb). */
	(void)odi_soc_ensure();
	if (!proc_create("odi_init", 0644, NULL, &odi_init_proc_fops))
		pr_err("odi_init: /proc/odi_init not created\n");
	register_reboot_notifier(&odi_init_reboot_nb);
	return 0;
}
module_init(odi_init_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("odi-oss /proc/odi_init");
#endif /* __KERNEL__ */

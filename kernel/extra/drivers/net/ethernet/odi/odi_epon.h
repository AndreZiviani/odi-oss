/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_epon.h -- the EPON side of the PON port, as the rest of the driver
 * calls it. odi_epon.c has what it does; uapi/epon.h what oamd sees of it.
 */
#ifndef ODI_EPON_H
#define ODI_EPON_H

#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/gfp.h>
#else
#include <stdint.h>
#endif

/* The EPON verbs of /proc/odi_init (odi_init.c), each under
 * odi_switch_lock:
 *
 *   epon        the PON MAC mode set to EPON and the EPON MAC init, from
 *               epon_init.bin (odi_epon_init.h). Once a boot.
 *   eponsw      the switch as an EPON ONU needs it (odi_switch_epon_boot_
 *               init()), and the hooks that take OAM and REGISTER frames
 *               from the PON port. Once a boot, after epon.
 *   eponact     the EPON interrupt source unmasked and the line watched:
 *               from here on oamd may ask for a registration. Refused
 *               (-EPERM) while the laser is off, like gponact.
 *   epondeact   the reverse: the source masked, every LLID entry dropped.
 *   epondg 0|1  whether a dying gasp frame oamd hands down is queued for
 *               the MAC (default 0, see odi_epon.c).
 *   epondata 0|1  whether the upstream data flows of a link open when
 *               it registers (1, the default, as the stock firmware does)
 *               or stay closed until oamd opens them (0).
 *   eponstat    one line of status to the log.
 *
 * Returns 0 or a negative errno.
 */
int odi_epon_verb(const char *verb, const char *arg);

#ifdef __KERNEL__
/* Whether this boot is an EPON boot: true once the eponsw verb put the
 * receive hooks of odi_epon.c in place. For the OMCI receive hook
 * (odi_omci.c), which must then leave the frames it would take alone: the
 * chip traps the OAM frames of an EPON port with the reason it traps the
 * OMCI frames of a GPON port with.
 */
bool odi_epon_boot(void);

/* The EPON source of the switch interrupt is pending: called by the line
 * handler (odi_gpon.c), in interrupt context. Masks the source and has it
 * serviced in process context.
 */
void odi_epon_irq(void);

/* An OP_CMD of the EPON range (uapi/epon.h) from the netlink transport
 * (odi_omci.c): arg is len bytes, word-aligned, filled in place by a get.
 * Takes odi_switch_lock. Returns 0 or a negative errno.
 */
int odi_epon_cmd(u32 cmd, void *arg, u32 len);

/* An OP_SEND to ODI_EPON_REDIRECT_TYPE: the prefix and the frame. */
void odi_epon_nl_send(const u8 *payload, u32 len);

/* odi_omci.c: one message to whoever registered for a redirect type, the
 * four prefix bytes ahead of len bytes of data (data may be NULL with len
 * 0). 0, -ENOENT with nobody registered, -ENOMEM, or -EIO when the socket
 * of the receiver is full or gone.
 */
int odi_omci_deliver(unsigned int type, const u8 prefix[4], const void *data, u32 len,
		     gfp_t gfp);
#endif

#endif /* ODI_EPON_H */

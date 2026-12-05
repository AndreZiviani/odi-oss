/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* What oamd asks of the kernel: the driver calls of odi_epon.c and the two
 * frames it sends, over the netlink socket omcid uses for OMCI
 * (../omci/nl.h; kernel/extra/drivers/net/ethernet/odi/uapi/epon.h has the
 * EPON side of it).
 *
 * Two sockets: one registered for the EPON redirect type, on which OAM
 * frames and line events arrive and frames leave; one for the driver calls,
 * so that a reply is never taken for a frame nor a frame for a reply.
 *
 * Each call returns 0 or a negative errno: the kernel's own answer, or -EIO
 * (-5) when no answer came.
 */
#ifndef ODI_EPON_DRV_H
#define ODI_EPON_DRV_H

#include <stdint.h>

#include "epon.h"       /* the uapi header, through the include path */

/* Opens both sockets and registers for the redirect type. force takes the
 * type from another live process. 0, or -1 with a line printed. */
int drv_open(int force, unsigned timeout_us);
void drv_close(void);

/* One message from the kernel, or the receive timeout. Returns the prefix
 * kind (ODI_EPON_RX_OAM, ODI_EPON_RX_EVENT) with *idx, *event, *frame and
 * *len set, or 0 when nothing arrived. */
int drv_recv(unsigned *idx, unsigned *event, const uint8_t **frame, uint32_t *len);

int drv_send_oam(unsigned idx, const uint8_t *frame, uint32_t len);
int drv_send_dying_gasp(unsigned idx, const uint8_t *frame, uint32_t len);

int drv_status(struct odi_epon_status *s);
int drv_llid_get(unsigned idx, struct odi_epon_llid_arg *a);
int drv_llid_drop(unsigned idx);
int drv_register(unsigned idx, const uint8_t mac[6]);
int drv_fec_get(int *us, int *ds);
int drv_fec_us_set(int on);
int drv_churn_key(unsigned idx, unsigned key_idx, const uint8_t key[3]);
int drv_oam(unsigned idx, unsigned what);
int drv_tx_power(uint32_t seconds);
/* The five diagnostic values of the transceiver, two bytes each. */
int drv_optics(uint8_t out[10]);
/* One counter of a port of the switch (0 the user port, 2 the PON port;
 * the counter numbers of docs/SWITCH.md), read through the device the
 * diagnostic tool reads them through. Read only. */
int drv_counters(unsigned port, const uint8_t *counter, unsigned n, uint64_t *value);

#endif

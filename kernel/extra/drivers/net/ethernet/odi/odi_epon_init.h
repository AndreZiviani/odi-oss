/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_epon_init.h -- the EPON bring-up, replayed: what the stock firmware
 * writes to make the PON port an EPON MAC and to set up the data path of
 * an EPON ONU, as one table, epon_init.bin (odi_replay_blob.h), replayed a
 * phase at a time.
 *
 * Where the table comes from. Not from a capture on a stick, as the other
 * replay tables do: no stick of this project sits on an EPON line. The
 * switch code of the stock kernel was run in an emulator against a register
 * model and its writes recorded (test/fixtures/epon-stock-emu.txt,
 * tools/regtrace/mkeponinit.py). The same emulator run over the stock SDK
 * init gives, write for write, 2794 of the 2916 records a real stick's
 * capture of that init holds, and every one of the 298 of its PON MAC init
 * (docs/EPON.md, "Where the bring-up comes from", has the rest and what
 * the differences are). That is the evidence this table rests on; no part
 * of it has run on an EPON line.
 *
 * The emulated code writes register fields, so the table holds FIELD
 * records (the bits of a mask and no other), and a phase replays the same
 * way whatever the rest of a register holds.
 *
 *   modeset  the PON MAC mode set to EPON: the PON buffer block, the PON
 *            SerDes at the EPON line rate, the PON port's frame length,
 *            every upstream flow on the queue of its number
 *   pins     the pin the mode set drives at its end
 *   mac      the EPON MAC init: MPCP timing and the registration
 *            parameters, the upstream queues of the eight LLID entries,
 *            the report thresholds, the EPON interrupt sources (only the
 *            loss of signal one enabled)
 *   dp       the data path the stock OAM daemon sets up when it starts:
 *            OAM frames trapped to the CPU, VLAN and S-VLAN, the PON
 *            port's priority to queue table, the upstream queues and
 *            flows of LLID 0, the classification rules
 *
 * tools/regtrace/mkeponinit.py has what the table leaves out of the stock
 * sequence, and why: the laser pin (the laser verb decides), the unmask of
 * the EPON interrupt (odi_epon.c does it with its handler in place), the
 * stock daemon's ACL rules, loop detection and CPU port limits.
 *
 * Pure C, built on the host by test/odi_epon_init_test.c.
 */
#ifndef ODI_EPON_INIT_H
#define ODI_EPON_INIT_H

#include "odi_replay.h"
#include "odi_replay_blob.h"

/* The phase byte of an epon_init.bin record. Never renumber this list
 * without EPON_PHASES of tools/regtrace/replayblob.py: the two agree index
 * for index.
 */
enum odi_epon_init_phase {
	ODI_EPON_INIT_MODESET = 0,
	ODI_EPON_INIT_PINS,
	ODI_EPON_INIT_MAC,
	ODI_EPON_INIT_DP,
	ODI_EPON_INIT_PHASE_COUNT
};

extern const char *const odi_epon_init_phase_names[ODI_EPON_INIT_PHASE_COUNT];

/* Replays the records of one phase of table, in order. delay waits the
 * microseconds a DELAY record names (NULL: no wait, the host tests). The
 * caller holds odi_switch_lock, in process context. Returns the number of
 * records applied; 0 means the table has none for the phase, which no
 * shipped table does.
 */
unsigned int odi_epon_init_phase(const struct odi_replay_blob *table,
				 enum odi_epon_init_phase phase,
				 void (*delay)(uint32_t usecs));

#endif /* ODI_EPON_INIT_H */

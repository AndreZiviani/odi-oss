// SPDX-FileCopyrightText: 2026 The odi-oss contributors
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * odi_epon_init.c -- one phase of the EPON bring-up replayed from
 * epon_init.bin. odi_epon_init.h has the phases and where the table comes
 * from.
 */
#include "odi_epon_init.h"
#include "odi_switch_dal.h"	/* odi_switch_replay_call() */

/* The blob parser bounds the phase byte by its own count; the two must
 * agree or a record could name a phase this file does not know.
 */
typedef char odi_epon_init_phase_count_check[
	(ODI_EPON_INIT_PHASE_COUNT == ODI_REPLAY_BLOB_EPON_PHASES) ? 1 : -1];

const char *const odi_epon_init_phase_names[ODI_EPON_INIT_PHASE_COUNT] = {
	[ODI_EPON_INIT_MODESET] = "modeset",
	[ODI_EPON_INIT_PINS] = "pins",
	[ODI_EPON_INIT_MAC] = "mac",
	[ODI_EPON_INIT_DP] = "dp",
};

unsigned int odi_epon_init_phase(const struct odi_replay_blob *table,
				 enum odi_epon_init_phase phase,
				 void (*delay)(uint32_t usecs))
{
	const struct odi_replay_opts opts = {
		.rmw = 0,
		.verb = (int)phase,
		.call = odi_switch_replay_call,
		.delay = delay,
	};

	if (phase >= ODI_EPON_INIT_PHASE_COUNT)
		return 0;
	return odi_replay_run(table, &opts);
}

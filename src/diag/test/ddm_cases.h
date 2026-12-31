/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The conversion vectors of ddm_test.c (the host, against double arithmetic)
 * and ddm_selftest.c (the target, which has none: the last two arguments are
 * for the host only). */
#ifndef DDM_CASES_H
#define DDM_CASES_H

#define DDM_CASES(X) \
	/* temperature: signed, 1/256 C */ \
	X(DDM_TEMPERATURE, 0x2A00, 10752 / 256.0, " C"); \
	X(DDM_TEMPERATURE, 0x1980, 6528 / 256.0, " C"); \
	X(DDM_TEMPERATURE, 0xF600, (double)(short)0xF600 / 256.0, " C"); \
	/* 11191/256 = 43.71484375: the quarter that exposed a truncation bug \
	 * against real hardware. */ \
	X(DDM_TEMPERATURE, 11191, 11191 / 256.0, " C"); \
	X(DDM_TEMPERATURE, 11193, 11193 / 256.0, " C"); \
	/* voltage: 100 uV units */ \
	X(DDM_VOLTAGE, 32800, 32800 / 10000.0, " V"); \
	X(DDM_VOLTAGE, 33000, 33000 / 10000.0, " V"); \
	/* bias: 2 uA units */ \
	X(DDM_BIAS_CURRENT, 6200, 6200 * 2 / 1000.0, " mA"); \
	X(DDM_BIAS_CURRENT, 1, 2 / 1000.0, " mA"); \
	/* power: 10*log10(v/10000) dBm */ \
	X(DDM_RX_POWER, 111, 10 * log10(111 / 10000.0), " dBm"); \
	X(DDM_RX_POWER, 744, 10 * log10(744 / 10000.0), " dBm"); \
	X(DDM_TX_POWER, 17400, 10 * log10(17400 / 10000.0), " dBm"); \
	X(DDM_RX_POWER, 1, 10 * log10(1 / 10000.0), " dBm"); \
	X(DDM_RX_POWER, 65535, 10 * log10(65535 / 10000.0), " dBm"); \
	X(DDM_RX_POWER, 10000, 0.0, " dBm");

#endif

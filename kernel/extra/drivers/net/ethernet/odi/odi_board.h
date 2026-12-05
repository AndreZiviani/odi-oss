/* SPDX-FileCopyrightText: 2026 Andre Ziviani */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * odi_board.h -- the board init: the switch-core, LED and I2C setup the
 * stock board code makes before the first /proc/odi_init verb, replayed
 * from a clean stock boot (odi_board_data.c).
 *
 * The LED writes configure the switch LED controller once: which link
 * states (10/100/500/1000 Mb/s, activity) light LED port 15 (UTP0) and
 * port 2 (UTP1). The controller then drives the LEDs from link state by
 * itself, and nothing touches it again, so this replay is the whole LED
 * behaviour.
 *
 * The I2C master is first set up here; the `i2c`/`i2cen` PON steps later
 * replay their own part of the same capture (odi_switch_sdkinit.c).
 */
#ifndef ODI_BOARD_H
#define ODI_BOARD_H

#include "odi_replay.h" /* struct odi_replay_event */

extern const struct odi_replay_event odi_board_init_events[];
extern const unsigned int odi_board_init_event_count;

/* Maps the switch-core window if it is not mapped yet, replays
 * odi_board_init_events[] (register records as plain writes, SoC records
 * through odi_soc_write()) and logs one line. Never fails outward: a
 * refused SoC write is logged and skipped. Called from the board code
 * (arch/mips/rtl8686/board.c).
 */
void odi_board_init(void);

/* The optics pins, which the SDK-init verbs never set up on this board:
 * the odi_init verb `optics`, the first PON step. PIN_GPIO_SELECT =
 * 0x08082001 (SoC pins 0, 13, 19 and 27 as plain GPIO; without it the
 * port-1 I2C pins, DDM and the module status, stay muxed away and every
 * transaction ends in NO_ACK). The laser is left alone (odi_board_laser()).
 * The caller holds odi_switch_lock. Returns 0.
 *
 * Pin 27 is the SoC SFP slave's on v08 boards: there the host reads the
 * host-side SFP EEPROM only with it out of plain GPIO mode, as the stock
 * firmware of that board runs it (0x00082001; Thaad-QR's comparison with a
 * stock v08 stick). On v06 nothing measured uses it: with bit 27 clear for
 * 30 s the module DDM kept updating, the ONU stayed in O5 and the host link
 * up. The mirror (odi_sfp_mirror.c) clears it while it serves the host and
 * says so here, so that a later `optics` verb writes the word without bit
 * 27 instead of taking the pin back.
 */
#define ODI_BOARD_PIN_GPIO_SELECT	0x08082001U
#define ODI_BOARD_PIN_SFP_SLAVE		(1U << 27)
int odi_board_optics(void);

/* held 1: the host-side SFP EEPROM holds pin 27 (bit 27 of PIN_GPIO_SELECT
 * clear); 0: it does not. Only records it, for odi_board_optics(); the
 * caller writes the register itself.
 */
void odi_board_sfp_slave_pin(int held);

/* The laser: the odi_init verb `laser`, run after `i2c` and `i2cen` (the
 * I2C controller answers only after them: before, a read returns 0 with
 * no error) and before `gponact`. It identifies the laser driver, and only
 * then drives GPIO 13, the TX-disable input of the module, low as an
 * output: as an input, its reset state, the laser stays off and the OLT
 * never hears the serial number.
 *
 * The laser is switched on only for the laser driver this image was
 * validated with, a Semtech GN25L95 that loads its own calibration from
 * its EEPROM: A2h page 2 byte 0xa0 reads 0x6a (the page select is put
 * back afterwards). Any other answer, or none, leaves GPIO 13 alone and
 * returns -ENODEV: on another board the laser may need set-up this image
 * does not do, or be wired differently, and a laser that lights outside
 * its timeslots takes down every other ONU on the OLT port. arg
 * "unverified" switches it on anyway, for a user testing on an OLT port
 * of their own. The caller holds odi_switch_lock. 0, -ENODEV, or the
 * error of the SoC write that failed.
 */
#define ODI_BOARD_LDD_ID_PAGE		2U	/* A2h page that holds the id byte */
#define ODI_BOARD_LDD_ID_OFF		0xa0U	/* the id byte, in that page */
#define ODI_BOARD_LDD_ID_GN25L95	0x6aU
int odi_board_laser(const char *arg);

/* The laser driver (GN25L95) and a line with too little light to spare.
 *
 * The chip starts every boot with the bias and the modulation its EEPROM
 * holds, more than it settles at, and then runs two loops of its own: one
 * moves the bias to hold the mean power at a set-point, one moves the
 * modulation to hold the extinction ratio. Within the first hundred bursts
 * of a link both are where the module was calibrated, and that is where
 * the stick belongs. On a fibre at the edge of its power budget it is not
 * enough: the OLT hears the first bursts and then nothing. One thing can
 * be done about it, by a key of odi.conf (PON_LASER_POWER,
 * docs/SETTINGS.md), in the RAM of the chip only. It was measured on one
 * stick on one line.
 *
 * odi_board_laser_power(): the power set-point (page 2 byte 0xa8), raised
 * by so many steps above what the module was made with, 0 for as made. A
 * step is a 32nd of a doubling, about 0.1 dB (19 steps took the stick
 * from 1.62 to 2.44 mW, 16 to 2.29 mW); 21 steps, 2 dB, is the most this
 * takes. Both loops go on regulating, to more power. made is the made
 * set-point when the caller knows it (the boot keeps it in a file,
 * rcs-lib.sh), and what the chip holds then has to be that or that and a
 * raise, so that a boot after a reset that put nothing back cannot raise
 * what is raised already; -1 takes what the chip holds at the first such
 * call of a boot for the made one, which is for a caller that knows the
 * chip to be as its EEPROM set it (a boot after a power cycle, or after
 * a reboot that ran odi_board_laser_power_restore()).
 *
 * Only this byte is written, and only on a chip that reads back as the
 * GN25L95 and keeps register writes out of its EEPROM (byte 0xc7 reads
 * 0x03): a stick that loses power is as it was made. The page select is
 * put back. The caller holds odi_switch_lock. 0; -ENODEV without that
 * chip or before the laser verb; -EPERM when writes would reach the
 * EEPROM; -ERANGE for more steps than there are; -ESTALE when the chip
 * holds neither the made set-point it was told nor a raise above it; else
 * the error of the access that failed.
 */
#define ODI_BOARD_LDD_POWER_SET		0xa8U	/* one byte, 32 steps a doubling */
#define ODI_BOARD_LDD_POWER_STEPS_MAX	21U	/* 2 dB */
#define ODI_BOARD_LDD_PERSIST		0xc7U
#define ODI_BOARD_LDD_PERSIST_RAM	0x03U
int odi_board_laser_power(unsigned int steps, int made);
/* What is known of it: the made set-point (-1 when it is not known) and
 * the steps above it a call here put there.
 */
void odi_board_laser_power_get(int *made, unsigned int *steps);

/* The chip as it was made again: the set-point where it was when a call
 * here raised it; else nothing. For the way out of a boot (odi_init.c), so
 * that the boot after a reboot finds the chip as its EEPROM set it (the
 * chip keeps the byte across a reset of the SoC; only a power cycle, or
 * this, puts it back).
 */
int odi_board_laser_power_restore(void);

/* What the last laser verb found and did, for /proc/odi_gpon/status and the
 * GPON activation gate: laser_on is 1 only after the verb drove the
 * TX-disable line low; ldd_id is the id byte read, or -1 when the probe
 * failed or never ran.
 */
struct odi_board_laser {
	int laser_on;
	int ldd_id;
	int unverified;
	int emergency_stop;	/* 1 while odi_board_tx_disable(1) holds the line high */
};
void odi_board_laser_get(struct odi_board_laser *out);

/* Emergency Stop (O7): disable 1 drives GPIO 13, the module's TX-disable
 * input, high (laser off); 0 drives it low again. Only once the laser verb
 * turned the laser on: otherwise the line is left alone, an input, the
 * laser off, and 0 is returned, so leaving O7 can never light a laser the
 * verb refused. The GPON leaf calls it, with odi_gpon_lock held, from the
 * state it writes (odi_gpon_hw_set_tx_disable()). 0 or the SoC write error.
 */
int odi_board_tx_disable(int disable);

#endif /* ODI_BOARD_H */

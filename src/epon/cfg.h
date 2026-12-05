/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The config store, as far as oamd reads it.
 *
 * Two XML files on the config partition, lastgood_hs.xml (hardware identity)
 * and lastgood.xml (service settings), each a flat list of
 * <Value Name="KEY" Value="VALUE"/> elements, and odi.conf, plain KEY=value
 * lines for the keys only this image has (rootfs/skeleton/etc/scripts/flash).
 * oamd reads; it never writes the store.
 *
 * The parse is split from the file access so it runs on the host
 * (test/epon_cfg_test.c): cfg_xml_value() and cfg_conf_value() work on a
 * buffer, cfg_get() reads the files.
 */
#ifndef ODI_EPON_CFG_H
#define ODI_EPON_CFG_H

#include <stdint.h>

/* The value of key in an XML store held in buf[0..len), with the five XML
 * entities the store writer escapes turned back, NUL ended in out. Returns
 * its length, -1 when the key is not there, -2 when it does not fit max. */
int cfg_xml_value(const char *buf, int len, const char *key, char *out, int max);

/* The same for KEY=value lines; the first line of a key wins. */
int cfg_conf_value(const char *buf, int len, const char *key, char *out, int max);

/* Where the store is; NULL keeps the default path. For the tests. */
void cfg_paths(const char *hs, const char *cs, const char *conf);

/* key from the HS file, then the CS file, then odi.conf: the first that has
 * it. Returns the length, or -1 when none does (out is then ""). A key that
 * is present and empty returns 0. */
int cfg_get(const char *key, char *out, int max);

/* Hex digits of s into out, n bytes exactly, separators (":", "-", "," and
 * spaces) skipped. Returns 0, or -1 when s holds anything else or another
 * number of bytes. */
int cfg_hex_bytes(const char *s, uint8_t *out, int n);

#endif

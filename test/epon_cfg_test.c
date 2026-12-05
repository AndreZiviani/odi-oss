/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * epon_cfg_test.c -- the config store reader of oamd (src/epon/cfg.c), the
 * parse half: a key out of the XML store and out of odi.conf, the entities
 * the store writer escapes, a value that does not fit, and the hex forms
 * an address or an OUI is stored in.
 */
#include <stdio.h>
#include <string.h>

#include "cfg.h"

static int failures;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
		failures++; \
	} \
} while (0)

static const char xml[] =
	"<Config Name=\"ROOT\">\n"
	" <Dir Name=\"HW_MIB_TABLE\">\n"
	"  <Value Name=\"ELAN_MAC_ADDR\" Value=\"020000000002\"/>\n"
	"  <Value Name=\"PON_MODE\" Value=\"2\"/>\n"
	"  <Value Name=\"XPON_MODE\" Value=\"7\"/>\n"
	"  <Value Name=\"OUI\" Value=\"11,11,11\"/>\n"
	"  <Value Name=\"LOID\" Value=\"a&amp;b&lt;c&gt;&quot;d&apos;\"/>\n"
	"  <Value Name=\"LOID_PASSWD\" Value=\"\"/>\n"
	"  <Value Name=\"BROKEN\" Value=\"never closed\n"
	" </Dir>\n"
	"</Config>\n";

static const char conf[] =
	"# a comment\n"
	"EPON_ACCEPT_REBOOT=1\n"
	"OLT_SW_DOWNLOAD=reject\r\n"
	"EMPTY=\n"
	"EPON_ACCEPT_REBOOT=2\n"
	"NOT_EPON_DYING_GASP=1\n";

int main(void)
{
	char v[32];
	uint8_t b[6];

	CHECK(cfg_xml_value(xml, (int)sizeof xml - 1, "ELAN_MAC_ADDR", v, sizeof v) == 12 &&
	      !strcmp(v, "020000000002"), "a key of the XML store");
	CHECK(cfg_xml_value(xml, (int)sizeof xml - 1, "PON_MODE", v, sizeof v) == 1 && !strcmp(v, "2"),
	      "a key that is the end of another is not that other");
	CHECK(cfg_xml_value(xml, (int)sizeof xml - 1, "MODE", v, sizeof v) == -1 && v[0] == 0,
	      "nor is the end of a key a key");
	CHECK(cfg_xml_value(xml, (int)sizeof xml - 1, "LOID", v, sizeof v) == 9 && !strcmp(v, "a&b<c>\"d'"),
	      "the five entities come back as characters");
	CHECK(cfg_xml_value(xml, (int)sizeof xml - 1, "LOID_PASSWD", v, sizeof v) == 0 && v[0] == 0,
	      "a key that is there and empty");
	CHECK(cfg_xml_value(xml, (int)sizeof xml - 1, "ABSENT", v, sizeof v) == -1, "a key that is not there");
	CHECK(cfg_xml_value(xml, (int)sizeof xml - 1, "ELAN_MAC_ADDR", v, 12) == -2 && v[0] == 0,
	      "a value that does not fit is not cut");
	CHECK(cfg_xml_value(xml, (int)sizeof xml - 1, "ELAN_MAC_ADDR", v, 13) == 12, "one that just fits");
	CHECK(cfg_xml_value(xml, (int)sizeof xml - 1, "BROKEN", v, sizeof v) == -1,
	      "a value with no closing quote on its line");
	CHECK(cfg_xml_value(xml, 60, "ELAN_MAC_ADDR", v, sizeof v) == -1, "a store cut before the key");

	CHECK(cfg_conf_value(conf, (int)sizeof conf - 1, "EPON_ACCEPT_REBOOT", v, sizeof v) == 1 &&
	      !strcmp(v, "1"), "a key of odi.conf: the first line of it wins");
	CHECK(cfg_conf_value(conf, (int)sizeof conf - 1, "OLT_SW_DOWNLOAD", v, sizeof v) == 6 &&
	      !strcmp(v, "reject"), "a carriage return is not part of the value");
	CHECK(cfg_conf_value(conf, (int)sizeof conf - 1, "EMPTY", v, sizeof v) == 0, "an empty value");
	CHECK(cfg_conf_value(conf, (int)sizeof conf - 1, "EPON_DYING_GASP", v, sizeof v) == -1,
	      "a key is matched from the start of its line");
	CHECK(cfg_conf_value(conf, (int)sizeof conf - 1, "EPON_ACCEPT", v, sizeof v) == -1,
	      "and to the equals sign");
	CHECK(cfg_conf_value(conf, (int)sizeof conf - 1, "OLT_SW_DOWNLOAD", v, 6) == -2,
	      "a value that does not fit");

	CHECK(cfg_hex_bytes("020000000002", b, 6) == 0 && b[0] == 0x02 && b[5] == 0x02, "an address, bare");
	CHECK(cfg_hex_bytes("02:1A:2b:3C:4d:5E", b, 6) == 0 && b[1] == 0x1a && b[5] == 0x5e,
	      "with colons, either case");
	CHECK(cfg_hex_bytes("02-1a-2B-3c-4D-5e", b, 6) == 0 && b[0] == 0x02 && b[2] == 0x2b && b[5] == 0x5e,
	      "an address with dashes: the three spellings pon-mode.sh takes for EPON_MAC_ADDR");
	CHECK(cfg_hex_bytes("11,11,11", b, 3) == 0 && b[2] == 0x11, "an OUI with commas");
	CHECK(cfg_hex_bytes("0200000000", b, 6) == -1, "too few bytes");
	CHECK(cfg_hex_bytes("02000000000203", b, 6) == -1, "too many");
	CHECK(cfg_hex_bytes("0200000000zz", b, 6) == -1, "not hex");
	CHECK(cfg_hex_bytes("0:200000000002", b, 6) == -1, "a separator inside a byte");
	CHECK(cfg_hex_bytes("", b, 6) == -1, "nothing");

	if (failures) {
		fprintf(stderr, "epon_cfg_test: %d FAILED\n", failures);
		return 1;
	}
	printf("epon_cfg_test: ok\n");
	return 0;
}

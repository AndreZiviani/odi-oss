/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The config store reader of oamd. cfg.h has the contract. */
#include "cfg.h"

static int c_len(const char *s)
{
	int n = 0;

	while (s[n])
		n++;
	return n;
}

static int c_at(const char *buf, int len, int pos, const char *s)
{
	int i;

	for (i = 0; s[i]; i++)
		if (pos + i >= len || buf[pos + i] != s[i])
			return 0;
	return 1;
}

/* The entities the store writer produces, and no other. */
static const struct { const char *ent; char ch; } c_ent[] = {
	{ "&quot;", '"' }, { "&apos;", '\'' }, { "&amp;", '&' },
	{ "&lt;", '<' }, { "&gt;", '>' },
};

int cfg_xml_value(const char *buf, int len, const char *key, char *out, int max)
{
	int klen = c_len(key), p, n = 0;

	if (max > 0)
		out[0] = 0;
	/* Name="KEY" Value=" -- the closing quote of the name anchors the
	 * match, so KEY cannot be satisfied by KEY2. */
	for (p = 0; p < len; p++) {
		if (buf[p] != 'N' || !c_at(buf, len, p, "Name=\""))
			continue;
		if (!c_at(buf, len, p + 6, key) || !c_at(buf, len, p + 6 + klen, "\" Value=\""))
			continue;
		p += 6 + klen + 9;
		while (p < len && buf[p] != '"') {
			char ch = buf[p];
			unsigned e;

			if (ch == '\n')
				return -1;      /* an unterminated value */
			for (e = 0; ch == '&' && e < sizeof c_ent / sizeof c_ent[0]; e++) {
				if (c_at(buf, len, p, c_ent[e].ent)) {
					ch = c_ent[e].ch;
					p += c_len(c_ent[e].ent) - 1;
					break;
				}
			}
			if (n >= max - 1) {
				out[0] = 0;
				return -2;
			}
			out[n++] = ch;
			p++;
		}
		if (p >= len) {
			out[0] = 0;
			return -1;
		}
		out[n] = 0;
		return n;
	}
	return -1;
}

int cfg_conf_value(const char *buf, int len, const char *key, char *out, int max)
{
	int klen = c_len(key), p = 0, n;

	if (max > 0)
		out[0] = 0;
	while (p < len) {
		int eol = p;

		while (eol < len && buf[eol] != '\n')
			eol++;
		if (c_at(buf, eol, p, key) && p + klen < eol && buf[p + klen] == '=') {
			n = eol - (p + klen + 1);
			if (n > 0 && buf[eol - 1] == '\r')
				n--;
			if (n >= max)
				return -2;
			for (int i = 0; i < n; i++)
				out[i] = buf[p + klen + 1 + i];
			out[n] = 0;
			return n;
		}
		p = eol + 1;
	}
	return -1;
}

int cfg_hex_bytes(const char *s, uint8_t *out, int n)
{
	int got = 0, half = -1;

	for (; *s; s++) {
		int v;

		if (*s >= '0' && *s <= '9')
			v = *s - '0';
		else if (*s >= 'a' && *s <= 'f')
			v = *s - 'a' + 10;
		else if (*s >= 'A' && *s <= 'F')
			v = *s - 'A' + 10;
		else if (half < 0 && (*s == ':' || *s == '-' || *s == ',' || *s == ' '))
			continue;
		else
			return -1;
		if (half < 0) {
			half = v;
		} else {
			if (got >= n)
				return -1;
			out[got++] = (uint8_t)((half << 4) | v);
			half = -1;
		}
	}
	return (got == n && half < 0) ? 0 : -1;
}

/* ---- the files. Not built into the host tests of the parse above. */
#ifndef CFG_NO_FILES

#include "sys.h"

static const char *c_hs = "/var/config/lastgood_hs.xml";
static const char *c_cs = "/var/config/lastgood.xml";
static const char *c_conf = "/var/config/odi.conf";

/* The stores of this stick are a few KB; one that a router firmware wrote
 * before can reach 30 KB (src/omci/respond/cfgstore.c has the case). Static,
 * there is no allocator; only the pages a read touches are resident. */
static char c_buf[65536];

void cfg_paths(const char *hs, const char *cs, const char *conf)
{
	if (hs)
		c_hs = hs;
	if (cs)
		c_cs = cs;
	if (conf)
		c_conf = conf;
}

/* The whole file into c_buf. Its length, or -1: a file that cannot be read
 * whole is not searched, so a key past a failed read is never taken for
 * absent on the strength of half a file. */
static int c_read(const char *path)
{
	long fd = sys_open(path, O_RDONLY);
	int n = 0;

	if (fd < 0)
		return -1;
	for (;;) {
		long r = sys_read((int)fd, c_buf + n, (unsigned long)((int)sizeof c_buf - n));

		if (r == -4)            /* EINTR */
			continue;
		if (r < 0) {
			sys_close((int)fd);
			return -1;
		}
		if (r == 0)
			break;
		n += (int)r;
		if (n >= (int)sizeof c_buf) {
			sys_close((int)fd);
			return -1;
		}
	}
	sys_close((int)fd);
	return n;
}

int cfg_get(const char *key, char *out, int max)
{
	int n, r;

	if (max > 0)
		out[0] = 0;
	n = c_read(c_hs);
	if (n >= 0 && (r = cfg_xml_value(c_buf, n, key, out, max)) != -1)
		return r < 0 ? -1 : r;
	n = c_read(c_cs);
	if (n >= 0 && (r = cfg_xml_value(c_buf, n, key, out, max)) != -1)
		return r < 0 ? -1 : r;
	n = c_read(c_conf);
	if (n >= 0 && (r = cfg_conf_value(c_buf, n, key, out, max)) != -1)
		return r < 0 ? -1 : r;
	if (max > 0)
		out[0] = 0;
	return -1;
}

#endif /* CFG_NO_FILES */

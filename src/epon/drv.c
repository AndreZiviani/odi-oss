/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The kernel side of oamd. drv.h has the contract. */
#include "drv.h"
#include "oam.h"
#include "sys.h"
#include "io.h"
#include "../omci/nl.h"
#include "../omci/redirect_guard.h"

#define DRV_EIO         (-5)
#define DRV_CMD_TRIES   10              /* receive timeouts of the call socket */
#define DRV_CMD_TIMEOUT_US 200000u

/* The kernel command the transceiver values are read with: the diagnostic
 * number in the first word, its two bytes at offset 4 of the 36. */
#define DRV_CMD_TRANSCEIVER     10u
#define DRV_TRANSCEIVER_LEN     36u
#define DRV_DDM_TEMPERATURE     2u

static int drv_fd = -1, drv_cmd_fd = -1;
static uint32_t drv_tid, drv_cmd_tid;
static uint8_t drv_rx[NLMSG_HDR + ODI_EPON_RX_PREFIX + ODI_EPON_FRAME_MAX + 16];
static uint8_t drv_tx[NLMSG_HDR + NL_BODY + ODI_EPON_TX_PREFIX + ODI_EPON_FRAME_MAX];
static uint8_t drv_scratch[NLMSG_HDR + NL_CMD_REQ_HDR + NL_CMD_MAX_LEN];

int drv_open(int force, unsigned timeout_us)
{
	long fd = nl_open(&drv_tid, timeout_us);

	if (fd < 0) {
		out_fmt("oamd: netlink open failed: %d\n", (int)fd);
		return -1;
	}
	/* One receiver a redirect type: a second oamd would take the OAM
	 * frames from the first and leave nobody with them when it exits. */
	if (redirect_guard("oamd", ODI_EPON_REDIRECT_TYPE, force, drv_tid)) {
		sys_close((int)fd);
		return -1;
	}
	if (nl_redirect((int)fd, drv_tid, ODI_EPON_REDIRECT_TYPE, NL_ACT_REG,
			ODI_EPON_FRAME_MAX) < 0) {
		out("oamd: redirect register failed\n");
		sys_close((int)fd);
		return -1;
	}
	drv_fd = (int)fd;
	fd = nl_open_pid(0, &drv_cmd_tid, DRV_CMD_TIMEOUT_US);
	if (fd < 0) {
		out_fmt("oamd: netlink open for the driver calls failed: %d\n", (int)fd);
		drv_close();
		return -1;
	}
	drv_cmd_fd = (int)fd;
	return 0;
}

void drv_close(void)
{
	if (drv_fd >= 0) {
		nl_redirect(drv_fd, drv_tid, ODI_EPON_REDIRECT_TYPE, NL_ACT_DEREG,
			    ODI_EPON_FRAME_MAX);
		sys_close(drv_fd);
		drv_fd = -1;
	}
	if (drv_cmd_fd >= 0) {
		sys_close(drv_cmd_fd);
		drv_cmd_fd = -1;
	}
}

int drv_recv(unsigned *idx, unsigned *event, const uint8_t **frame, uint32_t *len)
{
	uint32_t n = 0;
	const uint8_t *p = drv_rx + NLMSG_HDR;
	long rc = nl_recv(drv_fd, drv_rx, sizeof drv_rx, &n);

	if (rc <= 0 || n < ODI_EPON_RX_PREFIX)
		return 0;
	if (p[0] != ODI_EPON_RX_OAM && p[0] != ODI_EPON_RX_EVENT)
		return 0;
	*idx = p[1];
	*event = p[2];
	*frame = p + ODI_EPON_RX_PREFIX;
	*len = n - ODI_EPON_RX_PREFIX;
	return p[0];
}

static int drv_send(unsigned kind, unsigned idx, const uint8_t *frame, uint32_t len)
{
	static uint8_t payload[ODI_EPON_TX_PREFIX + ODI_EPON_FRAME_MAX];
	uint32_t i;

	if (drv_fd < 0 || len > ODI_EPON_FRAME_MAX)
		return DRV_EIO;
	payload[0] = (uint8_t)kind;
	payload[1] = (uint8_t)idx;
	payload[2] = 0;
	payload[3] = 0;
	for (i = 0; i < len; i++)
		payload[ODI_EPON_TX_PREFIX + i] = frame[i];
	if (nl_send_payload(drv_fd, drv_tid, drv_tx, ODI_EPON_REDIRECT_TYPE, payload,
			    ODI_EPON_TX_PREFIX + len) < 0)
		return DRV_EIO;
	return 0;
}

int drv_send_oam(unsigned idx, const uint8_t *frame, uint32_t len)
{
	return drv_send(ODI_EPON_TX_OAM, idx, frame, len);
}

int drv_send_dying_gasp(unsigned idx, const uint8_t *frame, uint32_t len)
{
	return drv_send(ODI_EPON_TX_DYING_GASP, idx, frame, len);
}

static int drv_call(uint32_t cmd, void *arg, uint32_t len)
{
	int status = 0;

	if (drv_cmd_fd < 0)
		return DRV_EIO;
	if (nl_cmd_call(drv_cmd_fd, drv_cmd_tid, drv_scratch, cmd, arg, len, &status,
			DRV_CMD_TRIES, 0) != 0)
		return DRV_EIO;
	return status;
}

int drv_status(struct odi_epon_status *s)
{
	return drv_call(ODI_EPON_CMD_STATUS, s, sizeof *s);
}

int drv_llid_get(unsigned idx, struct odi_epon_llid_arg *a)
{
	a->idx = idx;
	return drv_call(ODI_EPON_CMD_LLID_GET, a, sizeof *a);
}

/* The entry as it is, without its LLID and its valid bit. */
int drv_llid_drop(unsigned idx)
{
	struct odi_epon_llid_arg a = { 0 };
	int rc = drv_llid_get(idx, &a);

	if (rc)
		return rc;
	a.valid = 0;
	a.llid = ODI_EPON_LLID_NONE;
	return drv_call(ODI_EPON_CMD_LLID_SET, &a, sizeof a);
}

int drv_register(unsigned idx, const uint8_t mac[6])
{
	struct odi_epon_register_arg a = { 0 };
	unsigned i;

	a.idx = idx;
	for (i = 0; i < 6; i++)
		a.mac[i] = mac[i];
	return drv_call(ODI_EPON_CMD_REGISTER, &a, sizeof a);
}

int drv_fec_get(int *us, int *ds)
{
	struct odi_epon_fec_arg a = { 0 };
	int rc = drv_call(ODI_EPON_CMD_FEC_GET, &a, sizeof a);

	if (rc)
		return rc;
	*us = (int)a.us;
	*ds = (int)a.ds;
	return 0;
}

/* Upstream only, as the stock firmware sets it on this chip: the
 * downstream direction is left as the MAC init has it. */
int drv_fec_us_set(int on)
{
	struct odi_epon_fec_arg a = { 0 };
	int us, ds, rc = drv_fec_get(&us, &ds);

	if (rc)
		return rc;
	a.us = on ? 1 : 0;
	a.ds = (uint32_t)ds;
	return drv_call(ODI_EPON_CMD_FEC_SET, &a, sizeof a);
}

int drv_churn_key(unsigned idx, unsigned key_idx, const uint8_t key[3])
{
	struct odi_epon_churn_arg a = { 0 };

	a.idx = idx;
	a.key_idx = key_idx;
	a.key[0] = key[0];
	a.key[1] = key[1];
	a.key[2] = key[2];
	return drv_call(ODI_EPON_CMD_CHURN_KEY, &a, sizeof a);
}

int drv_oam(unsigned idx, unsigned what)
{
	struct odi_epon_oam_arg a = { 0 };

	a.idx = idx;
	a.what = what;
	return drv_call(ODI_EPON_CMD_OAM, &a, sizeof a);
}

int drv_tx_power(uint32_t seconds)
{
	struct odi_epon_tx_power_arg a = { 0 };

	a.seconds = seconds;
	return drv_call(ODI_EPON_CMD_TX_POWER, &a, sizeof a);
}

int drv_optics(uint8_t out[10])
{
	unsigned i;

	for (i = 0; i < 5; i++) {
		/* Word-aligned: the kernel reads the first four bytes as one. */
		static uint32_t words[DRV_TRANSCEIVER_LEN / 4];
		uint8_t *b = (uint8_t *)words;
		unsigned k;
		int rc;

		for (k = 0; k < DRV_TRANSCEIVER_LEN; k++)
			b[k] = 0;
		oam_put32(b, DRV_DDM_TEMPERATURE + i);
		rc = drv_call(DRV_CMD_TRANSCEIVER, b, DRV_TRANSCEIVER_LEN);
		if (rc)
			return rc < 0 ? rc : DRV_EIO;
		out[2 * i] = b[4];
		out[2 * i + 1] = b[5];
	}
	return 0;
}

/* The counters of the switch: its own device, opened for the read and
 * closed again. The request number and the struct are the ones of the
 * kernel (odi_reg.h): _IOWR('S', 4, {port, counter, value}), 16 bytes. */
#define DRV_SW_DEV      "/dev/odi_sw"
#define DRV_SW_MIB_GET  0xC0105304UL

struct drv_mib {
	uint32_t port;
	uint32_t counter;
	uint64_t value;
};

int drv_counters(unsigned port, const uint8_t *counter, unsigned n, uint64_t *value)
{
	long fd = sys_open(DRV_SW_DEV, O_RDONLY);
	unsigned i;
	int rc = 0;

	if (fd < 0)
		return DRV_EIO;
	for (i = 0; i < n; i++) {
		struct drv_mib m = { port, counter[i], 0 };

		if (sys_ioctl((int)fd, DRV_SW_MIB_GET, &m) < 0) {
			rc = DRV_EIO;
			break;
		}
		value[i] = m.value;
	}
	sys_close((int)fd);
	return rc;
}

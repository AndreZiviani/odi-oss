/* SPDX-FileCopyrightText: 2026 The odi-oss contributors */
/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The CTC extended OAM of one logical link: what an EPON OLT of the China
 * Telecom family provisions an ONU with, as an extension of link.h (struct
 * oam_org).
 *
 * What it answers is what the stock firmware of this stick answers, as
 * observed from outside: the extended discovery that settles the version
 * (0x01, 0x13, 0x20, 0x21, 0x30), then the Organization Specific OAMPDUs
 * the OLT sends once it has: variable get and set, ONU authentication by
 * LOID and password, software download, churning, DBA thresholds and the
 * alarm settings.
 *
 * What it does with it is this image's decision, attribute by attribute
 * (ctc.c has the table; docs/EPON.md the list for a user):
 *
 *   - the identity and capability attributes say what this stick is;
 *   - FEC, the churning key and the laser-off request reach the EPON MAC;
 *   - every setting of the data path (the VLAN mode of the port, rate
 *     limits, classification, multicast control, the queue set-up of the
 *     service SLA) is kept, read back and acknowledged, and not programmed:
 *     the port stays the transparent bridge the boot made it, which is what
 *     a stock stick with its factory settings ends up as too, because those
 *     settings turn every VLAN mode the OLT asks for into the transparent
 *     one;
 *   - nothing the OLT sends can take the host port down, reboot the stick
 *     (unless EPON_ACCEPT_REBOOT says so) or write its flash: a software
 *     download is received, checked for its length and thrown away.
 *
 * No syscall, no clock: the hardware and the rest of the system are the
 * ctc_env calls. test/epon_ctc_test.c runs it on the host.
 */
#ifndef ODI_EPON_CTC_H
#define ODI_EPON_CTC_H

#include "link.h"
#include "util.h"

/* The extended opcodes of an Organization Specific OAMPDU. */
#define CTC_OP_GET_REQ      0x01
#define CTC_OP_GET_RESP     0x02
#define CTC_OP_SET_REQ      0x03
#define CTC_OP_SET_RESP     0x04
#define CTC_OP_AUTH         0x05
#define CTC_OP_SWDL         0x06
#define CTC_OP_CHURNING     0x09
#define CTC_OP_DBA          0x0a
#define CTC_OP_EVENT        0xff

/* Branches of a variable descriptor, and the two instance forms. */
#define CTC_BR_STD_ATTR     0x07
#define CTC_BR_STD_ACT      0x09
#define CTC_BR_EXT_ATTR     0xc7
#define CTC_BR_EXT_ACT      0xc9
#define CTC_BR_INST_OLD     0x36
#define CTC_BR_INST_NEW     0x37

/* The status a Set Response carries for a variable. */
#define CTC_SET_OK          0x80
#define CTC_SET_BAD_PARAM   0x86
#define CTC_SET_NO_RESOURCE 0x87

#define CTC_PORT_ETH        0x01
#define CTC_PORT_PON        0x80
#define CTC_PORT_ALL        0xffffu
#define CTC_UNI_PORTS       1u          /* the host port */

/* What the rest of the system does for this file. Each returns 0 or a
 * negative number on failure unless it says otherwise; any may be NULL,
 * which reads as a failure. */
struct ctc_env {
	void *ctx;
	/* Upstream FEC of the link: 1 on, 0 off, negative unknown. */
	int (*fec_get)(void *ctx, unsigned idx);
	int (*fec_set)(void *ctx, unsigned idx, int on);
	int (*churn_key)(void *ctx, unsigned idx, unsigned key_idx, const uint8_t key[3]);
	/* The laser off for seconds (0xffff: until told), 0 on again. */
	int (*tx_power)(void *ctx, uint32_t seconds);
	/* The five diagnostic values of the transceiver, two bytes each as
	 * the module gives them: temperature, supply voltage, bias current,
	 * transmit power, receive power. */
	int (*optics)(void *ctx, uint8_t out[10]);
	/* The host port: 1 link, 0 none, negative unknown. */
	int (*uni_link)(void *ctx);
	uint32_t (*random)(void *ctx);
	/* The OLT reset the ONU and this image lets it: reboot, once the
	 * answer has left. */
	void (*reboot)(void *ctx);
	/* Something worth a line in the log. */
	void (*note)(void *ctx, const char *what);
};

#define CTC_LOID_MAX        24
#define CTC_PASSWD_MAX      12

/* What this ONU says it is. Strings are NUL-terminated and may be shorter
 * than their field. */
struct ctc_cfg {
	uint8_t oui[3];                 /* registered under; 11:11:11 */
	char vendor_id[5];              /* 4 characters */
	char model[5];                  /* 4 */
	char hw_ver[9];                 /* 8 */
	char sw_ver[17];                /* 16 */
	char ext_model[17];             /* 16, version 0x30 only */
	char fw_ver[40];                /* the firmware version text */
	char loid[CTC_LOID_MAX + 1];
	char passwd[CTC_PASSWD_MAX + 1];
	uint8_t chip_rev;
	uint8_t accept_reboot;          /* 0 refuse, 1 reboot, 2 say yes and stay */
	uint8_t swdl_reject;            /* 1: refuse a software download */
};

/* An object instance of a request: the port, LLID or PON interface the
 * descriptors after it are about. */
struct ctc_inst {
	uint8_t  valid;
	uint8_t  branch;                /* CTC_BR_INST_OLD or _NEW */
	uint16_t leaf;                  /* 1 port, 3 LLID, 4 PON IF */
	uint8_t  ptype;                 /* port: CTC_PORT_* */
	uint16_t port;                  /* port number, CTC_PORT_ALL for all */
	uint32_t raw;                   /* the value as received */
};

/* Alarms: 5 of the ONU, 0x0101..0x0134 of the PON interface, 0x0301..0x0327
 * of the port. Their admin state and thresholds are kept and read back;
 * this image raises none. */
#define CTC_ALARMS          (5u + 52u + 39u)

#define CTC_CLASS_RULES     8
#define CTC_CLASS_RULE_MAX  25          /* one rule with one 16-byte entry */
#define CTC_MC_VLANS        16
#define CTC_DBA_SETS        3
#define CTC_VLAN_MAX        200         /* a VLAN configuration as received */
#define CTC_SLA_MAX         88          /* 8 services */

enum ctc_auth {
	CTC_AUTH_NONE = 0,              /* the OLT never asked */
	CTC_AUTH_WAITING,               /* asked, or registered anew: no verdict yet */
	CTC_AUTH_OK,
	CTC_AUTH_FAILED,
};

struct ctc_counters {
	uint32_t get_req, set_req, auth, swdl, churning, dba, event;
	uint32_t unknown_op;
	uint32_t get_vars, get_unknown;
	uint32_t set_vars, set_unknown, set_refused;
	uint32_t hw_errors;
	uint32_t swdl_images, swdl_bytes;
	uint32_t resets_refused, resets_done;
};

#define CTC_SETS            16      /* places for the settings an OLT gave that are kept, not programmed */

struct ctc {
	const struct ctc_cfg *cfg;
	const struct ctc_env *env;
	uint8_t idx;
	uint8_t mac[6];

	/* Extended discovery. */
	uint8_t disc_state;             /* 1 waiting, 2 offered, 3 agreed */
	uint8_t version;                /* agreed, 0 before */
	uint8_t tlv_ext, tlv_ver, tlv_list;     /* of the TLV being answered */
	uint8_t tlv_oui[3];

	/* Authentication. */
	uint8_t auth;                   /* enum ctc_auth */
	uint8_t auth_fail_type;
	uint8_t sets_unauthed;

	/* Churning. */
	uint8_t churn_idx;
	uint8_t churn_key[3];
	uint8_t churn_any;

	/* DBA thresholds, kept and echoed. */
	uint8_t dba_n;                  /* queue sets, 2..4 */
	struct {
		uint8_t bitmap;
		uint16_t th[8];
	} dba[CTC_DBA_SETS];

	/* Settings kept for the OLT to read back. */
	uint8_t holdover_on;
	uint16_t holdover_ms;
	uint8_t power_saving[6];
	uint8_t pause;
	uint8_t voip;
	uint8_t policing[10], policing_len;
	uint8_t ds_rate[7], ds_rate_len;
	uint32_t loop_detect;
	uint32_t aging_s;
	uint8_t vlan[CTC_VLAN_MAX];
	uint16_t vlan_len;
	uint8_t sla[CTC_SLA_MAX];
	uint8_t sla_len;
	uint8_t class_rule[CTC_CLASS_RULES][CTC_CLASS_RULE_MAX];
	uint8_t class_len[CTC_CLASS_RULES];
	uint16_t mc_vlan[CTC_MC_VLANS];
	uint8_t mc_vlans;
	uint8_t mc_tag_oper;
	uint8_t mc_switch;
	uint8_t mc_group_max;
	uint8_t fast_leave;             /* 1 off, 2 on */
	uint8_t pm_on;
	uint32_t pm_period;
	uint8_t alarm_on[(CTC_ALARMS + 7) / 8];
	uint32_t alarm_raise[CTC_ALARMS];
	uint32_t alarm_clear[CTC_ALARMS];

	/* Software download: one image at a time, never kept. */
	uint8_t swdl_state;             /* 0 idle, 1 asked, 2 receiving, 4 complete */
	uint16_t swdl_block;
	uint32_t swdl_got;

	uint8_t reboot_pending;         /* the answer first, then env->reboot */
	uint32_t reboot_at_ms;

	/* The settings of the OLT that are kept and not programmed, told as
	 * the other extensions tell theirs (util.h). */
	struct util u;
	struct util_set set[CTC_SETS];
	struct ctc_counters cnt;
};

/* The state a link starts with. */
void ctc_init(struct ctc *c, unsigned idx, const uint8_t mac[6],
	      const struct ctc_cfg *cfg, const struct ctc_env *env);

/* The extension, for oam_link_org_add(): o is filled, c is its priv. */
void ctc_org(struct oam_org *o, struct ctc *c);

/* The four handlers of struct oam_org, for a test to call directly. */
uint32_t ctc_info(struct oam_link *l, void *priv, const uint8_t *body, uint32_t blen,
		  uint8_t *out, uint32_t room);
uint32_t ctc_pdu(struct oam_link *l, void *priv, const uint8_t *data, uint32_t len,
		 uint8_t *out, uint32_t room, uint32_t now_ms);
void ctc_reset(struct oam_link *l, void *priv);
void ctc_tick(struct oam_link *l, void *priv, uint32_t now_ms);

/* An object instance out of a request, for the extensions that share the
 * CTC descriptor grammar (cortina.c): the old form (one byte, a port) and the
 * new one (four bytes: a port, an LLID or a PON interface). in->valid says
 * whether it parsed. */
void ctc_inst_old(struct ctc_inst *in, uint16_t leaf, uint8_t v);
void ctc_inst_new(struct ctc_inst *in, uint16_t leaf, const uint8_t *b);
/* The "every port" instance; and the one port this stick has. */
int ctc_inst_all_ports(const struct ctc_inst *in);
int ctc_inst_uni(const struct ctc_inst *in);

/* Whether (oui, version) is one this end speaks. */
int ctc_version_supported(const uint8_t oui[3], uint8_t version);

#endif

// SPDX-FileCopyrightText: 2026 The odi-oss contributors
// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * odi_epon_hw.c -- the EPON MAC register sequences. odi_epon_hw.h has the
 * registers and the contract; the register accessors are those of
 * odi_switch_reg.h in the kernel and of test/odi_switch_mock.h in the host
 * unity build.
 */
#include "odi_epon_hw.h"
#include "odi_switch_dal.h"
#include "odi_switch_reg.h"

#ifdef __KERNEL__
#include <linux/errno.h>
#else
#include <errno.h>
#endif

static void epon_rmw(uint32_t off, uint32_t mask, uint32_t val)
{
	uint32_t v = odi_reg_read(off);

	odi_reg_write(off, (v & ~mask) | (val & mask));
}

static void epon_entry_read(unsigned int idx, uint32_t w[ODI_EPON_LLID_ENTRY_WORDS])
{
	unsigned int i;

	for (i = 0; i < ODI_EPON_LLID_ENTRY_WORDS; i++)
		w[i] = odi_reg_read(ODI_EPON_LLID_ENTRY(idx) + 4U * i);
}

static void epon_entry_write(unsigned int idx, const uint32_t w[ODI_EPON_LLID_ENTRY_WORDS])
{
	unsigned int i;

	for (i = 0; i < ODI_EPON_LLID_ENTRY_WORDS; i++)
		odi_reg_write(ODI_EPON_LLID_ENTRY(idx) + 4U * i, w[i]);
}

void odi_epon_hw_llid_get(struct odi_epon_llid *e)
{
	uint32_t w[ODI_EPON_LLID_ENTRY_WORDS];
	unsigned int idx = e->idx & (ODI_EPON_LLIDS - 1U);

	epon_entry_read(idx, w);
	e->llid = (uint16_t)(w[2] & ODI_EPON_LLID_W2_LLID);
	e->valid = (w[2] & ODI_EPON_LLID_W2_VALID) ? 1 : 0;
	e->mac[0] = (uint8_t)(w[0] >> 8);
	e->mac[1] = (uint8_t)w[0];
	e->mac[2] = (uint8_t)(w[1] >> 24);
	e->mac[3] = (uint8_t)(w[1] >> 16);
	e->mac[4] = (uint8_t)(w[1] >> 8);
	e->mac[5] = (uint8_t)w[1];
}

int odi_epon_hw_any_llid(void)
{
	unsigned int idx;
	int any = 0;

	/* Every entry is read, as the stock driver reads them. */
	for (idx = 0; idx < ODI_EPON_LLIDS; idx++) {
		uint32_t w[ODI_EPON_LLID_ENTRY_WORDS];

		epon_entry_read(idx, w);
		if (w[2] & ODI_EPON_LLID_W2_VALID)
			any = 1;
	}
	return any;
}

void odi_epon_hw_llid_flows(unsigned int idx, int on)
{
	uint32_t first, i;

	if (idx >= ODI_EPON_LLIDS || (idx & 1U))
		return;
	first = odi_epon_llid_data_flow(idx);
	for (i = 0; i < ODI_EPON_LLID_DATA_FLOWS; i++)
		odi_sw_ponq_sidvalid_set(first + i, on);
}

int odi_epon_hw_llid_set(const struct odi_epon_llid *e)
{
	uint32_t w[ODI_EPON_LLID_ENTRY_WORDS];
	unsigned int idx = e->idx;
	int rc = 0;

	if (idx >= ODI_EPON_LLIDS)
		return -EINVAL;

	/* The LLID and the valid bit, with the address the entry holds. */
	epon_entry_read(idx, w);
	w[2] &= ~(ODI_EPON_LLID_W2_LLID | ODI_EPON_LLID_W2_VALID);
	w[2] |= e->llid & ODI_EPON_LLID_W2_LLID;
	if (e->valid)
		w[2] |= ODI_EPON_LLID_W2_VALID;
	epon_entry_write(idx, w);

	if (!e->valid)
		odi_epon_hw_llid_flows(idx, 0);

	/* Then the address. */
	epon_entry_read(idx, w);
	w[0] = (w[0] & ~ODI_EPON_LLID_W0_MAC_HI) | ((uint32_t)e->mac[0] << 8) | e->mac[1];
	w[1] = ((uint32_t)e->mac[2] << 24) | ((uint32_t)e->mac[3] << 16) |
	       ((uint32_t)e->mac[4] << 8) | e->mac[5];
	epon_entry_write(idx, w);

	/* With the last link gone, the dying gasp frame that was queued for
	 * it must not be sent for another one.
	 */
	if (!e->valid && !odi_epon_hw_any_llid())
		rc = odi_sw_ponq_queue_drain(ODI_EPON_DYING_GASP_FLOW);
	return rc;
}

void odi_epon_hw_register(unsigned int idx, uint8_t rnd, uint16_t seed,
			  void (*udelay)(uint32_t usecs))
{
	epon_rmw(ODI_EPON_REG_LLID_IDX_OFF, ODI_EPON_REG_LLID_IDX_MASK, idx);
	/* The pending grants as they stand: the stock caller reads them and
	 * writes them back.
	 */
	epon_rmw(ODI_EPON_REG_REQUEST_OFF, ODI_EPON_REG_REQUEST_PENDING_GRANTS,
		 odi_reg_read(ODI_EPON_REG_REQUEST_OFF));
	odi_epon_hw_irq_enable(ODI_EPON_IRQ_REGISTER, 1);

	if (!odi_epon_hw_any_llid()) {
		epon_rmw(ODI_EPON_REG_REQUEST_OFF, ODI_EPON_REG_REQUEST_GO, 0);
		if (udelay)
			udelay(rnd & ODI_EPON_REG_BACKOFF_MASK);
		epon_rmw(ODI_EPON_RX_RESET_OFF, ODI_EPON_RX_RESET_HOLD, ODI_EPON_RX_RESET_HOLD);
		epon_rmw(ODI_EPON_RX_RESET_PULSE_OFF, ODI_EPON_RX_RESET_PULSE, 0);
		epon_rmw(ODI_EPON_RX_RESET_PULSE_OFF, ODI_EPON_RX_RESET_PULSE, ODI_EPON_RX_RESET_PULSE);
		epon_rmw(ODI_EPON_RX_RESET_OFF, ODI_EPON_RX_RESET_HOLD, 0);
		epon_rmw(ODI_EPON_DISCOVERY_SEED_OFF, ODI_EPON_DISCOVERY_SEED_MASK, seed);
		epon_rmw(ODI_EPON_MPCP_CTL_OFF, ODI_EPON_MPCP_CTL_BIT13, 0);
		epon_rmw(ODI_EPON_MPCP_CTL_OFF, ODI_EPON_MPCP_CTL_BIT13, ODI_EPON_MPCP_CTL_BIT13);
		odi_reg_write(ODI_EPON_MPCP_SYNC_OFF,
			      odi_reg_read(ODI_EPON_MPCP_SYNC_OFF) | ODI_EPON_MPCP_SYNC_BIT1);
		odi_reg_write(ODI_EPON_MPCP_SYNC_OFF,
			      odi_reg_read(ODI_EPON_MPCP_SYNC_OFF) & ~ODI_EPON_MPCP_SYNC_BIT1);
	}
	epon_rmw(ODI_EPON_REG_REQUEST_OFF, ODI_EPON_REG_REQUEST_GO, ODI_EPON_REG_REQUEST_GO);
}

void odi_epon_hw_gate_trap(int on)
{
	epon_rmw(ODI_EPON_MPCP_ACTION_OFF, ODI_EPON_MPCP_GATE_TO_CPU,
		 on ? ODI_EPON_MPCP_GATE_TO_CPU : 0);
}

uint32_t odi_epon_hw_span_ms(uint32_t from_ts, uint32_t to_ts, uint32_t held_ms)
{
	uint32_t ms = (to_ts - from_ts) / ODI_EPON_TQ_PER_MS;
	uint32_t turns;
	uint64_t all;

	if (held_ms <= ms)
		return ms;
	/* To the nearest turn. */
	turns = (held_ms - ms) / ODI_EPON_TS_TURN_MS;
	if ((held_ms - ms) % ODI_EPON_TS_TURN_MS >= ODI_EPON_TS_TURN_MS / 2U)
		turns++;
	all = (uint64_t)turns * ODI_EPON_TS_TURN_MS + ms +
	      turns / 1000U * ODI_EPON_TS_TURN_UMS +
	      turns % 1000U * ODI_EPON_TS_TURN_UMS / 1000U;
	return all > 0xffffffffULL ? 0xffffffffU : (uint32_t)all;
}

int odi_epon_hw_irq_take(enum odi_epon_irq_src src)
{
	uint32_t bit = odi_epon_irq_status_bit(src);
	uint32_t v = odi_reg_read(ODI_EPON_IRQ_OFF);

	if (v & bit)
		return 0;
	odi_reg_write(ODI_EPON_IRQ_OFF, v | bit);
	return 1;
}

void odi_epon_hw_irq_enable(enum odi_epon_irq_src src, int on)
{
	uint32_t bit = odi_epon_irq_enable_bit(src);

	epon_rmw(ODI_EPON_IRQ_OFF, bit, on ? bit : 0);
}

int odi_epon_hw_los(void)
{
	uint32_t v = odi_reg_read(ODI_EPON_SIGNAL_OFF);

	return ((v >> ODI_EPON_SIGNAL_SHIFT) & ODI_EPON_SIGNAL_MASK) != ODI_EPON_SIGNAL_SYNC;
}

int odi_epon_hw_los_debounced(void (*udelay)(uint32_t usecs))
{
	unsigned int n, same = 0;
	int los = 1, last = -1;

	for (n = 0; n < ODI_EPON_LOS_MAX_SAMPLES; n++) {
		if (udelay)
			udelay(ODI_EPON_LOS_SAMPLE_US);
		los = odi_epon_hw_los();
		same = (los == last) ? same + 1U : 0U;
		last = los;
		if (same >= ODI_EPON_LOS_STABLE_SAMPLES)
			break;
	}
	return los;
}

void odi_epon_hw_rx_state(struct odi_epon_rx_state *rx)
{
	uint32_t v = odi_reg_read(ODI_EPON_SIGNAL_OFF);

	rx->detect = (v & ODI_EPON_SIGNAL_DETECT) ? 1 : 0;
	rx->sync = (v & ODI_EPON_SIGNAL_SYNC_BIT) ? 1 : 0;
	rx->state = (uint16_t)(v & ODI_EPON_SIGNAL_STATE_MASK);
}

void odi_epon_hw_cdr_reset(void (*delay)(uint32_t usecs))
{
	epon_rmw(ODI_EPON_CDR_HOLD_OFF, ODI_EPON_CDR_HOLD, 0);
	if (delay)
		delay(ODI_EPON_CDR_HOLD_US);
	epon_rmw(ODI_EPON_CDR_RESET_OFF, ODI_EPON_CDR_RESET, 0);
	if (delay)
		delay(ODI_EPON_CDR_RESET_US);
	epon_rmw(ODI_EPON_CDR_RESET_OFF, ODI_EPON_CDR_RESET, ODI_EPON_CDR_RESET);
	if (delay)
		delay(ODI_EPON_CDR_HOLD_US);
	epon_rmw(ODI_EPON_CDR_HOLD_OFF, ODI_EPON_CDR_HOLD, ODI_EPON_CDR_HOLD);
}

int odi_epon_hw_cdr_watch(struct odi_epon_cdr_watch *w, uint32_t now_ms,
			  void (*delay)(uint32_t usecs), struct odi_epon_rx_state *rx)
{
	struct odi_epon_rx_state s;

	odi_epon_hw_rx_state(&s);
	if (rx)
		*rx = s;
	if (!s.detect || s.sync) {
		w->waiting = 0;
		return 0;
	}
	if (!w->waiting) {
		w->waiting = 1;
		w->since_ms = now_ms;
		return 0;
	}
	if ((uint32_t)(now_ms - w->since_ms) < ODI_EPON_CDR_PERIOD_MS)
		return 0;
	odi_epon_hw_cdr_reset(delay);
	w->since_ms = now_ms;
	w->resets++;
	return 1;
}

void odi_epon_hw_los_drop(void)
{
	unsigned int idx;

	for (idx = 0; idx < ODI_EPON_LLIDS; idx += 2U) {
		struct odi_epon_llid e = { .idx = (uint8_t)idx };

		odi_epon_hw_llid_get(&e);
		e.valid = 0;
		e.llid = ODI_EPON_LLID_NONE;
		(void)odi_epon_hw_llid_set(&e);
	}
}

void odi_epon_hw_irq_service(struct odi_epon_irq_events *ev, int open_flows,
			     void (*udelay)(uint32_t usecs))
{
	ev->registered = 0;
	ev->reg_idx = 0;
	ev->reg_failed = 0;
	ev->los_changed = 0;
	ev->los = 0;
	ev->llid_flags = 0;
	ev->others = 0;

	if (odi_epon_hw_irq_take(ODI_EPON_IRQ_REGISTER)) {
		/* Disabled until the next request enables it. */
		odi_epon_hw_irq_enable(ODI_EPON_IRQ_REGISTER, 0);
		if (odi_reg_read(ODI_EPON_IRQ_OFF) & ODI_EPON_IRQ_REGISTER_OK) {
			ev->reg_idx = (uint8_t)(odi_reg_read(ODI_EPON_REG_LLID_IDX_OFF) &
						ODI_EPON_REG_LLID_IDX_MASK);
			ev->registered = 1;
			if (open_flows)
				odi_epon_hw_llid_flows(ev->reg_idx, 1);
		} else {
			ev->reg_failed = 1;
		}
	}
	if (odi_epon_hw_irq_take(ODI_EPON_IRQ_SRC0))
		ev->others |= 1U << ODI_EPON_IRQ_SRC0;
	if (odi_epon_hw_irq_take(ODI_EPON_IRQ_LLID)) {
		uint32_t v = odi_reg_read(ODI_EPON_IRQ_OFF);

		ev->llid_flags = (uint8_t)((v & ODI_EPON_IRQ_LLID_FLAGS) >>
					   ODI_EPON_IRQ_LLID_FLAGS_SHIFT);
		epon_rmw(ODI_EPON_IRQ_OFF, ODI_EPON_IRQ_LLID_FLAGS, 0);
	}
	if (odi_epon_hw_irq_take(ODI_EPON_IRQ_LOS)) {
		odi_epon_hw_irq_enable(ODI_EPON_IRQ_LOS, 0);
		ev->los = (uint8_t)odi_epon_hw_los_debounced(udelay);
		ev->los_changed = 1;
		if (ev->los)
			odi_epon_hw_los_drop();
		odi_epon_hw_irq_enable(ODI_EPON_IRQ_LOS, 1);
	}
	if (odi_epon_hw_irq_take(ODI_EPON_IRQ_SRC4))
		ev->others |= 1U << ODI_EPON_IRQ_SRC4;
	if (odi_epon_hw_irq_take(ODI_EPON_IRQ_SRC5))
		ev->others |= 1U << ODI_EPON_IRQ_SRC5;
}

void odi_epon_hw_fec_get(int *us, int *ds)
{
	uint32_t v = odi_reg_read(ODI_EPON_FEC_CTL_OFF);

	*us = (v & ODI_EPON_FEC_CTL_US_ON) ? 1 : 0;
	*ds = (v & ODI_EPON_FEC_CTL_DS_OFF) ? 0 : 1;
}

void odi_epon_hw_fec_us_set(int on)
{
	if (on) {
		epon_rmw(ODI_EPON_FEC_US_QUEUE_OFF, ODI_EPON_FEC_US_QUEUE_ON, ODI_EPON_FEC_US_QUEUE_ON);
		epon_rmw(ODI_EPON_FEC_CTL_OFF, ODI_EPON_FEC_CTL_US_ON, ODI_EPON_FEC_CTL_US_ON);
		epon_rmw(ODI_EPON_FEC_US_SERDES_OFF, ODI_EPON_FEC_US_SERDES_MASK,
			 ODI_EPON_FEC_US_SERDES_MASK);
	} else {
		epon_rmw(ODI_EPON_FEC_CTL_OFF, ODI_EPON_FEC_CTL_US_ON, 0);
		epon_rmw(ODI_EPON_FEC_US_QUEUE_OFF, ODI_EPON_FEC_US_QUEUE_ON, 0);
		epon_rmw(ODI_EPON_FEC_US_SERDES_OFF, ODI_EPON_FEC_US_SERDES_MASK, 0);
	}
}

void odi_epon_hw_fec_ds_set(int on)
{
	epon_rmw(ODI_EPON_RX_RESET_PULSE_OFF, ODI_EPON_RX_RESET_PULSE, 0);
	epon_rmw(ODI_EPON_FEC_CTL_OFF, ODI_EPON_FEC_CTL_DS_OFF, on ? 0 : ODI_EPON_FEC_CTL_DS_OFF);
	epon_rmw(ODI_EPON_RX_RESET_PULSE_OFF, ODI_EPON_RX_RESET_PULSE, ODI_EPON_RX_RESET_PULSE);
	epon_rmw(ODI_EPON_FEC_DS_OVERHEAD_OFF, ODI_EPON_FEC_DS_OVERHEAD_MASK,
		 on ? ODI_EPON_FEC_DS_OVERHEAD_ON : 0);
	/* The receive path is reset around the change, as on a registration
	 * request.
	 */
	epon_rmw(ODI_EPON_RX_RESET_OFF, ODI_EPON_RX_RESET_HOLD, ODI_EPON_RX_RESET_HOLD);
	epon_rmw(ODI_EPON_RX_RESET_PULSE_OFF, ODI_EPON_RX_RESET_PULSE, 0);
	epon_rmw(ODI_EPON_RX_RESET_PULSE_OFF, ODI_EPON_RX_RESET_PULSE, ODI_EPON_RX_RESET_PULSE);
	epon_rmw(ODI_EPON_RX_RESET_OFF, ODI_EPON_RX_RESET_HOLD, 0);
}

int odi_epon_hw_churn_key_set(unsigned int idx, unsigned int key_idx, const uint8_t key[3])
{
	uint32_t v = ((uint32_t)key[0] << 16) | ((uint32_t)key[1] << 8) | key[2];

	if (idx >= ODI_EPON_LLIDS || key_idx > 1U)
		return -EINVAL;
	epon_rmw(key_idx ? ODI_EPON_CHURN_KEY1(idx) : ODI_EPON_CHURN_KEY0(idx),
		 ODI_EPON_CHURN_KEY_MASK, v);
	return 0;
}

void odi_epon_hw_oam_up(void)
{
	epon_rmw(ODI_EPON_OAM_MUX_OFF, ODI_EPON_OAM_PON_MASK, 0);
}

void odi_epon_hw_oam_loopback(int on)
{
	epon_rmw(ODI_EPON_OAM_PARSER_OFF, ODI_EPON_OAM_PON_MASK,
		 (on ? 1U : 0U) << ODI_EPON_OAM_PON_SHIFT);
}

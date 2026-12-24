/*
 * Copyright (C) 2006-2018, Marvell International Ltd.
 *
 * This software file (the "File") is distributed by Marvell International
 * Ltd. under the terms of the GNU General Public License Version 2, June 1991
 * (the "License").  You may use, redistribute and/or modify this File in
 * accordance with the terms and conditions of the License, a copy of which
 * is available by writing to the Free Software Foundation, Inc.
 *
 * THE FILE IS DISTRIBUTED AS-IS, WITHOUT WARRANTY OF ANY KIND, AND THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE
 * ARE EXPRESSLY DISCLAIMED.  The License provides additional details about
 * this warranty disclaimer.
 */

/* Description:  This file implements mac80211 related functions. */

#include <linux/etherdevice.h>

#include "sysadpt.h"
#include "core.h"
#include "utils.h"
#include "hif/fwcmd.h"
#include "hif/hif-ops.h"

#define MAX_AMPDU_ATTEMPTS  5

static const struct ieee80211_rate mwl_rates_24[] = {
	{ .bitrate = 10, .hw_value = 2, },
	{ .bitrate = 20, .hw_value = 4, },
	{ .bitrate = 55, .hw_value = 11, },
	{ .bitrate = 110, .hw_value = 22, },
	{ .bitrate = 220, .hw_value = 44, },
	{ .bitrate = 60, .hw_value = 12, },
	{ .bitrate = 90, .hw_value = 18, },
	{ .bitrate = 120, .hw_value = 24, },
	{ .bitrate = 180, .hw_value = 36, },
	{ .bitrate = 240, .hw_value = 48, },
	{ .bitrate = 360, .hw_value = 72, },
	{ .bitrate = 480, .hw_value = 96, },
	{ .bitrate = 540, .hw_value = 108, },
};

static const struct ieee80211_rate mwl_rates_50[] = {
	{ .bitrate = 60, .hw_value = 12, },
	{ .bitrate = 90, .hw_value = 18, },
	{ .bitrate = 120, .hw_value = 24, },
	{ .bitrate = 180, .hw_value = 36, },
	{ .bitrate = 240, .hw_value = 48, },
	{ .bitrate = 360, .hw_value = 72, },
	{ .bitrate = 480, .hw_value = 96, },
	{ .bitrate = 540, .hw_value = 108, },
};

static void mwl_get_rateinfo(struct mwl_priv *priv, u8 *addr,
			     struct mwl_sta *sta_info)
{
	int table_size = (sizeof(__le32) * 2 * SYSADPT_MAX_RATE_ADAPT_RATES);
	u8 *rate_table, *rate_idx;
	u32 rate_info;
	struct mwl_tx_hist_data *tx_hist_data;
	int ret, idx;

	rate_table = kzalloc(table_size, GFP_KERNEL);
	if (!rate_table)
		return;

	ret = mwl_fwcmd_get_ratetable(priv->hw, addr, rate_table,
				      table_size, 0);
	if (ret) {
		kfree(rate_table);
		return;
	}

	idx = 0;
	rate_idx = rate_table;
	rate_info = le32_to_cpu(*(__le32 *)rate_idx);
	tx_hist_data = &sta_info->tx_hist.su_rate[0];
	while (rate_info) {
		if (idx < SYSADPT_MAX_RATE_ADAPT_RATES)
			tx_hist_data[idx].rateinfo = rate_info;
		idx++;
		rate_idx += (2 * sizeof(__le32));
		rate_info = le32_to_cpu(*(__le32 *)rate_idx);
	}

	kfree(rate_table);
}

#define MWL_BCQ_MAX	512

/* Software beacons must go out at TBTT (TSF multiple of the beacon
 * interval): power-save clients wake up then and drop the AP after a few
 * missed beacons.
 *
 * 88W8864: the free-running 1 MHz TSF the hardware stamps into beacons is
 * at chip address 0x8000A600 (low word, high word at +4), read through
 * MEM_ADDR_ACCESS.  Other chips: address unknown, beacons stay unaligned
 * (do not guess - reading unmapped registers hangs the chip).
 *
 * The MEM_ADDR_ACCESS round trip is ~9 ms, but the firmware samples the
 * TSF at a fixed point inside it: the offset is stable to ~10 us and its
 * constant bias is part of the lead below.  Samples whose round trip is
 * well above the usual one (preempted host, busy firmware) are dropped.
 *
 * Measured on 88W8864: a beacon handed to the firmware leaves ~4.5 ms
 * later (then ~1.4 ms per extra BSS at 1 Mb/s), and beacons queued right
 * at the firmware's own TBTT get re-sent several times, hence the lead.
 */
#define MWL8864_TSF_ADDR	0x8000A600
#define MWL_TSF_RTT_SLACK_NS	(2 * NSEC_PER_MSEC)
#define MWL_TSF_MAX_STEP_US	1000

static bool bcn_tbtt_align = true;
module_param(bcn_tbtt_align, bool, 0644);
MODULE_PARM_DESC(bcn_tbtt_align, "align software beacons to TBTT (88W8864)");

static int bcn_lead_us = 4000;
module_param(bcn_lead_us, int, 0644);
MODULE_PARM_DESC(bcn_lead_us, "queue software beacons this many us before TBTT");

/* One TSF sample: offset (TSF - CLOCK_MONOTONIC, us) and the round trip
 * of the firmware command, which bounds its error.
 */
static int mwl_tsf_sample(struct mwl_priv *priv, s64 *off, u64 *rtt)
{
	u32 val[2] = { 0, 0 };
	u64 t1, t2;

	t1 = ktime_get_ns();
	if (mwl_fwcmd_get_addr_value(priv->hw, MWL8864_TSF_ADDR, 2, val,
				     WL_GET))
		return -EIO;
	t2 = ktime_get_ns();

	/* low word about to wrap: low and high may straddle it */
	if (val[0] >= 0xFFF00000)
		return -EAGAIN;

	*off = (s64)(((u64)val[1] << 32) | val[0]) -
	       (s64)div_u64(t1 + t2, 2000);
	*rtt = t2 - t1;
	return 0;
}

static void mwl_tsf_sync_work(struct work_struct *work)
{
	struct mwl_priv *priv = container_of(work, struct mwl_priv,
					     tsf_work.work);
	u64 rtt, best_rtt = U64_MAX;
	s64 off, best = 0;
	int i;

	if (!bcn_tbtt_align || !priv->open_fw) {
		WRITE_ONCE(priv->tsf_valid, false);
		goto out;
	}

	/* keep the sample with the shortest command round trip */
	for (i = 0; i < 3; i++) {
		if (!mwl_tsf_sample(priv, &off, &rtt) && rtt < best_rtt) {
			best_rtt = rtt;
			best = off;
		}
	}
	if (best_rtt == U64_MAX)
		goto out;
	/* track the usual round trip (EWMA, 1/8) and drop clear outliers */
	if (!priv->tsf_rtt_avg_ns)
		priv->tsf_rtt_avg_ns = best_rtt;
	if (best_rtt > priv->tsf_rtt_avg_ns + MWL_TSF_RTT_SLACK_NS)
		goto out;		/* keep the previous offset */
	priv->tsf_rtt_avg_ns = priv->tsf_rtt_avg_ns -
			       (priv->tsf_rtt_avg_ns >> 3) + (best_rtt >> 3);

	/* TSF vs. host clock drift is a few ppm: a step larger than 1 ms
	 * is either a glitch or a real TSF reset; accept it only once it
	 * is seen twice in a row.
	 */
	if (priv->tsf_valid &&
	    abs(best - priv->tsf_off_us) > MWL_TSF_MAX_STEP_US &&
	    abs(best - priv->tsf_cand_us) > MWL_TSF_MAX_STEP_US) {
		priv->tsf_cand_us = best;
		goto out;
	}

	WRITE_ONCE(priv->tsf_off_us, best);
	priv->tsf_cand_us = best;
	WRITE_ONCE(priv->tsf_valid, true);
out:
	schedule_delayed_work(&priv->tsf_work, HZ);
}

/* Next beacon time (CLOCK_MONOTONIC): the next TBTT minus the lead when
 * the TSF is known, else one interval from now.
 */
static ktime_t mwl_next_beacon(struct mwl_priv *priv, u16 beacon_int)
{
	u64 bi_us = (u64)(beacon_int ? beacon_int : 100) * 1024;
	s64 now_us = ktime_to_us(ktime_get());
	s64 off, tsf, next;

	if (!READ_ONCE(priv->tsf_valid))
		return ktime_add_us(ktime_get(), bi_us);

	off = READ_ONCE(priv->tsf_off_us);
	tsf = now_us + off;
	next = (s64)(div64_u64((u64)tsf, bi_us) + 1) * bi_us;
	next -= bcn_lead_us;
	if (next - tsf < 1000)		/* too close: take the following one */
		next += bi_us;

	return ns_to_ktime((next - off) * NSEC_PER_USEC);
}

/* The firmware would buffer AP group-addressed data until its own DTIM,
 * which never comes in time with the maximum bcn_period.  Hold it here
 * instead and release it right after the DTIM software beacon, the way
 * the firmware did with its own beacons.
 */
static bool mwl_bcq_hold(struct sk_buff *skb)
{
	struct ieee80211_tx_info *info = IEEE80211_SKB_CB(skb);
	struct ieee80211_hdr *hdr = (struct ieee80211_hdr *)skb->data;
	struct mwl_vif *mwl_vif;

	if (!mwl_tx_is_ap_group_data(info, hdr))
		return false;

	mwl_vif = mwl_dev_get_vif(info->control.vif);
	if (!mwl_vif->beacon_enabled)
		return false;

	if (skb_queue_len(&mwl_vif->bcq) >= MWL_BCQ_MAX)
		dev_kfree_skb_any(skb_dequeue(&mwl_vif->bcq));
	skb_queue_tail(&mwl_vif->bcq, skb);

	return true;
}

static void mwl_mac80211_tx(struct ieee80211_hw *hw,
			    struct ieee80211_tx_control *control,
			    struct sk_buff *skb)
{
	struct mwl_priv *priv = hw->priv;

	if (!priv->radio_on) {
		wiphy_warn(hw->wiphy,
			   "dropped TX frame since radio is disabled\n");
		dev_kfree_skb_any(skb);
		return;
	}

	if (mwl_bcq_hold(skb))
		return;

	mwl_hif_tx_xmit(hw, control, skb);
}

static int mwl_mac80211_start(struct ieee80211_hw *hw)
{
	struct mwl_priv *priv = hw->priv;
	int rc;

	/* Enable TX and RX tasklets. */
	mwl_hif_enable_data_tasks(hw);

	/* Enable interrupts */
	mwl_hif_irq_enable(hw);

	rc = mwl_fwcmd_radio_enable(hw);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_rate_adapt_mode(hw, priv->rate_adapt_mode);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_wmm_mode(hw, true);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_ht_guard_interval(hw, GUARD_INTERVAL_AUTO);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_dwds_stamode(hw, priv->dwds_stamode);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_fw_flush_timer(hw, SYSADPT_AMSDU_FLUSH_TIME);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_optimization_level(hw, priv->optimization_level);
	if (rc)
		goto fwcmd_fail;
	if (priv->chip_type == MWL8997) {
		rc = mwl_fwcmd_config_EDMACCtrl(hw, 0);
		if (rc)
			goto fwcmd_fail;
	}
	if (priv->chip_type == MWL8964) {
		rc = mwl_fwcmd_newdp_dmathread_start(hw);
		if (rc)
			goto fwcmd_fail;
		rc = mwl_fwcmd_set_bftype(hw, priv->bf_type);
		if (rc)
			goto fwcmd_fail;
	}

	priv->tsf_valid = false;
	priv->tsf_rtt_avg_ns = 0;
	INIT_DELAYED_WORK(&priv->tsf_work, mwl_tsf_sync_work);
	if (priv->open_fw)
		schedule_delayed_work(&priv->tsf_work, 0);

	ieee80211_wake_queues(hw);
	return 0;

fwcmd_fail:
	mwl_hif_irq_disable(hw);
	mwl_hif_disable_data_tasks(hw);

	return rc;
}

static void mwl_mac80211_stop(struct ieee80211_hw *hw, bool suspend)
{
	struct mwl_priv *priv = hw->priv;

	cancel_delayed_work_sync(&priv->tsf_work);
	priv->tsf_valid = false;
	mwl_fwcmd_radio_disable(hw);

	ieee80211_stop_queues(hw);

	/* Disable interrupts */
	mwl_hif_irq_disable(hw);

	/* Disable TX and RX tasklets. */
	mwl_hif_disable_data_tasks(hw);

	/* Return all skbs to mac80211 */
	mwl_hif_tx_return_pkts(hw);
}

/* Software beacon TX.
 *
 * The firmware is kept from beaconing on its own (AP_BEACON with the
 * maximum bcn_period, see mwl_fwcmd_register_bss()).  We fetch the beacon that
 * mac80211 built - RSN/RSNX/WMM/country already in place - and transmit it
 * verbatim as a management frame, then reschedule one beacon interval
 * later.  No per-IE translation into the firmware command layout.
 */
static enum hrtimer_restart mwl_beacon_timer(struct hrtimer *timer)
{
	struct mwl_vif *mwl_vif =
		container_of(timer, struct mwl_vif, beacon_timer);
	struct ieee80211_hw *hw = mwl_vif->hw;
	struct ieee80211_vif *vif =
		container_of((void *)mwl_vif, struct ieee80211_vif, drv_priv);
	struct mwl_priv *priv = hw->priv;
	struct ieee80211_tx_control control = {};
	struct ieee80211_mgmt *mgmt;
	struct ieee80211_hdr *hdr;
	struct sk_buff *skb;
	const u8 *tim;
	bool dtim = false;
	int n = 0;

	if (!mwl_vif->beacon_enabled)
		return HRTIMER_NORESTART;

	/* Radio off: skip this beacon but keep the timer armed, otherwise
	 * beaconing never resumes once the radio comes back on.
	 */
	if (!priv->radio_on)
		goto resched;

	/* CSA: the countdown runs on our beacons, not on the firmware's,
	 * so finish the switch here (see mwl_mac80211_chnl_switch()).
	 */
	if (vif->bss_conf.csa_active &&
	    ieee80211_beacon_cntdwn_is_complete(vif, 0)) {
		mwl_vif->set_beacon = false;	/* re-register on new channel */
		ieee80211_csa_finish(vif, 0);
		goto resched;
	}

	skb = ieee80211_beacon_get(hw, vif, 0);
	if (!skb)
		goto resched;

	/* Beacons get their own sequence counter: only this timer writes it,
	 * so no locking against the data path is needed.
	 */
	IEEE80211_SKB_CB(skb)->flags &= ~IEEE80211_TX_CTL_ASSIGN_SEQ;
	hdr = (struct ieee80211_hdr *)skb->data;
	hdr->seq_ctrl = cpu_to_le16(mwl_vif->beacon_seqno);
	mwl_vif->beacon_seqno += 0x10;

	/* DTIM beacon: flag buffered group traffic in the TIM, then send it
	 * right behind the beacon.
	 */
	mgmt = (struct ieee80211_mgmt *)skb->data;
	tim = cfg80211_find_ie(WLAN_EID_TIM, mgmt->u.beacon.variable,
			       skb->len - offsetof(struct ieee80211_mgmt,
						   u.beacon.variable));
	if (tim && tim[1] >= 3 && tim[2] == 0) {
		dtim = true;
		/* what is queued from here on waits for the next DTIM */
		n = skb_queue_len(&mwl_vif->bcq);
		if (n)
			((u8 *)tim)[4] |= 0x01;
	}

	mwl_hif_tx_xmit(hw, &control, skb);
	if (dtim) {
		struct sk_buff *bc;

		/* More Data on all but the last: a dozing station goes back
		 * to sleep at the first group frame without it
		 */
		while (n-- > 0 && (bc = skb_dequeue(&mwl_vif->bcq))) {
			hdr = (struct ieee80211_hdr *)bc->data;
			if (n > 0)
				hdr->frame_control |=
					cpu_to_le16(IEEE80211_FCTL_MOREDATA);
			mwl_hif_tx_xmit(hw, &control, bc);
		}
		/* group frames mac80211 held back for dozing stations */
		while ((bc = ieee80211_get_buffered_bc(hw, vif)))
			mwl_hif_tx_xmit(hw, &control, bc);
	}

resched:
	hrtimer_set_expires(timer,
			    mwl_next_beacon(priv, vif->bss_conf.beacon_int));
	return HRTIMER_RESTART;
}

/* stop the software beacons of a BSS and drop the group data held for them */
static void mwl_beacon_stop(struct mwl_vif *mwl_vif)
{
	mwl_vif->beacon_enabled = false;
	hrtimer_cancel(&mwl_vif->beacon_timer);
	skb_queue_purge(&mwl_vif->bcq);
}

/* The firmware sends every management and group frame of the radio at one
 * rate (SET_FIXED_RATE management / multicast entries), our software beacons
 * included.  Use the lowest rate that is basic in every AP / mesh BSS of the
 * radio, so that each BSS's stations can receive it; the lowest rate when
 * there is none.  force: send it even if unchanged (after a channel set).
 */
static void mwl_mgmt_rate_update(struct ieee80211_hw *hw, bool force)
{
	struct mwl_priv *priv = hw->priv;
	struct ieee80211_channel *chan = hw->conf.chandef.chan;
	struct mwl_vif *mwl_vif;
	struct ieee80211_vif *vif;
	u32 basic = ~0u;
	int idx, rate;

	if (!chan)
		return;
	spin_lock_bh(&priv->vif_lock);
	list_for_each_entry(mwl_vif, &priv->vif_list, list) {
		vif = container_of((void *)mwl_vif, struct ieee80211_vif,
				   drv_priv);
		if ((vif->type == NL80211_IFTYPE_AP ||
		     vif->type == NL80211_IFTYPE_MESH_POINT) &&
		    vif->bss_conf.basic_rates)
			basic &= vif->bss_conf.basic_rates;
	}
	spin_unlock_bh(&priv->vif_lock);
	idx = ffs(basic);
	idx = idx ? idx - 1 : 0;
	rate = chan->band == NL80211_BAND_2GHZ ? mwl_rates_24[idx].hw_value :
						 mwl_rates_50[idx].hw_value;
	if (!force && rate == priv->mgmt_rate)
		return;
	if (!mwl_fwcmd_use_fixed_rate(hw, rate, rate))
		priv->mgmt_rate = rate;
}

static int mwl_mac80211_add_interface(struct ieee80211_hw *hw,
				      struct ieee80211_vif *vif)
{
	struct mwl_priv *priv = hw->priv;
	struct mwl_vif *mwl_vif;
	u32 macids_supported;
	int macid;
	int rc;

	if (vif->type == NL80211_IFTYPE_MONITOR)
		priv->rx_decrypt = true;

	switch (vif->type) {
	case NL80211_IFTYPE_AP:
	case NL80211_IFTYPE_MESH_POINT:
		if (vif->type == NL80211_IFTYPE_MESH_POINT)
			if (priv->chip_type != MWL8997 && !priv->open_fw &&
			    !mwl_sc4_mesh(priv))
				return -EPERM;
		macids_supported = priv->ap_macids_supported;
		break;
	case NL80211_IFTYPE_STATION:
		macids_supported = priv->sta_macids_supported;
		break;
	default:
		return -EINVAL;
	}

	macid = ffs(macids_supported & ~priv->macids_used);

	if (!macid) {
		wiphy_warn(hw->wiphy, "no macid can be allocated\n");
		return -EBUSY;
	}
	macid--;

	/* Setup driver private area. */
	mwl_vif = mwl_dev_get_vif(vif);
	/* Still set if this is a re-add during hardware restart */
	kfree(mwl_vif->beacon_data);
	memset(mwl_vif, 0, sizeof(*mwl_vif));
	mwl_vif->type = vif->type;
	mwl_vif->macid = macid;
	mwl_vif->seqno = 0;
	mwl_vif->is_hw_crypto_enabled = false;
	mwl_vif->beacon_info.valid = false;
	mwl_vif->set_beacon = false;
	mwl_vif->broadcast_ssid = 0xFF;
	mwl_vif->hw = hw;
	mwl_vif->beacon_enabled = false;
	mwl_vif->beacon_seqno = 0;
	skb_queue_head_init(&mwl_vif->bcq);
	spin_lock_init(&mwl_vif->seqno_lock);
	hrtimer_setup(&mwl_vif->beacon_timer, mwl_beacon_timer,
		      CLOCK_MONOTONIC, HRTIMER_MODE_ABS_SOFT);

	/* The commands fail only if the firmware doesn't answer. Don't
	 * bring up an interface it doesn't know about.
	 */
	switch (vif->type) {
	case NL80211_IFTYPE_AP:
		ether_addr_copy(mwl_vif->bssid, vif->addr);
		rc = mwl_fwcmd_set_new_stn_add_self(hw, vif);
		if (rc)
			return rc;
		if (priv->chip_type == MWL8964) {
			/* allow firmware to really set channel */
			rc = mwl_fwcmd_bss_start(hw, vif, true);
			if (!rc)
				rc = mwl_fwcmd_bss_start(hw, vif, false);
			if (rc) {
				mwl_fwcmd_set_new_stn_del(hw, vif, vif->addr);
				return rc;
			}
		}
		break;
	case NL80211_IFTYPE_MESH_POINT:
		ether_addr_copy(mwl_vif->bssid, vif->addr);
		rc = mwl_fwcmd_set_new_stn_add_self(hw, vif);
		if (rc)
			return rc;
		break;
	case NL80211_IFTYPE_STATION:
		ether_addr_copy(mwl_vif->sta_mac, vif->addr);
		rc = mwl_fwcmd_bss_start(hw, vif, true);
		if (!rc)
			rc = mwl_fwcmd_set_infra_mode(hw, vif);
		if (!rc)
			rc = mwl_fwcmd_set_mac_addr_client(hw, vif, vif->addr);
		if (rc) {
			mwl_fwcmd_remove_mac_addr(hw, vif, vif->addr);
			return rc;
		}
		break;
	default:
		return -EINVAL;
	}

	priv->macids_used |= 1 << mwl_vif->macid;
	spin_lock_bh(&priv->vif_lock);
	list_add_tail(&mwl_vif->list, &priv->vif_list);
	spin_unlock_bh(&priv->vif_lock);

	return 0;
}

static void mwl_mac80211_remove_vif(struct mwl_priv *priv,
				    struct ieee80211_vif *vif)
{
	struct mwl_vif *mwl_vif = mwl_dev_get_vif(vif);

	if (!priv->macids_used)
		return;

	/* mac80211 suppress 1 monitor interface */
	if (vif->type == NL80211_IFTYPE_MONITOR) {
		int counter = 0;
		struct ieee80211_vif *_vif;
		spin_lock_bh(&priv->vif_lock);
		list_for_each_entry(mwl_vif, &priv->vif_list, list) {
			_vif = container_of((void *)mwl_vif, struct ieee80211_vif,
					drv_priv);

			if (_vif->type == NL80211_IFTYPE_MONITOR)
				counter++;
		}
		spin_unlock_bh(&priv->vif_lock);
		/* but if existe more than 1,
		   so 1 interface is still activ*/
		if (counter <= 1)
			priv->rx_decrypt = false;
	}

	mwl_hif_tx_del_pkts_via_vif(priv->hw, vif);

	priv->macids_used &= ~(1 << mwl_vif->macid);
	spin_lock_bh(&priv->vif_lock);
	list_del(&mwl_vif->list);
	spin_unlock_bh(&priv->vif_lock);

	kfree(mwl_vif->beacon_data);
	mwl_vif->beacon_data = NULL;
}

static void mwl_mac80211_remove_interface(struct ieee80211_hw *hw,
					  struct ieee80211_vif *vif)
{
	struct mwl_priv *priv = hw->priv;
	struct mwl_vif *mwl_vif = mwl_dev_get_vif(vif);

	mwl_beacon_stop(mwl_vif);

	switch (vif->type) {
	case NL80211_IFTYPE_AP:
	case NL80211_IFTYPE_MESH_POINT:
		mwl_fwcmd_set_new_stn_del(hw, vif, vif->addr);
		break;
	case NL80211_IFTYPE_STATION:
		mwl_fwcmd_remove_mac_addr(hw, vif, vif->addr);
		break;
	default:
		break;
	}

	mwl_mac80211_remove_vif(priv, vif);
	mwl_mgmt_rate_update(hw, false);
}

static int mwl_mac80211_config(struct ieee80211_hw *hw, int radio_idx,
			       u32 changed)
{
	struct ieee80211_conf *conf = &hw->conf;
	int rc;
	struct mwl_priv *priv = hw->priv;
	struct mwl_vif *mwl_vif;

	wiphy_debug(hw->wiphy, "change: 0x%x\n", changed);

	if (conf->flags & IEEE80211_CONF_IDLE)
		rc = mwl_fwcmd_radio_disable(hw);
	else
		rc = mwl_fwcmd_radio_enable(hw);

	if (rc)
		goto out;

	if (changed & IEEE80211_CONF_CHANGE_CHANNEL) {
		if (conf->chandef.chan->band == NL80211_BAND_2GHZ) {
			mwl_fwcmd_set_apmode(hw, AP_MODE_2_4GHZ_11AC_MIXED);
			mwl_fwcmd_set_linkadapt_cs_mode(hw,
							LINK_CS_STATE_CONSERV);
		} else if (conf->chandef.chan->band == NL80211_BAND_5GHZ) {
			mwl_fwcmd_set_apmode(hw, AP_MODE_11AC);
			mwl_fwcmd_set_linkadapt_cs_mode(hw,
							LINK_CS_STATE_AUTO);

			/* Not conf->radar_enabled: recent kernels set it once the
			 * channel is set, and do not say so.
			 */
			if (cfg80211_chandef_dfs_required(hw->wiphy, &conf->chandef,
							  NL80211_IFTYPE_AP) > 0)
				mwl_fwcmd_set_radar_detect(hw, MONITOR_START);
			else
				mwl_fwcmd_set_radar_detect(hw,
							   STOP_DETECT_RADAR);
		}

		rc = mwl_fwcmd_set_rf_channel(hw, conf);
		if (rc)
			goto out;
		/* The BSS registration of the 88W8864 must follow the channel
		 * set: send it again on the next beacon change.
		 */
		if (priv->open_fw) {
			spin_lock_bh(&priv->vif_lock);
			list_for_each_entry(mwl_vif, &priv->vif_list, list)
				mwl_vif->set_beacon = false;
			spin_unlock_bh(&priv->vif_lock);
		}
		mwl_mgmt_rate_update(hw, true);
		rc = mwl_fwcmd_max_tx_power(hw, conf, 0);
		if (rc)
			goto out;
		rc = mwl_fwcmd_tx_power(hw, conf, 0);
		if (rc)
			goto out;
		rc = mwl_fwcmd_set_cdd(hw);
	}

out:

	return rc;
}

static void mwl_mac80211_bss_info_changed_sta(struct ieee80211_hw *hw,
					      struct ieee80211_vif *vif,
					      struct ieee80211_bss_conf *info,
					      u64 changed)
{
	struct mwl_priv *priv = hw->priv;

	if (changed & BSS_CHANGED_ERP_SLOT) {
		if (priv->use_short_slot != vif->bss_conf.use_short_slot) {
			if (priv->chip_type == MWL8997)
				mwl_fwcmd_set_slot_time_mwl8997(hw,
							vif->bss_conf.use_short_slot);
			else
				mwl_fwcmd_set_slot_time(hw,
							vif->bss_conf.use_short_slot);
			priv->use_short_slot = vif->bss_conf.use_short_slot;
		}
	}

	if (changed & BSS_CHANGED_ERP_PREAMBLE) {
		if (priv->use_short_preamble !=
		    vif->bss_conf.use_short_preamble) {
			mwl_fwcmd_set_radio_preamble(
				hw, vif->bss_conf.use_short_preamble);
			priv->use_short_preamble =
				vif->bss_conf.use_short_preamble;
		}
	}

	if ((changed & BSS_CHANGED_ASSOC) && vif->cfg.assoc)
		mwl_fwcmd_set_aid(hw, vif, (u8 *)vif->bss_conf.bssid,
				  vif->cfg.aid);
}

static void mwl_mac80211_host_beacon(struct ieee80211_hw *hw,
				     struct ieee80211_vif *vif,
				     struct sk_buff *skb)
{
	/* If the firmware can't take it, don't leave an older one on air: go
	 * back to the beacon that the firmware builds.
	 */
	if (mwl_fwcmd_set_host_beacon(hw, vif, skb->data, skb->len)) {
		wiphy_warn(hw->wiphy, "beacon of %u bytes refused by the firmware\n",
			   skb->len);
		mwl_fwcmd_set_host_beacon(hw, vif, NULL, 0);
	}
}

static int mwl_mac80211_set_key(struct ieee80211_hw *hw,
				enum set_key_cmd cmd_param,
				struct ieee80211_vif *vif,
				struct ieee80211_sta *sta,
				struct ieee80211_key_conf *key);

static void mwl_mac80211_set_own_key(struct ieee80211_hw *hw,
				     struct ieee80211_vif *vif,
				     struct ieee80211_sta *sta,
				     struct ieee80211_key_conf *key, void *data)
{
	if (!sta)
		mwl_mac80211_set_key(hw, SET_KEY, vif, NULL, key);
}

/* The 88W8964 firmware has one group key per BSS slot, and looks for the slot
 * by the address of the BSS, which it learns when the BSS starts. So the group
 * key of a mesh, given before the start, was ignored, and the one of a BSS that
 * stopped after another BSS had started stayed in the slot: an open BSS that got
 * the slot next sent its group frames with it. Start with an empty slot, then
 * give the keys that the BSS already has.
 */
static void mwl_mac80211_start_keys(struct ieee80211_hw *hw,
				    struct ieee80211_vif *vif)
{
	struct ieee80211_key_conf any = { .cipher = WLAN_CIPHER_SUITE_CCMP };

	mwl_dev_get_vif(vif)->group_encr_type = 0;
	mwl_fwcmd_encryption_remove_key(hw, vif, vif->addr, &any);
	ieee80211_iter_keys(hw, vif, mwl_mac80211_set_own_key, NULL);
}

static void mwl_mac80211_bss_info_changed_ap(struct ieee80211_hw *hw,
					     struct ieee80211_vif *vif,
					     struct ieee80211_bss_conf *info,
					     u64 changed)
{
	struct mwl_priv *priv = hw->priv;
	struct mwl_vif *mwl_vif;

	mwl_vif = mwl_dev_get_vif(vif);

	if (changed & BSS_CHANGED_ERP_SLOT) {
		if (priv->use_short_slot != vif->bss_conf.use_short_slot) {
			if (priv->chip_type == MWL8997)
				mwl_fwcmd_set_slot_time_mwl8997(hw,
							vif->bss_conf.use_short_slot);
			else
				mwl_fwcmd_set_slot_time(hw,
							vif->bss_conf.use_short_slot);
			priv->use_short_slot = vif->bss_conf.use_short_slot;
		}
	}

	if (changed & BSS_CHANGED_ERP_PREAMBLE) {
		if (priv->use_short_preamble !=
		    vif->bss_conf.use_short_preamble) {
			mwl_fwcmd_set_radio_preamble(
				hw, vif->bss_conf.use_short_preamble);
			priv->use_short_preamble =
				vif->bss_conf.use_short_preamble;
		}
	}

	if (changed & BSS_CHANGED_BASIC_RATES)
		mwl_mgmt_rate_update(hw, false);

	if (changed & (BSS_CHANGED_BEACON_INT | BSS_CHANGED_BEACON)) {
		struct sk_buff *skb;

		if ((vif->cfg.ssid[0] != '\0') &&
		    (vif->cfg.ssid_len != 0) &&
		    (!info->hidden_ssid)) {
			if (mwl_vif->broadcast_ssid != true) {
				mwl_fwcmd_broadcast_ssid_enable(hw, vif, true);
				mwl_vif->broadcast_ssid = true;
			}
		} else {
			if (mwl_vif->broadcast_ssid != false) {
				mwl_fwcmd_broadcast_ssid_enable(hw, vif, false);
				mwl_vif->broadcast_ssid = false;
			}
		}

		if (!mwl_vif->set_beacon || mwl_host_beacon(priv)) {
			skb = ieee80211_beacon_get(hw, vif, 0);

			if (skb) {
				if (!mwl_vif->set_beacon)
					mwl_fwcmd_set_beacon(hw, vif, skb->data, skb->len);
				if (mwl_host_beacon(priv))
					mwl_mac80211_host_beacon(hw, vif, skb);
				dev_kfree_skb_any(skb);
			}
			mwl_vif->set_beacon = true;
		}
	}

	if (!(changed & BSS_CHANGED_BEACON_ENABLED))
		return;
	if (!priv->open_fw) {
		mwl_fwcmd_bss_start(hw, vif, info->enable_beacon);
		if (info->enable_beacon && priv->chip_type == MWL8964)
			mwl_mac80211_start_keys(hw, vif);
	} else if (info->enable_beacon) {
		if (!mwl_fwcmd_bss_start(hw, vif, true)) {
			mwl_vif->beacon_enabled = true;
			hrtimer_start(&mwl_vif->beacon_timer,
				      mwl_next_beacon(priv, info->beacon_int),
				      HRTIMER_MODE_ABS_SOFT);
		}
	} else {
		/* Stop the beacon work before the firmware BSS. */
		mwl_beacon_stop(mwl_vif);
		mwl_fwcmd_bss_start(hw, vif, false);
	}
}

static void mwl_mac80211_bss_info_changed(struct ieee80211_hw *hw,
					  struct ieee80211_vif *vif,
					  struct ieee80211_bss_conf *info,
					  u64 changed)
{
	switch (vif->type) {
	case NL80211_IFTYPE_AP:
	case NL80211_IFTYPE_MESH_POINT:
		mwl_mac80211_bss_info_changed_ap(hw, vif, info, changed);
		break;
	case NL80211_IFTYPE_STATION:
		mwl_mac80211_bss_info_changed_sta(hw, vif, info, changed);
		break;
	default:
		break;
	}
}

static void mwl_mac80211_configure_filter(struct ieee80211_hw *hw,
					  unsigned int changed_flags,
					  unsigned int *total_flags,
					  u64 multicast)
{
	/* AP firmware doesn't allow fine-grained control over
	 * the receive filter.
	 */
	*total_flags &= FIF_ALLMULTI | FIF_BCN_PRBRESP_PROMISC;
}

/* The 88W8964 firmware removes every key of an address, whatever the index, and
 * from then on the frames of that slot go out in the clear. So a key that
 * encrypts what we send stays until the next one replaces it: the group key of
 * a BSS, or the pairwise key of a station, which goes away with the station.
 *
 * Returns where to keep the type of encryption that its slot got, NULL for any
 * other key.
 */
static u8 *mwl_mac80211_kept_key(struct mwl_priv *priv,
				 struct ieee80211_vif *vif,
				 struct ieee80211_sta *sta,
				 struct ieee80211_key_conf *key)
{
	bool pairwise = key->flags & IEEE80211_KEY_FLAG_PAIRWISE;

	if (priv->chip_type != MWL8964 ||
	    key->cipher == WLAN_CIPHER_SUITE_WEP40 ||
	    key->cipher == WLAN_CIPHER_SUITE_WEP104)
		return NULL;

	if (sta)
		return pairwise ? &mwl_dev_get_sta(sta)->encr_type : NULL;
	if (pairwise || vif->type == NL80211_IFTYPE_STATION)
		return NULL;
	return &mwl_dev_get_vif(vif)->group_encr_type;
}

static int mwl_mac80211_set_key(struct ieee80211_hw *hw,
				enum set_key_cmd cmd_param,
				struct ieee80211_vif *vif,
				struct ieee80211_sta *sta,
				struct ieee80211_key_conf *key)
{
	struct mwl_vif *mwl_vif;
	struct mwl_sta *sta_info;
	struct mwl_priv *priv=hw->priv;
	int rc = 0;
	u8 encr_type;
	u8 *addr;
	u8 *kept;

	mwl_vif = mwl_dev_get_vif(vif);
	addr = sta ? sta->addr : vif->addr;

	switch (key->cipher) {
	case WLAN_CIPHER_SUITE_AES_CMAC:
	case WLAN_CIPHER_SUITE_BIP_CMAC_256:
	case WLAN_CIPHER_SUITE_BIP_GMAC_128:
	case WLAN_CIPHER_SUITE_BIP_GMAC_256:
		/* mac80211 does BIP in software. Don't tell the firmware
		 * anything about the IGTK: an UPDATE_ENCRYPTION with
		 * ENCR_TYPE_DISABLE for the BSS address would override the
		 * encryption type set for the GTK.
		 */
		return 1;
	default:
		break;
	}

	kept = mwl_mac80211_kept_key(priv, vif, sta, key);

	if (cmd_param == SET_KEY) {
		switch (key->cipher) {
		case WLAN_CIPHER_SUITE_WEP40:
		case WLAN_CIPHER_SUITE_WEP104:
			encr_type = ENCR_TYPE_WEP;
			break;
		case WLAN_CIPHER_SUITE_CCMP:
			encr_type = ENCR_TYPE_CCMP;
			if (priv->chip_type != MWL8964)
				key->flags |= IEEE80211_KEY_FLAG_GENERATE_IV;
			break;
		case WLAN_CIPHER_SUITE_CCMP_256:
			encr_type = ENCR_TYPE_CCMP_256;
			break;
		case WLAN_CIPHER_SUITE_GCMP:
			encr_type = ENCR_TYPE_GCMP;
			break;
		case WLAN_CIPHER_SUITE_GCMP_256:
			encr_type = ENCR_TYPE_GCMP_256;
			break;
		case WLAN_CIPHER_SUITE_TKIP:
			encr_type = ENCR_TYPE_TKIP;
			if (priv->chip_type != MWL8964)
				key->flags |= IEEE80211_KEY_FLAG_GENERATE_MMIC |
					      IEEE80211_KEY_FLAG_GENERATE_IV;
			break;
		default:
			encr_type = ENCR_TYPE_DISABLE;
			break;
		}

		/* The 88W8964 firmware encrypts data frames only: mac80211
		 * encrypts protected management frames, and they go out on the
		 * management queue, which the firmware sends as it gets it.
		 */
		if (priv->chip_type == MWL8964 &&
		    (encr_type == ENCR_TYPE_CCMP ||
		     encr_type == ENCR_TYPE_CCMP_256 ||
		     encr_type == ENCR_TYPE_GCMP ||
		     encr_type == ENCR_TYPE_GCMP_256)) {
			u64 pn = 11;

			key->flags |= IEEE80211_KEY_FLAG_SW_MGMT_TX;

			/* The two number their packets each on its own. That
			 * is all that tells two frames apart in the nonce of
			 * GCMP: start those of mac80211 out of reach. And an
			 * action frame with the number 11 starts like a TIM
			 * frame (category 11, action 0), in which the hardware
			 * writes the time: start after it.
			 */
			if (encr_type == ENCR_TYPE_GCMP ||
			    encr_type == ENCR_TYPE_GCMP_256)
				pn |= BIT_ULL(47);
			if (atomic64_read(&key->tx_pn) < pn)
				atomic64_set(&key->tx_pn, pn);
		}

		/* a mesh peer's group key needs a key slot of its own: reserve
		 * a station id, so that no station gets that slot */
		if (priv->open_fw && sta &&
		    vif->type == NL80211_IFTYPE_MESH_POINT &&
		    !(key->flags & IEEE80211_KEY_FLAG_PAIRWISE)) {
			sta_info = mwl_dev_get_sta(sta);
			if (!sta_info->grp_stnid)
				sta_info->grp_stnid =
					utils_assign_stnid(priv, mwl_vif->macid,
							   sta->aid ? : 1,
							   priv->stnid_num);
			/* Without a slot, the key would go to the one of the
			 * BSS: leave it to mac80211.
			 */
			if (!sta_info->grp_stnid)
				return -ENOSPC;
		}
		/* This command also puts the packet number back to 0. While the
		 * old key is in use, that would use its numbers twice.
		 */
		if (!kept || *kept != encr_type) {
			rc = mwl_fwcmd_update_encryption_enable(hw, vif, addr,
								encr_type);
			if (rc)
				goto out;
		}
		rc = mwl_fwcmd_encryption_set_key(hw, vif, addr, key);
		if (rc)
			goto out;

		if (kept)
			*kept = encr_type;
		mwl_vif->is_hw_crypto_enabled = true;
		if (sta) {
			sta_info = mwl_dev_get_sta(sta);
			sta_info->is_key_set = true;
		}
	} else {
		/* Nor does the group key of a mesh peer go before the peer: the
		 * firmware would remove the pairwise key with it.
		 */
		if (sta && vif->type == NL80211_IFTYPE_MESH_POINT &&
		    mwl_sc4_mesh(priv))
			return 0;

		if (!kept)
			rc = mwl_fwcmd_encryption_remove_key(hw, vif, addr, key);
		if (vif->type == NL80211_IFTYPE_STATION)
			mwl_vif->is_hw_crypto_enabled = false;
		if (rc)
			goto out;
	}

out:

	return rc;
}

static int mwl_mac80211_set_rts_threshold(struct ieee80211_hw *hw,
					  int radio_idx, u32 value)
{
	return mwl_fwcmd_set_rts_threshold(hw, value);
}

static int mwl_mac80211_sta_add(struct ieee80211_hw *hw,
				struct ieee80211_vif *vif,
				struct ieee80211_sta *sta)
{
	struct mwl_priv *priv = hw->priv;
	u16 stnid, sta_stnid = 0;
	struct mwl_vif *mwl_vif;
	struct wireless_dev *wdev = ieee80211_vif_to_wdev(vif);
	bool use_4addr = wdev->use_4addr;
	bool mesh_peer = vif->type == NL80211_IFTYPE_MESH_POINT &&
			 mwl_sc4_mesh(priv);
	struct mwl_sta *sta_info;
	struct ieee80211_key_conf *key;
	int rc;
	int i;

	if (vif->type == NL80211_IFTYPE_STATION)
		sta->aid = 1;
	mwl_vif = mwl_dev_get_vif(vif);
	stnid = utils_assign_stnid(priv, mwl_vif->macid, sta->aid,
				   mesh_peer ? MWL_SC4_MESH_MAX_STNID :
				   priv->stnid_num);
	if (!stnid)
		return -EPERM;
	if (vif->type == NL80211_IFTYPE_STATION) {
		sta_stnid = utils_assign_stnid(priv, mwl_vif->macid,
					       sta->aid + 1, priv->stnid_num);
		if (!sta_stnid) {
			utils_free_stnid(priv, stnid);
			return -EPERM;
		}
		ether_addr_copy(mwl_vif->bssid, sta->addr);
	}
	sta_info = mwl_dev_get_sta(sta);
	memset(sta_info, 0, sizeof(*sta_info));

	if (vif->type == NL80211_IFTYPE_MESH_POINT)
		sta_info->is_mesh_node = true;

	if (sta->deflink.ht_cap.ht_supported) {
		sta_info->is_ampdu_allowed = true;
		sta_info->is_amsdu_allowed = false;
		if (sta->deflink.ht_cap.cap & IEEE80211_HT_CAP_MAX_AMSDU) {
			sta_info->amsdu_ctrl.cap = MWL_AMSDU_SIZE_8K;
			sta_info->amsdu_ctrl.amsdu_allow_size = SYSADPT_AMSDU_8K_MAX_SIZE;
		}
		else {
			sta_info->amsdu_ctrl.cap = MWL_AMSDU_SIZE_4K;
			sta_info->amsdu_ctrl.amsdu_allow_size = SYSADPT_AMSDU_4K_MAX_SIZE;
		}
		if ((sta->tdls) && (!sta->wme))
			sta->wme = true;
	}
	sta_info->mwl_vif = mwl_vif;
	sta_info->stnid = stnid;
	if (vif->type == NL80211_IFTYPE_STATION)
		sta_info->sta_stnid = sta_stnid;
	sta_info->tx_rate_info = utils_get_init_tx_rate(priv, &hw->conf, sta);
	spin_lock_init(&sta_info->amsdu_lock);
	spin_lock_bh(&priv->sta_lock);
	list_add_tail(&sta_info->list, &priv->sta_list);
	spin_unlock_bh(&priv->sta_lock);

	if (vif->type == NL80211_IFTYPE_STATION)
		mwl_fwcmd_set_new_stn_del(hw, vif, sta->addr);

	if (priv->chip_type == MWL8964) {
		if (use_4addr) {
			sta_info->wds = true;
			rc = mwl_fwcmd_set_new_stn_add_sc4(hw, vif, sta,
							   WDS_MODE);
		} else
			rc = mwl_fwcmd_set_new_stn_add_sc4(hw, vif, sta,
							   mesh_peer ? MESH_MODE : 0);
	} else
		rc = mwl_fwcmd_set_new_stn_add(hw, vif, sta);

	sta_info->link_sta_mode = (vif->type == NL80211_IFTYPE_STATION) &&
				  !use_4addr;
	mwl_hif_set_sta_id(hw, sta, sta_info->link_sta_mode, true);

	for (i = 0; i < NUM_WEP_KEYS; i++) {
		key = (struct ieee80211_key_conf *)mwl_vif->wep_key_conf[i].key;

		if (mwl_vif->wep_key_conf[i].enabled)
			mwl_mac80211_set_key(hw, SET_KEY, vif, sta, key);
	}

	mwl_get_rateinfo(priv, sta->addr, sta_info);

	return rc;
}

static int mwl_mac80211_sta_remove(struct ieee80211_hw *hw,
				   struct ieee80211_vif *vif,
				   struct ieee80211_sta *sta)
{
	struct mwl_priv *priv = hw->priv;
	int rc;
	struct mwl_sta *sta_info = mwl_dev_get_sta(sta);

	mwl_hif_tx_del_sta_amsdu_pkts(hw, sta);
	mwl_fwcmd_del_sta_streams(hw, sta);
	mwl_hif_tx_del_pkts_via_sta(hw, sta);

	rc = mwl_fwcmd_set_new_stn_del(hw, vif, sta->addr);

	mwl_hif_set_sta_id(hw, sta, sta_info->link_sta_mode, false);

	if (priv->chip_type != MWL8964) {
		utils_free_stnid(priv, sta_info->stnid);
		utils_free_stnid(priv, sta_info->grp_stnid);
	}
	if (vif->type == NL80211_IFTYPE_STATION)
		utils_free_stnid(priv, sta_info->sta_stnid);

	spin_lock_bh(&priv->sta_lock);
	list_del(&sta_info->list);
	spin_unlock_bh(&priv->sta_lock);

	return rc;
}

static int mwl_mac80211_conf_tx(struct ieee80211_hw *hw,
				struct ieee80211_vif *vif,
				unsigned int link_id, u16 queue,
				const struct ieee80211_tx_queue_params *params)
{
	struct mwl_priv *priv = hw->priv;
	int rc = 0;

	if (WARN_ON(queue > SYSADPT_TX_WMM_QUEUES - 1))
		return -EINVAL;

	memcpy(&priv->wmm_params[queue], params, sizeof(*params));

	if (!priv->wmm_enabled) {
		rc = mwl_fwcmd_set_wmm_mode(hw, true);
		priv->wmm_enabled = true;
	}

	if (!rc) {
		int q = SYSADPT_TX_WMM_QUEUES - 1 - queue;

		rc = mwl_fwcmd_set_edca_params(hw, q,
					       params->cw_min, params->cw_max,
					       params->aifs, params->txop);
	}

	return rc;
}

static int mwl_mac80211_get_stats(struct ieee80211_hw *hw,
				  struct ieee80211_low_level_stats *stats)
{
	return mwl_fwcmd_get_stat(hw, stats);
}

static int mwl_mac80211_get_survey(struct ieee80211_hw *hw,
				   int idx,
				   struct survey_info *survey)
{
	struct mwl_priv *priv = hw->priv;
	struct mwl_survey_info *survey_info;

	if (priv->survey_info_idx) {
		if (idx >= priv->survey_info_idx) {
			priv->survey_info_idx = 0;
			return -ENOENT;
		}
		survey_info = &priv->survey_info[idx];
	} else {
		if (idx != 0)
			return -ENOENT;
		mwl_fwcmd_get_survey(hw, 0);
		survey_info = &priv->cur_survey_info;
		if (!(hw->conf.flags & IEEE80211_CONF_OFFCHANNEL))
			survey->filled |= SURVEY_INFO_IN_USE;
	}

	survey->channel = &survey_info->channel;
	survey->filled |= survey_info->filled;
	survey->time = survey_info->time_period;
	survey->time_busy = survey_info->time_busy;
	survey->time_tx = survey_info->time_tx;
	survey->time_rx = survey_info->time_rx;
	do_div(survey->time, 1000);
	do_div(survey->time_busy, 1000);
	do_div(survey->time_tx, 1000);
	do_div(survey->time_rx, 1000);
	survey->noise = survey_info->noise;

	return 0;
}

static int mwl_mac80211_ampdu_action(struct ieee80211_hw *hw,
				     struct ieee80211_vif *vif,
				     struct ieee80211_ampdu_params *params)
{
	int rc = 0;
	struct mwl_priv *priv = hw->priv;
	struct mwl_ampdu_stream *stream;
	enum ieee80211_ampdu_mlme_action action = params->action;
	struct ieee80211_sta *sta = params->sta;
	u16 tid = params->tid;
	u8 buf_size = params->buf_size;
	u8 *addr = sta->addr;
	struct mwl_sta *sta_info;
	struct mwl_vif *mwl_vif = mwl_dev_get_vif(vif);

	if (priv->debug_ampdu)
		wiphy_debug(hw->wiphy, "ampdu macid %i sta %pM tid %u action %d\n",
			    mwl_vif->macid, sta->addr, tid, action);

	sta_info = mwl_dev_get_sta(sta);

	spin_lock_bh(&priv->stream_lock);

	stream = mwl_fwcmd_lookup_stream(hw, sta, tid);

	switch (action) {
	case IEEE80211_AMPDU_RX_START:
		if (priv->chip_type == MWL8964) {
			struct mwl_ampdu_stream tmp;

			tmp.sta = sta;
			tmp.tid = tid;
			spin_unlock_bh(&priv->stream_lock);
			mwl_fwcmd_create_ba(hw, &tmp, vif,
					    BA_FLAG_DIRECTION_DOWN,
					    buf_size, params->ssn,
					    params->amsdu);
			spin_lock_bh(&priv->stream_lock);
		}
		break;
	case IEEE80211_AMPDU_RX_STOP:
		if (priv->chip_type == MWL8964) {
			struct mwl_ampdu_stream tmp;

			tmp.sta = sta;
			tmp.tid = tid;
			spin_unlock_bh(&priv->stream_lock);
			mwl_fwcmd_destroy_ba(hw, &tmp,
					     BA_FLAG_DIRECTION_DOWN);
			spin_lock_bh(&priv->stream_lock);
		}
		break;
	case IEEE80211_AMPDU_TX_START:
		if (mwl_fwcmd_sta_ht_masked_out(hw, vif, sta)) {
			if (stream)
				mwl_fwcmd_remove_stream(hw, stream);
			rc = -EOPNOTSUPP;
			break;
		}
		if (!sta_info->is_ampdu_allowed) {
			wiphy_warn(hw->wiphy, "ampdu not allowed\n");
			rc = -EPERM;
			break;
		}

		if (!stream) {
			stream = mwl_fwcmd_add_stream(hw, sta, tid);
			if (!stream) {
				wiphy_warn(hw->wiphy, "no stream found\n");
				rc = -EPERM;
				break;
			}
		}

		if (priv->chip_type != MWL8964) {
			spin_unlock_bh(&priv->stream_lock);
			rc = mwl_fwcmd_check_ba(hw, stream, vif,
					BA_FLAG_DIRECTION_UP);
			spin_lock_bh(&priv->stream_lock);
			if (rc) {
				mwl_fwcmd_remove_stream(hw, stream);
				sta_info->check_ba_failed[tid]++;
				break;
			}
		}
		stream->state = AMPDU_STREAM_IN_PROGRESS;
		spin_unlock_bh(&priv->stream_lock);
		rc = mwl_fwcmd_get_seqno(hw, stream, &params->ssn);
		spin_lock_bh(&priv->stream_lock);
		if (rc)
			break;
		ieee80211_start_tx_ba_cb_irqsafe(vif, addr, tid);
		break;
	case IEEE80211_AMPDU_TX_STOP_CONT:
	case IEEE80211_AMPDU_TX_STOP_FLUSH:
	case IEEE80211_AMPDU_TX_STOP_FLUSH_CONT:
		if (stream) {
			if (stream->state == AMPDU_STREAM_ACTIVE) {
				stream->state = AMPDU_STREAM_IN_PROGRESS;
				mwl_hif_tx_del_ampdu_pkts(hw, sta, stream->desc_num);
				spin_unlock_bh(&priv->stream_lock);
				mwl_fwcmd_destroy_ba(hw, stream,
						     BA_FLAG_DIRECTION_UP);
				spin_lock_bh(&priv->stream_lock);
				sta_info->is_amsdu_allowed = false;
			}

			mwl_fwcmd_remove_stream(hw, stream);
		}

		/* Stopping must not fail. Only STOP_CONT waits for the
		 * callback: for the FLUSH actions mac80211 tears the
		 * session down itself.
		 */
		if (action == IEEE80211_AMPDU_TX_STOP_CONT)
			ieee80211_stop_tx_ba_cb_irqsafe(vif, addr, tid);
		break;
	case IEEE80211_AMPDU_TX_OPERATIONAL:
		if (stream) {
			if (WARN_ON(stream->state !=
				    AMPDU_STREAM_IN_PROGRESS)) {
				rc = -EPERM;
				break;
			}
			spin_unlock_bh(&priv->stream_lock);
			rc = mwl_fwcmd_create_ba(hw, stream, vif,
						 BA_FLAG_DIRECTION_UP,
						 buf_size, params->ssn,
						 params->amsdu);

			if (rc) {
				mwl_fwcmd_destroy_ba(hw, stream, BA_FLAG_DIRECTION_UP);
				spin_lock_bh(&priv->stream_lock);
				mwl_fwcmd_remove_stream(hw, stream);
				wiphy_err(hw->wiphy,
					  "ampdu operation error code: %d\n",
					  rc);
			} else {
				spin_lock_bh(&priv->stream_lock);
				stream->state = AMPDU_STREAM_ACTIVE;
				sta_info->check_ba_failed[tid] = 0;
				if (priv->tx_amsdu)
					sta_info->is_amsdu_allowed = params->amsdu;
				else
					sta_info->is_amsdu_allowed = false;
			}
		} else {
			rc = -EPERM;
		}
		break;
	default:
		rc = -ENOTSUPP;
		break;
	}

	spin_unlock_bh(&priv->stream_lock);

	return rc;
}

static int mwl_mac80211_chnl_switch(struct ieee80211_hw *hw,
				    struct ieee80211_vif *vif,
				    struct ieee80211_channel_switch *ch_switch)
{
	struct mwl_priv *priv = hw->priv;
	int rc = 0;

	/* AP beacons are software beacons: the CSA countdown completes in
	 * mwl_beacon_timer() and mac80211 changes the channel.  The firmware
	 * switch would wait for its own beacons (~64 s apart).
	 */
	if (vif->type == NL80211_IFTYPE_AP && priv->open_fw)
		return 0;

	rc = mwl_fwcmd_set_switch_channel(hw, ch_switch);

	return rc;
}

static void mwl_mac80211_sw_scan_start(struct ieee80211_hw *hw,
				       struct ieee80211_vif *vif,
				       const u8 *mac_addr)
{
	struct mwl_priv *priv = hw->priv;

	priv->sw_scanning = true;
	priv->survey_info_idx = 0;
}

static void mwl_mac80211_sw_scan_complete(struct ieee80211_hw *hw,
					  struct ieee80211_vif *vif)
{
	struct mwl_priv *priv = hw->priv;

	priv->sw_scanning = false;
}

struct mwl_rate_mask_iter {
	struct ieee80211_hw *hw;
	struct ieee80211_vif *vif;
	int rc;
};

static void mwl_mac80211_rate_mask_sta(void *data, struct ieee80211_sta *sta)
{
	struct mwl_rate_mask_iter *it = data;
	struct mwl_sta *sta_info = mwl_dev_get_sta(sta);
	int tid;

	if (sta_info->mwl_vif != mwl_dev_get_vif(it->vif))
		return;
	if (mwl_fwcmd_set_sta_rates(it->hw, it->vif, sta))
		it->rc = -EIO;
	/* no HT rate left: no A-MPDU (see mwl_fwcmd_sta_ht_masked_out()) */
	if (mwl_fwcmd_sta_ht_masked_out(it->hw, it->vif, sta))
		for (tid = 0; tid < IEEE80211_NUM_TIDS; tid++)
			ieee80211_stop_tx_ba_session(sta, tid);
}

/* iw set bitrates: the mask is kept per vif and ANDed into each peer's rate
 * block, now through SET_STA_RATES (the firmware rebuilds the ladder) and at
 * every later SET_NEW_STN, so it survives a re-peering.
 */
static int mwl_mac80211_set_bitrate_mask(struct ieee80211_hw *hw,
					 struct ieee80211_vif *vif,
					 const struct cfg80211_bitrate_mask *mask)
{
	struct mwl_priv *priv = hw->priv;
	struct mwl_vif *mwl_vif = mwl_dev_get_vif(vif);
	struct mwl_rate_mask_iter it = { .hw = hw, .vif = vif };

	if (!priv->open_fw)
		return -EOPNOTSUPP;

	mwl_vif->rate_mask = *mask;
	mwl_vif->rate_mask_set = true;
	ieee80211_iterate_stations_mtx(hw, mwl_mac80211_rate_mask_sta, &it);

	return it.rc;
}

const struct ieee80211_ops mwl_mac80211_ops = {
	.tx                 = mwl_mac80211_tx,
	.start              = mwl_mac80211_start,
	.stop               = mwl_mac80211_stop,
	.add_interface      = mwl_mac80211_add_interface,
	.remove_interface   = mwl_mac80211_remove_interface,
	.config             = mwl_mac80211_config,
	.bss_info_changed   = mwl_mac80211_bss_info_changed,
	.configure_filter   = mwl_mac80211_configure_filter,
	.set_key            = mwl_mac80211_set_key,
	.set_rts_threshold  = mwl_mac80211_set_rts_threshold,
	.sta_add            = mwl_mac80211_sta_add,
	.sta_remove         = mwl_mac80211_sta_remove,
	.conf_tx            = mwl_mac80211_conf_tx,
	.get_stats          = mwl_mac80211_get_stats,
	.get_survey         = mwl_mac80211_get_survey,
	.ampdu_action       = mwl_mac80211_ampdu_action,
	.pre_channel_switch = mwl_mac80211_chnl_switch,
	.sw_scan_start      = mwl_mac80211_sw_scan_start,
	.sw_scan_complete   = mwl_mac80211_sw_scan_complete,
	.set_bitrate_mask   = mwl_mac80211_set_bitrate_mask,
	.wake_tx_queue      = ieee80211_handle_wake_tx_queue,
	.add_chanctx        = ieee80211_emulate_add_chanctx,
	.remove_chanctx     = ieee80211_emulate_remove_chanctx,
	.change_chanctx     = ieee80211_emulate_change_chanctx,
	.switch_vif_chanctx = ieee80211_emulate_switch_vif_chanctx,
};

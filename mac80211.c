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
	__le32 *rate_table;
	u32 rate_info;
	struct mwl_tx_hist_data *tx_hist_data;
	int ret, idx;

	rate_table = kmalloc(table_size, GFP_KERNEL);
	if (!rate_table)
		return;

	ret = mwl_fwcmd_get_ratetable(priv->hw, addr, rate_table,
				      table_size, 0);
	if (ret) {
		kfree(rate_table);
		return;
	}

	tx_hist_data = &sta_info->tx_hist.su_rate[0];
	/* Each entry is two words; the table ends at a zero rate or after its
	 * last slot.
	 */
	for (idx = 0; idx < SYSADPT_MAX_RATE_ADAPT_RATES; idx++) {
		rate_info = le32_to_cpu(rate_table[2 * idx]);
		if (!rate_info)
			break;
		tx_hist_data[idx].rateinfo = rate_info;
	}

	kfree(rate_table);
}

static void mwl_mac80211_tx(struct ieee80211_hw *hw,
			    struct ieee80211_tx_control *control,
			    struct sk_buff *skb)
{
	struct mwl_priv *priv = hw->priv;

	if (!priv->radio_on) {
		wiphy_warn_ratelimited(hw->wiphy,
				       "dropped TX frame since radio is disabled\n");
		ieee80211_free_txskb(hw, skb);
		return;
	}

	mwl_hif_tx_xmit(hw, control, skb);
}

static int mwl_mac80211_start(struct ieee80211_hw *hw)
{
	struct mwl_priv *priv = hw->priv;
	int rc;

	/* Enable the TX work and RX NAPI. */
	mwl_hif_enable_data_tasks(hw);

	/* Enable interrupts */
	mwl_hif_irq_enable(hw);

	rc = mwl_fwcmd_radio_enable(hw);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_rate_adapt_mode(hw, RATE_ADAPT_MODE_INDOOR);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_wmm_mode(hw, true);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_ht_guard_interval(hw, GUARD_INTERVAL_AUTO);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_dwds_stamode(hw, true);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_fw_flush_timer(hw, SYSADPT_AMSDU_FLUSH_TIME);
	if (rc)
		goto fwcmd_fail;
	rc = mwl_fwcmd_set_optimization_level(hw, 1);
	if (rc)
		goto fwcmd_fail;
	if (priv->chip_type == MWL8964) {
		rc = mwl_fwcmd_newdp_dmathread_start(hw);
		if (rc)
			goto fwcmd_fail;
		rc = mwl_fwcmd_set_bftype(hw, priv->bf_type);
		if (rc)
			goto fwcmd_fail;
	}

	ieee80211_wake_queues(hw);
	return 0;

fwcmd_fail:
	mwl_hif_disable_data_tasks(hw);
	mwl_hif_irq_disable(hw);

	return rc;
}

static void mwl_mac80211_stop(struct ieee80211_hw *hw, bool suspend)
{
	mwl_fwcmd_radio_disable(hw);

	ieee80211_stop_queues(hw);

	/* Disable the TX work and RX NAPI, then the interrupts: the end of
	 * a NAPI poll enables them.
	 */
	mwl_hif_disable_data_tasks(hw);
	mwl_hif_irq_disable(hw);

	/* Return all skbs to mac80211 */
	mwl_hif_tx_return_pkts(hw);
}

/* The firmware sends the management and multicast frames of the whole radio
 * at one rate. Use the lowest rate that is basic in every AP and mesh BSS on
 * the radio, so that the stations of each can receive it, or the lowest rate
 * if they have none in common. force: set it even if it is unchanged, after
 * a channel change.
 */
static void mwl_mgmt_rate_update(struct ieee80211_hw *hw, bool force)
{
	struct mwl_priv *priv = hw->priv;
	struct ieee80211_channel *chan = hw->conf.chandef.chan;
	struct ieee80211_vif *vif;
	struct mwl_vif *mwl_vif;
	u32 basic = ~0u;
	int idx, rate;

	if (!chan)
		return;

	scoped_guard(spinlock_bh, &priv->vif_lock) {
		list_for_each_entry(mwl_vif, &priv->vif_list, list) {
			vif = mwl_vif_to_ieee80211(mwl_vif);
			if ((vif->type == NL80211_IFTYPE_AP ||
			     vif->type == NL80211_IFTYPE_MESH_POINT) &&
			    vif->bss_conf.basic_rates)
				basic &= vif->bss_conf.basic_rates;
		}
	}

	idx = ffs(basic);
	idx = idx ? idx - 1 : 0;
	if (chan->band == NL80211_BAND_2GHZ)
		rate = idx < ARRAY_SIZE(mwl_rates_24) ? mwl_rates_24[idx].hw_value :
							mwl_rates_24[0].hw_value;
	else
		rate = idx < ARRAY_SIZE(mwl_rates_50) ? mwl_rates_50[idx].hw_value :
							mwl_rates_50[0].hw_value;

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

	switch (vif->type) {
	case NL80211_IFTYPE_AP:
	case NL80211_IFTYPE_MESH_POINT:
		if (vif->type == NL80211_IFTYPE_MESH_POINT &&
		    priv->chip_type != MWL8964)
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
	mwl_vif->broadcast_ssid = 0xFF;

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
	guard(spinlock_bh)(&priv->vif_lock);
	list_add_tail(&mwl_vif->list, &priv->vif_list);

	return 0;
}

static void mwl_mac80211_remove_vif(struct mwl_priv *priv,
				    struct ieee80211_vif *vif)
{
	struct mwl_vif *mwl_vif = mwl_dev_get_vif(vif);

	if (!priv->macids_used)
		return;

	mwl_hif_tx_del_pkts_via_vif(priv->hw, vif);

	priv->macids_used &= ~(1 << mwl_vif->macid);
	scoped_guard(spinlock_bh, &priv->vif_lock)
		list_del(&mwl_vif->list);

	kfree(mwl_vif->beacon_data);
	mwl_vif->beacon_data = NULL;
}

static void mwl_mac80211_remove_interface(struct ieee80211_hw *hw,
					  struct ieee80211_vif *vif)
{
	struct mwl_priv *priv = hw->priv;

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
	struct mwl_priv *priv = hw->priv;
	struct ieee80211_conf *conf = &hw->conf;
	int rc;

	wiphy_debug(hw->wiphy, "change: 0x%x\n", changed);

	/* Copy decrypted frames to monitor interfaces only while there
	 * are any: it costs a copy of each frame.
	 */
	if (changed & IEEE80211_CONF_CHANGE_MONITOR)
		priv->rx_decrypt = !!(conf->flags & IEEE80211_CONF_MONITOR);

	if (conf->flags & IEEE80211_CONF_IDLE)
		rc = mwl_fwcmd_radio_disable(hw);
	else
		rc = mwl_fwcmd_radio_enable(hw);

	if (rc || !(changed & IEEE80211_CONF_CHANGE_CHANNEL))
		return rc;

	if (conf->chandef.chan->band == NL80211_BAND_2GHZ) {
		mwl_fwcmd_set_apmode(hw, AP_MODE_2_4GHZ_11AC_MIXED);
		mwl_fwcmd_set_linkadapt_cs_mode(hw, LINK_CS_STATE_CONSERV);
	} else if (conf->chandef.chan->band == NL80211_BAND_5GHZ) {
		mwl_fwcmd_set_apmode(hw, AP_MODE_11AC);
		mwl_fwcmd_set_linkadapt_cs_mode(hw, LINK_CS_STATE_AUTO);

		/* Not conf->radar_enabled: recent kernels set it once the
		 * channel is set, and do not say so.
		 */
		if (cfg80211_chandef_dfs_required(hw->wiphy, &conf->chandef,
						  NL80211_IFTYPE_AP) > 0)
			mwl_fwcmd_set_radar_detect(hw, MONITOR_START);
		else
			mwl_fwcmd_set_radar_detect(hw, STOP_DETECT_RADAR);
	}

	rc = mwl_fwcmd_set_rf_channel(hw, conf);
	if (rc)
		return rc;
	mwl_mgmt_rate_update(hw, true);
	rc = mwl_fwcmd_max_tx_power(hw, conf, 0);
	if (rc)
		return rc;
	rc = mwl_fwcmd_tx_power(hw, conf, 0);
	if (rc)
		return rc;
	return mwl_fwcmd_set_cdd(hw);
}

static void mwl_mac80211_bss_info_changed_sta(struct ieee80211_hw *hw,
					      struct ieee80211_vif *vif,
					      struct ieee80211_bss_conf *info,
					      u64 changed)
{
	struct mwl_priv *priv = hw->priv;

	if (changed & BSS_CHANGED_ERP_SLOT) {
		if (priv->use_short_slot != vif->bss_conf.use_short_slot) {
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
		mwl_fwcmd_set_aid(hw, vif, vif->bss_conf.bssid,
				  vif->cfg.aid);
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

		/* The firmware doesn't announce a channel switch itself, so
		 * give it the beacon with mac80211's channel switch element,
		 * or clients don't follow the AP.
		 */
		if (vif->bss_conf.csa_active)
			mwl_vif->set_beacon = false;

		if (!mwl_vif->set_beacon) {
			skb = ieee80211_beacon_get(hw, vif, 0);

			/* Retry on the next beacon change if this fails. */
			if (skb) {
				if (!mwl_fwcmd_set_beacon(hw, vif, skb->data,
							  skb->len))
					mwl_vif->set_beacon = true;
				dev_kfree_skb_any(skb);
			}
		} else {
			/* Only the elements that changed, e.g. WSC when the
			 * WPS push button is pressed.
			 */
			skb = ieee80211_beacon_get(hw, vif, 0);
			if (skb) {
				mwl_fwcmd_update_beacon(hw, vif, skb->data,
							skb->len);
				dev_kfree_skb_any(skb);
			}
		}
	}

	if (changed & BSS_CHANGED_BEACON_ENABLED) {
		mwl_fwcmd_bss_start(hw, vif, info->enable_beacon);
		if (info->enable_beacon && priv->chip_type == MWL8964)
			mwl_mac80211_start_keys(hw, vif);
		/* The AP can be stopped and started again with another
		 * configuration on the same interface, as OpenWrt's
		 * "wifi reload" does. Give the firmware the new beacon then.
		 */
		if (!info->enable_beacon)
			mwl_vif->set_beacon = false;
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

/* Delete and add a station of an AP in the 88W8964 firmware, under a new
 * station ID: the old one is freed once the firmware is done with it.
 */
static int mwl_mac80211_renew_sta(struct ieee80211_hw *hw,
				  struct ieee80211_vif *vif,
				  struct ieee80211_sta *sta)
{
	struct mwl_priv *priv = hw->priv;
	struct mwl_vif *mwl_vif = mwl_dev_get_vif(vif);
	struct mwl_sta *sta_info = mwl_dev_get_sta(sta);
	int stnid;
	int rc;

	stnid = utils_assign_stnid(priv, mwl_vif->macid, sta->aid);
	if (!stnid) {
		wiphy_warn(hw->wiphy, "no station ID to renew %pM\n",
			   sta->addr);
		return 0;
	}

	/* The new entry has no key at first. mac80211 holds back data
	 * frames while it replaces the key, so drop those that are already
	 * here for none to go out in the clear. Also forget the block ack
	 * sessions, which are kept by station ID: mac80211 doesn't stop one
	 * that it has not started yet.
	 */
	mwl_hif_tx_del_sta_amsdu_pkts(hw, sta);
	mwl_fwcmd_del_sta_streams(hw, sta);
	mwl_hif_tx_del_pkts_via_sta(hw, sta);

	rc = mwl_fwcmd_set_new_stn_del(hw, vif, sta->addr);
	if (rc) {
		utils_free_stnid(priv, stnid);
		return rc;
	}

	mwl_hif_set_sta_id(hw, sta, false, false);
	sta_info->stnid = stnid;
	sta_info->encr_type = 0;

	rc = mwl_fwcmd_set_new_stn_add_sc4(hw, vif, sta, 0);
	if (!rc && sta_info->wds)
		rc = mwl_fwcmd_set_new_stn_wds_sc4(hw, mwl_vif->macid,
						   sta->addr);
	mwl_hif_set_sta_id(hw, sta, false, true);

	return rc;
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
	bool group_key;
	u8 encr_type;
	u8 *addr;
	u8 *kept;

	mwl_vif = mwl_dev_get_vif(vif);
	addr = sta ? sta->addr : vif->addr;

	/* The 88W8964 firmware takes group frames from a mesh peer for
	 * another network's: it neither decrypts them nor passes them on
	 * whole, so path discovery and broadcasts can't work in a secured
	 * mesh. Refuse its peers in sta_state() instead.
	 */
	if (priv->chip_type == MWL8964 && vif->type == NL80211_IFTYPE_MESH_POINT) {
		if (cmd_param == SET_KEY && !mwl_vif->mesh_secured) {
			mwl_vif->mesh_secured = true;
			wiphy_warn(hw->wiphy, "secured mesh is not supported, only open mesh\n");
		}
		return 1;
	}

	/* mac80211 does BIP in software. Don't tell the firmware anything
	 * about the IGTK: an UPDATE_ENCRYPTION with ENCR_TYPE_DISABLE for
	 * the BSS address would override the encryption type set for the
	 * GTK, and break group addressed traffic.
	 */
	switch (key->cipher) {
	case WLAN_CIPHER_SUITE_AES_CMAC:
	case WLAN_CIPHER_SUITE_BIP_CMAC_256:
	case WLAN_CIPHER_SUITE_BIP_GMAC_128:
	case WLAN_CIPHER_SUITE_BIP_GMAC_256:
		return 1;
	}

	if (sta && mwl_dev_get_sta(sta)->fw_removed)
		return 0;

	kept = mwl_mac80211_kept_key(priv, vif, sta, key);
	group_key = !kept && !sta && key->cipher != WLAN_CIPHER_SUITE_WEP40 &&
		    key->cipher != WLAN_CIPHER_SUITE_WEP104;

	if (cmd_param == SET_KEY) {
		switch (key->cipher) {
		case WLAN_CIPHER_SUITE_WEP40:
		case WLAN_CIPHER_SUITE_WEP104:
			encr_type = ENCR_TYPE_WEP;
			break;
		case WLAN_CIPHER_SUITE_CCMP:
		case WLAN_CIPHER_SUITE_CCMP_256:
		case WLAN_CIPHER_SUITE_GCMP:
		case WLAN_CIPHER_SUITE_GCMP_256:
			/* Only the 88W8964 advertises the 256-bit and GCMP
			 * ciphers.
			 */
			if (key->cipher == WLAN_CIPHER_SUITE_CCMP_256)
				encr_type = ENCR_TYPE_CCMP_256;
			else if (key->cipher == WLAN_CIPHER_SUITE_GCMP)
				encr_type = ENCR_TYPE_GCMP;
			else if (key->cipher == WLAN_CIPHER_SUITE_GCMP_256)
				encr_type = ENCR_TYPE_GCMP_256;
			else
				encr_type = ENCR_TYPE_CCMP;

			if (priv->chip_type != MWL8964)
				key->flags |= IEEE80211_KEY_FLAG_GENERATE_IV;
			/* The 88W8964 firmware encrypts data frames only:
			 * mac80211 encrypts protected management frames, and
			 * they go out on the management queue, which the
			 * firmware sends as it gets it.
			 */
			if (priv->chip_type == MWL8964)
				key->flags |= IEEE80211_KEY_FLAG_SW_MGMT_TX;
			/* The two number their packets each on its own. That
			 * is all that tells two frames apart in the nonce of
			 * GCMP: start those of mac80211 out of reach. And an
			 * action frame with the number 11 starts like a TIM
			 * frame (category 11, action 0), in which the hardware
			 * writes the time: start after it.
			 */
			if (priv->chip_type == MWL8964) {
				u64 pn = 11;

				if (encr_type == ENCR_TYPE_GCMP ||
				    encr_type == ENCR_TYPE_GCMP_256)
					pn |= BIT_ULL(47);
				if (atomic64_read(&key->tx_pn) < pn)
					atomic64_set(&key->tx_pn, pn);
			}
			break;
		case WLAN_CIPHER_SUITE_TKIP:
			if (priv->chip_type != MWL8964)
				key->flags |= IEEE80211_KEY_FLAG_GENERATE_MMIC | IEEE80211_KEY_FLAG_GENERATE_IV;
			encr_type = ENCR_TYPE_TKIP;
			break;
		default:
			encr_type = ENCR_TYPE_DISABLE;
			break;
		}

		/* Once the key of a station is replaced, the firmware passes
		 * its frames on the slow path only, until the station is
		 * added again.
		 */
		if (sta && kept && *kept && vif->type == NL80211_IFTYPE_AP) {
			rc = mwl_mac80211_renew_sta(hw, vif, sta);
			if (rc)
				return rc;
		}

		/* This command also puts the packet number back to 0. While the
		 * old key is in use, that would use its numbers twice.
		 */
		if (!(kept && *kept == encr_type) &&
		    !(group_key && mwl_vif->group_key &&
		      mwl_vif->group_key->cipher == key->cipher)) {
			rc = mwl_fwcmd_update_encryption_enable(hw, vif, addr,
								encr_type);
			if (rc)
				return rc;
		}
		rc = mwl_fwcmd_encryption_set_key(hw, vif, addr, key);
		if (rc)
			return rc;

		if (kept)
			*kept = encr_type;
		if (group_key)
			mwl_vif->group_key = key;
		mwl_vif->is_hw_crypto_enabled = true;
		if (sta) {
			sta_info = mwl_dev_get_sta(sta);
			sta_info->is_key_set = true;
		}
	} else {
		/* The firmware has one group key per BSS and removes it
		 * whatever the key index. When a group key is renewed,
		 * mac80211 first removes the old key with the same index,
		 * which the firmware has already replaced. Passing that on
		 * would remove the key in use.
		 */
		if (group_key) {
			if (mwl_vif->group_key != key)
				return 0;
			mwl_vif->group_key = NULL;
		}

		if (!kept)
			rc = mwl_fwcmd_encryption_remove_key(hw, vif, addr, key);
		/* Group keys come and go with rekeying while the pairwise key
		 * stays in use. WEP keys aren't marked as pairwise.
		 */
		if (vif->type == NL80211_IFTYPE_STATION &&
		    ((key->flags & IEEE80211_KEY_FLAG_PAIRWISE) ||
		     key->cipher == WLAN_CIPHER_SUITE_WEP40 ||
		     key->cipher == WLAN_CIPHER_SUITE_WEP104))
			mwl_vif->is_hw_crypto_enabled = false;
		if (sta && (key->flags & IEEE80211_KEY_FLAG_PAIRWISE)) {
			sta_info = mwl_dev_get_sta(sta);
			sta_info->is_key_set = false;
		}
	}

	return rc;
}

static int mwl_mac80211_set_rts_threshold(struct ieee80211_hw *hw,
					  int radio_idx, u32 value)
{
	return mwl_fwcmd_set_rts_threshold(hw, value);
}

/* The firmware takes the first one, two, three or all four chains, so
 * accept masks of those; cfg80211 has already limited them to the
 * available ones (from the device tree).
 */
static int mwl_mac80211_set_antenna(struct ieee80211_hw *hw, int radio_idx,
				    u32 tx_ant, u32 rx_ant)
{
	static const int ant_tx[] = {
		[0x1] = ANTENNA_TX_1, [0x3] = ANTENNA_TX_2,
		[0x7] = ANTENNA_TX_3, [0xf] = ANTENNA_TX_4_AUTO,
	};
	static const int ant_rx[] = {
		[0x1] = ANTENNA_RX_1, [0x3] = ANTENNA_RX_2,
		[0x7] = ANTENNA_RX_3, [0xf] = ANTENNA_RX_4_AUTO,
	};
	struct mwl_priv *priv = hw->priv;
	int rc;

	if (tx_ant >= ARRAY_SIZE(ant_tx) || !is_power_of_2(tx_ant + 1) ||
	    rx_ant >= ARRAY_SIZE(ant_rx) || !is_power_of_2(rx_ant + 1) ||
	    !tx_ant || !rx_ant)
		return -EINVAL;

	rc = mwl_fwcmd_rf_antenna(hw, WL_ANTENNATYPE_TX, ant_tx[tx_ant]);
	if (!rc)
		rc = mwl_fwcmd_rf_antenna(hw, WL_ANTENNATYPE_RX,
					  ant_rx[rx_ant]);
	if (rc)
		return rc;

	priv->antenna_tx = ant_tx[tx_ant];
	priv->antenna_rx = ant_rx[rx_ant];
	/* mac80211 only gets here while the radio is stopped, so nothing
	 * uses the capabilities yet.
	 */
	mwl_update_stream_caps(priv);

	return 0;
}

static int mwl_mac80211_get_antenna(struct ieee80211_hw *hw, int radio_idx,
				    u32 *tx_ant, u32 *rx_ant)
{
	struct mwl_priv *priv = hw->priv;

	/* antenna_tx is a mask and antenna_rx a count; 0 is all four. */
	*tx_ant = priv->antenna_tx ? priv->antenna_tx : 0xf;
	*rx_ant = priv->antenna_rx ? GENMASK(priv->antenna_rx - 1, 0) : 0xf;

	return 0;
}

static void mwl_mac80211_sta_teardown(struct ieee80211_hw *hw,
				      struct ieee80211_vif *vif,
				      struct ieee80211_sta *sta)
{
	struct mwl_priv *priv = hw->priv;
	struct mwl_sta *sta_info = mwl_dev_get_sta(sta);
	struct mwl_tx_ba_stats *ba_stats;

	mwl_hif_tx_del_sta_amsdu_pkts(hw, sta);
	mwl_fwcmd_del_sta_streams(hw, sta);
	mwl_hif_tx_del_pkts_via_sta(hw, sta);

	/* Going down a state must not fail, so carry on regardless. */
	if (mwl_fwcmd_set_new_stn_del(hw, vif, sta->addr))
		wiphy_warn(hw->wiphy, "failed to delete station %pM\n",
			   sta->addr);

	mwl_hif_set_sta_id(hw, sta, sta_info->link_sta_mode, false);
	/* mac80211 frees the station once this returns, without waiting
	 * for the RX path that may still have it.
	 */
	synchronize_net();

	if (priv->chip_type != MWL8964)
		utils_free_stnid(priv, sta_info->stnid);
	if (vif->type == NL80211_IFTYPE_STATION)
		utils_free_stnid(priv, sta_info->sta_stnid);

	scoped_guard(spinlock_bh, &priv->sta_lock) {
		list_del(&sta_info->list);
		sta_info->ba_hist.enable = false;
		ba_stats = sta_info->ba_hist.ba_stats;
		sta_info->ba_hist.ba_stats = NULL;
	}

	kfree(ba_stats);
}

static void mwl_mac80211_remove_sta_key(struct ieee80211_hw *hw,
					struct ieee80211_vif *vif,
					struct ieee80211_sta *sta,
					struct ieee80211_key_conf *key,
					void *data)
{
	if (!sta || sta != data)
		return;

	/* The keys of a 4-address station hang off its AP/VLAN interface,
	 * which the driver doesn't know.
	 */
	vif = mwl_vif_to_ieee80211(mwl_dev_get_sta(sta)->mwl_vif);
	if (mwl_fwcmd_encryption_remove_key(hw, vif, sta->addr, key))
		wiphy_warn(hw->wiphy, "failed to remove the key of %pM\n",
			   sta->addr);
}

/* The 88W8864 and 88W8964 firmware don't cope with a station on two BSSes:
 * when it is removed from the first one, which hostapd does a few seconds
 * after the station has moved, it stops working on the second one too. So
 * take it out of the first one before adding it to the second. mac80211
 * keeps the old station until hostapd removes it; the firmware isn't told
 * about that.
 */
static void mwl_mac80211_sta_evict(struct ieee80211_hw *hw, u8 *addr)
{
	struct mwl_priv *priv = hw->priv;
	struct ieee80211_sta *sta;
	struct ieee80211_vif *vif;
	struct mwl_sta *sta_info;

	/* mac80211 can't remove the station while the wiphy mutex is held. */
	scoped_guard(spinlock_bh, &priv->sta_lock)
		sta_info = utils_find_sta(priv, addr);
	if (!sta_info || sta_info->mwl_vif->type != NL80211_IFTYPE_AP)
		return;

	sta = mwl_sta_to_ieee80211(sta_info);
	vif = mwl_vif_to_ieee80211(sta_info->mwl_vif);

	WRITE_ONCE(sta_info->fw_removed, true);
	/* Wait for the TX path to stop using the station. */
	synchronize_net();
	ieee80211_iter_keys(hw, NULL, mwl_mac80211_remove_sta_key, sta);
	mwl_mac80211_sta_teardown(hw, vif, sta);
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
	struct mwl_sta *sta_info;
	struct ieee80211_key_conf *key;
	int rc;
	int i;

	if (vif->type == NL80211_IFTYPE_STATION)
		sta->aid = 1;
	mwl_vif = mwl_dev_get_vif(vif);
	if (vif->type == NL80211_IFTYPE_AP)
		mwl_mac80211_sta_evict(hw, sta->addr);
	stnid = utils_assign_stnid(priv, mwl_vif->macid, sta->aid);
	if (!stnid)
		return -EPERM;
	if (vif->type == NL80211_IFTYPE_STATION) {
		sta_stnid = utils_assign_stnid(priv, mwl_vif->macid,
					       sta->aid + 1);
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
	scoped_guard(spinlock_bh, &priv->sta_lock)
		list_add_tail(&sta_info->list, &priv->sta_list);

	if (vif->type == NL80211_IFTYPE_STATION)
		mwl_fwcmd_set_new_stn_del(hw, vif, sta->addr);

	if (priv->chip_type == MWL8964) {
		/* The firmware builds the header of every data frame from
		 * the station entry, so a WDS entry would send EAPOL as
		 * 4-address frames, which the AP drops before the port is
		 * authorized. Add the AP as a plain station and switch it
		 * in sta_state().
		 */
		sta_info->wds_on_authorize =
			vif->type == NL80211_IFTYPE_STATION && use_4addr;
		rc = mwl_fwcmd_set_new_stn_add_sc4(hw, vif, sta, 0);
	} else
		rc = mwl_fwcmd_set_new_stn_add(hw, vif, sta);

	if (rc) {
		/* mac80211 won't call sta_remove() for a station whose
		 * sta_add() failed, so undo everything here.
		 */
		scoped_guard(spinlock_bh, &priv->sta_lock)
			list_del(&sta_info->list);
		utils_free_stnid(priv, stnid);
		if (vif->type == NL80211_IFTYPE_STATION)
			utils_free_stnid(priv, sta_stnid);
		return rc;
	}

	sta_info->link_sta_mode = (vif->type == NL80211_IFTYPE_STATION) &&
				  (!use_4addr || sta_info->wds_on_authorize);
	mwl_hif_set_sta_id(hw, sta, sta_info->link_sta_mode, true);

	for (i = 0; i < NUM_WEP_KEYS; i++) {
		key = (void *)mwl_vif->wep_key_conf[i].key;

		if (mwl_vif->wep_key_conf[i].enabled)
			mwl_mac80211_set_key(hw, SET_KEY, vif, sta, key);
	}

	mwl_get_rateinfo(priv, sta->addr, sta_info);

	return 0;
}

static void mwl_mac80211_sta_remove(struct ieee80211_hw *hw,
				    struct ieee80211_vif *vif,
				    struct ieee80211_sta *sta)
{
	if (!mwl_dev_get_sta(sta)->fw_removed)
		mwl_mac80211_sta_teardown(hw, vif, sta);
}

static int mwl_mac80211_sta_authorize_wds(struct ieee80211_hw *hw,
					  struct ieee80211_vif *vif,
					  struct ieee80211_sta *sta)
{
	struct mwl_vif *mwl_vif = mwl_dev_get_vif(vif);
	struct mwl_sta *sta_info = mwl_dev_get_sta(sta);
	int rc;

	rc = mwl_fwcmd_set_new_stn_wds_sc4(hw, mwl_vif->macid, sta->addr);
	if (rc)
		return rc;

	/* The firmware now reports the AP's frames under its own station
	 * ID, as it does for a station that was added in WDS mode.
	 */
	mwl_hif_set_sta_id(hw, sta, false, true);
	mwl_hif_set_sta_id(hw, sta, true, false);
	sta_info->link_sta_mode = false;
	WRITE_ONCE(sta_info->wds, true);
	sta_info->wds_on_authorize = false;

	return 0;
}

static int mwl_mac80211_sta_state(struct ieee80211_hw *hw,
				  struct ieee80211_vif *vif,
				  struct ieee80211_sta *sta,
				  enum ieee80211_sta_state old_state,
				  enum ieee80211_sta_state new_state)
{
	struct mwl_sta *sta_info = mwl_dev_get_sta(sta);

	/* Add and remove the station where mac80211 would call
	 * sta_add()/sta_remove(): its capabilities are known by then.
	 */
	if (old_state == IEEE80211_STA_AUTH &&
	    new_state == IEEE80211_STA_ASSOC)
		return mwl_mac80211_sta_add(hw, vif, sta);

	if (old_state == IEEE80211_STA_ASSOC &&
	    new_state == IEEE80211_STA_AUTH)
		mwl_mac80211_sta_remove(hw, vif, sta);

	if (old_state == IEEE80211_STA_ASSOC && new_state == IEEE80211_STA_AUTHORIZED &&
	    vif->type == NL80211_IFTYPE_MESH_POINT && mwl_dev_get_vif(vif)->mesh_secured)
		return -EOPNOTSUPP;

	if (old_state == IEEE80211_STA_ASSOC && new_state == IEEE80211_STA_AUTHORIZED &&
	    sta_info->wds_on_authorize)
		return mwl_mac80211_sta_authorize_wds(hw, vif, sta);

	return 0;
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

	/* cfg80211 passes an uninitialized struct; stack garbage in
	 * filled would make it report fields that were never set.
	 */
	memset(survey, 0, sizeof(*survey));

	/* Bring the channel the radio is on up to date once per dump. */
	if (!idx)
		mwl_fwcmd_update_survey(hw);

	if (idx >= priv->survey_num)
		return -ENOENT;

	survey_info = &priv->survey_info[idx];
	if (survey_info->channel == hw->conf.chandef.chan &&
	    !(hw->conf.flags & IEEE80211_CONF_OFFCHANNEL))
		survey->filled |= SURVEY_INFO_IN_USE;

	survey->channel = survey_info->channel;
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

	/* The station's streams went with its firmware entry. */
	if (sta_info->fw_removed) {
		switch (action) {
		case IEEE80211_AMPDU_TX_STOP_CONT:
			ieee80211_stop_tx_ba_cb_irqsafe(vif, addr, tid);
			return 0;
		case IEEE80211_AMPDU_RX_STOP:
		case IEEE80211_AMPDU_TX_STOP_FLUSH:
		case IEEE80211_AMPDU_TX_STOP_FLUSH_CONT:
			return 0;
		default:
			return -EINVAL;
		}
	}

	spin_lock_bh(&priv->stream_lock);

	stream = mwl_fwcmd_lookup_stream(hw, sta, tid);

	switch (action) {
	case IEEE80211_AMPDU_RX_START:
		if (priv->chip_type == MWL8964) {
			struct mwl_ampdu_stream tmp = {};

			tmp.sta = sta;
			tmp.tid = tid;
			spin_unlock_bh(&priv->stream_lock);
			rc = mwl_fwcmd_create_ba(hw, &tmp, vif,
						 BA_FLAG_DIRECTION_DOWN,
						 buf_size, params->ssn,
						 params->amsdu);
			spin_lock_bh(&priv->stream_lock);
		}
		break;
	case IEEE80211_AMPDU_RX_STOP:
		if (priv->chip_type == MWL8964) {
			struct mwl_ampdu_stream tmp = {};

			tmp.sta = sta;
			tmp.tid = tid;
			spin_unlock_bh(&priv->stream_lock);
			/* RX_STOP must not fail: there is nothing mac80211
			 * could do about it.
			 */
			if (mwl_fwcmd_destroy_ba(hw, &tmp,
						 BA_FLAG_DIRECTION_DOWN))
				wiphy_warn(hw->wiphy,
					   "failed to stop rx ba session for %pM tid %u\n",
					   sta->addr, tid);
			spin_lock_bh(&priv->stream_lock);
		}
		break;
	case IEEE80211_AMPDU_TX_START:
		if (!sta_info->is_ampdu_allowed) {
			wiphy_warn(hw->wiphy, "ampdu not allowed\n");
			rc = -EPERM;
			break;
		}

		/* The 88W8964 looks up a fixed slot, which is unused if the
		 * driver didn't start this session itself.
		 */
		if (!stream || stream->state == AMPDU_NO_STREAM) {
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
		if (rc) {
			mwl_fwcmd_remove_stream(hw, stream);
			break;
		}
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
	int rc = 0;

	rc = mwl_fwcmd_set_switch_channel(hw, ch_switch);

	return rc;
}

static void mwl_mac80211_sw_scan_start(struct ieee80211_hw *hw,
				       struct ieee80211_vif *vif,
				       const u8 *mac_addr)
{
	struct mwl_priv *priv = hw->priv;

	priv->sw_scanning = true;
}

static void mwl_mac80211_sw_scan_complete(struct ieee80211_hw *hw,
					  struct ieee80211_vif *vif)
{
	struct mwl_priv *priv = hw->priv;

	priv->sw_scanning = false;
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
	.set_antenna        = mwl_mac80211_set_antenna,
	.get_antenna        = mwl_mac80211_get_antenna,
	.sta_state          = mwl_mac80211_sta_state,
	.conf_tx            = mwl_mac80211_conf_tx,
	.get_stats          = mwl_mac80211_get_stats,
	.get_survey         = mwl_mac80211_get_survey,
	.ampdu_action       = mwl_mac80211_ampdu_action,
	.pre_channel_switch = mwl_mac80211_chnl_switch,
	.sw_scan_start      = mwl_mac80211_sw_scan_start,
	.sw_scan_complete   = mwl_mac80211_sw_scan_complete,
	.wake_tx_queue      = mwl_hif_wake_tx_queue,
	.add_chanctx        = ieee80211_emulate_add_chanctx,
	.remove_chanctx     = ieee80211_emulate_remove_chanctx,
	.change_chanctx     = ieee80211_emulate_change_chanctx,
	.switch_vif_chanctx = ieee80211_emulate_switch_vif_chanctx,
};

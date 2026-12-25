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

/* Description:  This file implements core layer related functions. */

#include <linux/etherdevice.h>
#include <linux/of_net.h>
#include <linux/property.h>

#include "sysadpt.h"
#include "core.h"
#include "thermal.h"
#include "debugfs.h"
#include "hif/fwcmd.h"
#include "hif/hif-ops.h"
#include "compat.h"

#define INVALID_WATCHDOG 0xAA

static const struct ieee80211_channel mwl_channels_24[] = {
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2412, .hw_value = 1, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2417, .hw_value = 2, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2422, .hw_value = 3, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2427, .hw_value = 4, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2432, .hw_value = 5, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2437, .hw_value = 6, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2442, .hw_value = 7, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2447, .hw_value = 8, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2452, .hw_value = 9, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2457, .hw_value = 10, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2462, .hw_value = 11, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2467, .hw_value = 12, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2472, .hw_value = 13, },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2484, .hw_value = 14, },
};

static const struct ieee80211_rate mwl_rates_24[] = {
	{ .bitrate = 10, .hw_value = 2, },
	{ .bitrate = 20, .hw_value = 4,
	  .flags = IEEE80211_RATE_SHORT_PREAMBLE, },
	{ .bitrate = 55, .hw_value = 11,
	  .flags = IEEE80211_RATE_SHORT_PREAMBLE, },
	{ .bitrate = 110, .hw_value = 22,
	  .flags = IEEE80211_RATE_SHORT_PREAMBLE, },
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

static const struct ieee80211_channel mwl_channels_50[] = {
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5180, .hw_value = 36, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5200, .hw_value = 40, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5220, .hw_value = 44, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5240, .hw_value = 48, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5260, .hw_value = 52, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5280, .hw_value = 56, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5300, .hw_value = 60, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5320, .hw_value = 64, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5500, .hw_value = 100, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5520, .hw_value = 104, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5540, .hw_value = 108, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5560, .hw_value = 112, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5580, .hw_value = 116, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5600, .hw_value = 120, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5620, .hw_value = 124, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5640, .hw_value = 128, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5660, .hw_value = 132, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5680, .hw_value = 136, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5700, .hw_value = 140, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5720, .hw_value = 144, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5745, .hw_value = 149, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5765, .hw_value = 153, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5785, .hw_value = 157, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5805, .hw_value = 161, },
	{ .band = NL80211_BAND_5GHZ, .center_freq = 5825, .hw_value = 165, },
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

static const u32 cipher_suites[] = {
	WLAN_CIPHER_SUITE_WEP40,
	WLAN_CIPHER_SUITE_WEP104,
	WLAN_CIPHER_SUITE_TKIP,
	WLAN_CIPHER_SUITE_CCMP,
	/* Do not add hardware supported ciphers before this line.
	 * Allow software encryption for all chips. Don't forget to
	 * update n_cipher_suites below.
	 */
	WLAN_CIPHER_SUITE_AES_CMAC,
};

static const u32 cipher_suites_8964[] = {
	WLAN_CIPHER_SUITE_WEP40,
	WLAN_CIPHER_SUITE_WEP104,
	WLAN_CIPHER_SUITE_TKIP,
	WLAN_CIPHER_SUITE_CCMP,
	WLAN_CIPHER_SUITE_CCMP_256,
	WLAN_CIPHER_SUITE_GCMP,
	WLAN_CIPHER_SUITE_GCMP_256,
	/* Software encryption only. */
	WLAN_CIPHER_SUITE_AES_CMAC,
	WLAN_CIPHER_SUITE_BIP_CMAC_256,
	WLAN_CIPHER_SUITE_BIP_GMAC_128,
	WLAN_CIPHER_SUITE_BIP_GMAC_256,
};

static const struct ieee80211_iface_limit ap_if_limits[] = {
	{ .max = SYSADPT_NUM_OF_AP, .types = BIT(NL80211_IFTYPE_AP) },
#if defined(CPTCFG_MAC80211_MESH) || defined(CONFIG_MAC80211_MESH)
	{ .max = SYSADPT_NUM_OF_MESH, .types = BIT(NL80211_IFTYPE_MESH_POINT) },
#endif
	{ .max = SYSADPT_NUM_OF_CLIENT, .types = BIT(NL80211_IFTYPE_STATION) },
};

static const struct ieee80211_iface_combination ap_if_comb = {
	.limits = ap_if_limits,
	.n_limits = ARRAY_SIZE(ap_if_limits),
	.max_interfaces = SYSADPT_NUM_OF_AP,
	.num_different_channels = 1,
	.radar_detect_widths =	BIT(NL80211_CHAN_WIDTH_20_NOHT) |
				BIT(NL80211_CHAN_WIDTH_20) |
				BIT(NL80211_CHAN_WIDTH_40) |
				BIT(NL80211_CHAN_WIDTH_80) |
				BIT(NL80211_CHAN_WIDTH_160),
};

/* The Marvell firmware of the 88W8864 and 88W8897 builds the header of
 * data frames itself and has no mesh control field, so peering works but
 * no data passes. The 88W8964 sends mesh data as raw frames instead, and
 * the open firmware of the 88W8864 supports mesh.
 */
static const struct ieee80211_iface_limit ap_if_limits_no_mesh[] = {
	{ .max = SYSADPT_NUM_OF_AP, .types = BIT(NL80211_IFTYPE_AP) },
	{ .max = SYSADPT_NUM_OF_CLIENT, .types = BIT(NL80211_IFTYPE_STATION) },
};

static const struct ieee80211_iface_combination ap_if_comb_no_mesh = {
	.limits = ap_if_limits_no_mesh,
	.n_limits = ARRAY_SIZE(ap_if_limits_no_mesh),
	.max_interfaces = SYSADPT_NUM_OF_AP,
	.num_different_channels = 1,
	.radar_detect_widths =	BIT(NL80211_CHAN_WIDTH_20_NOHT) |
				BIT(NL80211_CHAN_WIDTH_20) |
				BIT(NL80211_CHAN_WIDTH_40) |
				BIT(NL80211_CHAN_WIDTH_80) |
				BIT(NL80211_CHAN_WIDTH_160),
};

struct region_code_mapping {
	const char *alpha2;
	u32 region_code;
};

static const struct region_code_mapping regmap[] = {
	{"US", 0x10}, /* US FCC */
	{"CA", 0x20}, /* Canada */
	{"FR", 0x30}, /* France */
	{"ES", 0x31}, /* Spain  */
	{"FR", 0x32}, /* France */
	{"JP", 0x40}, /* Japan  */
	{"TW", 0x80}, /* Taiwan */
	{"AU", 0x81}, /* Australia */
	{"CN", 0x90}, /* China (Asia) */
};

static int mwl_prepare_cmd_buf(struct mwl_priv *priv)
{
	priv->pcmd_buf = dmam_alloc_coherent(priv->dev,
					      MWL_CMD_BUF_SIZE,
					      &priv->pphys_cmd_buf,
					      GFP_KERNEL);
	if (!priv->pcmd_buf) {
		wiphy_err(priv->hw->wiphy,
			  "cannot alloc memory for command buffer\n");
		return -ENOMEM;
	}
	wiphy_debug(priv->hw->wiphy,
		    "priv->pcmd_buf = %p  priv->pphys_cmd_buf = %pad\n",
		    priv->pcmd_buf, &priv->pphys_cmd_buf);

	return 0;
}

/* The open-source 88W8864 firmware announces itself by its release number
 * (7.2.240.x); each feature the driver relies on came with a given patch
 * level of it.
 */
static bool mwl_open_fw_at_least(struct mwl_priv *priv, u32 patch)
{
	u32 rel = priv->hw_data.fw_release_num;

	return priv->chip_type == MWL8864 &&
	       (rel & MWL_OPEN_FW_MASK) == MWL_OPEN_FW_RELEASE &&
	       (rel & ~MWL_OPEN_FW_MASK) >= patch;
}

static int mwl_init_firmware(struct mwl_priv *priv, const char *fw_name)
{
	int rc;

	rc = request_firmware(&priv->fw_ucode, fw_name, priv->dev);
	if (rc) {
		wiphy_err(priv->hw->wiphy,
			  "cannot find firmware image <%s>\n", fw_name);
		return rc;
	}

	rc = mwl_hif_download_firmware(priv->hw);
	if (rc) {
		wiphy_err(priv->hw->wiphy,
			  "cannot download firmware image <%s>\n", fw_name);
		release_firmware(priv->fw_ucode);
		return rc;
	}

	return 0;
}

/* The PCI core attaches the device's node, a child of the PCIe port with
 * a matching reg, to the device's fwnode. Older device trees describe the
 * radio in a "mwlwifi" node of the port instead, without a reg: the PCI
 * core leaves that one alone, so look for it among the port's children.
 */
static struct fwnode_handle *mwl_get_fwnode(struct device *dev)
{
	if (dev_fwnode(dev))
		return fwnode_handle_get(dev_fwnode(dev));

	return dev->parent ?
	       device_get_named_child_node(dev->parent, "mwlwifi") : NULL;
}

static void mwl_process_fw_props(struct mwl_priv *priv)
{
	struct fwnode_handle *node = mwl_get_fwnode(priv->dev);
	u32 chainmask[2];

	if (!node)
		return;

	/* An older device tree disables a band by the presence of its
	 * property; ieee80211-freq-limit has replaced both.
	 */
	priv->disable_2g = fwnode_property_present(node, "marvell,2ghz");
	priv->disable_5g = fwnode_property_present(node, "marvell,5ghz");

	/* <tx rx>; ignored unless both cells are present */
	if (!fwnode_property_read_u32_array(node, "marvell,chainmask",
					    chainmask, ARRAY_SIZE(chainmask))) {
		if (chainmask[0] == 2)
			priv->antenna_tx = ANTENNA_TX_2;
		else if (chainmask[0] == 3)
			priv->antenna_tx = ANTENNA_TX_3;

		if (chainmask[1] == 2)
			priv->antenna_rx = ANTENNA_RX_2;
		else if (chainmask[1] == 3)
			priv->antenna_rx = ANTENNA_RX_3;
	}

	priv->pwr_node = fwnode_get_named_child_node(node,
						     "marvell,powertable");
	fwnode_handle_put(node);
}

/* Each power table entry is channel, setcap, the power levels, cdd and
 * txantenna2, one cell each.
 */
#define MWL_PWR_TBL_ENTRY_CELLS (2 + SYSADPT_TX_POWER_LEVEL_TOTAL + 2)

/* Pick the power table the way mt76 picks its power-limits node: the
 * first child of marvell,powertable whose "country" or "regdomain" string
 * list names the new country or DFS region, else the last child with
 * neither property.
 */
static struct fwnode_handle *mwl_find_pwr_node(struct mwl_priv *priv,
					       const char *alpha2)
{
	static const char *const region_names[] = {
		[NL80211_DFS_FCC] = "FCC",
		[NL80211_DFS_ETSI] = "ETSI",
		[NL80211_DFS_JP] = "JP",
	};
	struct fwnode_handle *cur, *fallback = NULL;
	const char *region = NULL;

	if (priv->dfs_region < ARRAY_SIZE(region_names))
		region = region_names[priv->dfs_region];

	fwnode_for_each_child_node(priv->pwr_node, cur) {
		if (!fwnode_property_present(cur, "country") &&
		    !fwnode_property_present(cur, "regdomain")) {
			fwnode_handle_put(fallback);
			fallback = fwnode_handle_get(cur);
			continue;
		}

		if (fwnode_property_match_string(cur, "country", alpha2) >= 0 ||
		    (region &&
		     fwnode_property_match_string(cur, "regdomain", region) >= 0)) {
			fwnode_handle_put(fallback);
			return cur;
		}
	}

	return fallback;
}

static void mwl_dump_pwr_tbl(struct mwl_priv *priv, struct fwnode_handle *fw,
			     const char *prop, int entries)
{
	char buf[SYSADPT_TX_POWER_LEVEL_TOTAL * 5 + 1];
	int i, j, len;

	wiphy_debug(priv->hw->wiphy, "power table: %pfw %s\n", fw,
		    prop);
	for (i = 0; i < entries; i++) {
		struct mwl_tx_pwr_tbl *tbl = &priv->tx_pwr_tbl[i];

		wiphy_debug(priv->hw->wiphy, "Channel: %d: 0x%x 0x%x 0x%x\n",
			    tbl->channel, tbl->setcap, tbl->cdd,
			    tbl->txantenna2);
		buf[0] = '\0';
		len = 0;
		for (j = 0; j < SYSADPT_TX_POWER_LEVEL_TOTAL; j++)
			len += scnprintf(buf + len, sizeof(buf) - len, "%x ",
					 tbl->tx_power[j]);
		wiphy_debug(priv->hw->wiphy, "%s\n", buf);
	}
}

static void mwl_parse_pwr_tbl(struct mwl_priv *priv, struct fwnode_handle *fw,
			      const char *prop)
{
	u32 *cells __free(kfree) = NULL;
	const u32 *val;
	int count, entries, i, j;

	count = fwnode_property_count_u32(fw, prop);
	entries = min_t(int, count / MWL_PWR_TBL_ENTRY_CELLS,
			SYSADPT_MAX_NUM_CHANNELS);
	if (entries <= 0)
		return;

	count = entries * MWL_PWR_TBL_ENTRY_CELLS;
	cells = kmalloc_array(count, sizeof(*cells), GFP_KERNEL);
	if (!cells ||
	    fwnode_property_read_u32_array(fw, prop, cells, count))
		return;

	memset(priv->tx_pwr_tbl, 0, sizeof(priv->tx_pwr_tbl));

	val = cells;
	for (i = 0; i < entries; i++) {
		struct mwl_tx_pwr_tbl *tbl = &priv->tx_pwr_tbl[i];

		tbl->channel = *val++;
		tbl->setcap = *val++;
		for (j = 0; j < SYSADPT_TX_POWER_LEVEL_TOTAL; j++)
			tbl->tx_power[j] = *val++;
		tbl->cdd = !!*val++;
		tbl->txantenna2 = *val++;
	}

	mwl_dump_pwr_tbl(priv, fw, prop, entries);
}

/* Replace the power table with the device tree one for the new region.
 * Only complete entries that fit in the table are loaded.
 */
static void mwl_load_pwr_tbl(struct mwl_priv *priv, const char *alpha2)
{
	const char *region = priv->dfs_region == NL80211_DFS_ETSI ? "ETSI" :
								    "FCC";
	struct fwnode_handle *fw;

	if (priv->chip_type == MWL8997 || !priv->pwr_node)
		return;

	fw = mwl_find_pwr_node(priv, alpha2);
	if (fw) {
		mwl_parse_pwr_tbl(priv, fw, "table");
		fwnode_handle_put(fw);
		return;
	}

	/* An older device tree has one property per table instead of a node,
	 * named after a country, FCC or ETSI.
	 */
	mwl_parse_pwr_tbl(priv, priv->pwr_node,
			  fwnode_property_present(priv->pwr_node, alpha2) ?
			  alpha2 : region);
}

static void mwl_reg_notifier(struct wiphy *wiphy,
			     struct regulatory_request *request)
{
	struct ieee80211_hw *hw = wiphy_to_ieee80211_hw(wiphy);
	struct mwl_priv *priv = hw->priv;

	if (priv->forbidden_setting) {
		/* The firmware keeps its own power table either way, so
		 * push its country back on any other one. A region code
		 * missing from regmap[] gives no country to hint.
		 */
		if (priv->fw_alpha2[0] &&
		    (!priv->regulatory_set ||
		     memcmp(priv->fw_alpha2, request->alpha2, 2)))
			regulatory_hint(wiphy, priv->fw_alpha2);
		priv->regulatory_set = true;
		return;
	}

	priv->dfs_region = request->dfs_region;
	mwl_load_pwr_tbl(priv, request->alpha2);
}

static void mwl_regd_init(struct mwl_priv *priv)
{
	u8 region_code;
	u8 num_channels;
	int rc;
	int i;

	/* hook regulatory domain change notification */
	priv->hw->wiphy->reg_notifier = mwl_reg_notifier;

	if (priv->chip_type == MWL8964)
		rc = mwl_fwcmd_get_pwr_tbl_sc4(priv->hw,
					       &priv->device_pwr_tbl[0],
					       &region_code,
					       &num_channels,
					       0);
	else
		rc = mwl_fwcmd_get_device_pwr_tbl(priv->hw,
						  &priv->device_pwr_tbl[0],
						  &region_code,
						  &num_channels,
						  0);
	if (rc)
		return;

	if (num_channels > SYSADPT_MAX_NUM_CHANNELS) {
		wiphy_warn(priv->hw->wiphy,
			   "firmware power table has %u channels, using %u\n",
			   num_channels, SYSADPT_MAX_NUM_CHANNELS);
		num_channels = SYSADPT_MAX_NUM_CHANNELS;
	}
	priv->number_of_channels = num_channels;

	priv->forbidden_setting = true;

	/* Every reply carries the channel count again; ignore it. */
	for (i = 1; i < priv->number_of_channels; i++) {
		if (priv->chip_type == MWL8964)
			mwl_fwcmd_get_pwr_tbl_sc4(priv->hw,
						  &priv->device_pwr_tbl[i],
						  &region_code,
						  &num_channels,
						  i);
		else
			mwl_fwcmd_get_device_pwr_tbl(priv->hw,
						     &priv->device_pwr_tbl[i],
						     &region_code,
						     &num_channels,
						     i);
	}

	for (i = 0; i < ARRAY_SIZE(regmap); i++)
		if (regmap[i].region_code == priv->fw_region_code) {
			memcpy(priv->fw_alpha2, regmap[i].alpha2, 2);
			return;
		}

	wiphy_info(priv->hw->wiphy,
		   "unknown firmware region code 0x%x, no regulatory hint\n",
		   priv->fw_region_code);
}

static void mwl_set_ht_caps(struct mwl_priv *priv,
			    struct ieee80211_supported_band *band)
{
	struct ieee80211_hw *hw;
	const u8 ant_rx_no[ANTENNA_RX_MAX] = { 3, 1, 2, 3};
	int i;

	hw = priv->hw;

	band->ht_cap.ht_supported = 1;
	if (priv->chip_type == MWL8964)
		band->ht_cap.cap |= IEEE80211_HT_CAP_MAX_AMSDU;
	band->ht_cap.cap |= IEEE80211_HT_CAP_LDPC_CODING;
	band->ht_cap.cap |= IEEE80211_HT_CAP_SUP_WIDTH_20_40;
	band->ht_cap.cap |= IEEE80211_HT_CAP_SM_PS;
	band->ht_cap.cap |= IEEE80211_HT_CAP_SGI_20;
	band->ht_cap.cap |= IEEE80211_HT_CAP_SGI_40;

	if (band->band == NL80211_BAND_2GHZ) {
		band->ht_cap.cap |= IEEE80211_HT_CAP_DSSSCCK40;
	}

	if ((priv->chip_type == MWL8997) &&
	    (priv->antenna_tx != ANTENNA_TX_1)) {
		band->ht_cap.cap |= IEEE80211_HT_CAP_TX_STBC;
		band->ht_cap.cap |= FIELD_PREP(IEEE80211_HT_CAP_RX_STBC, 1);
	}

	ieee80211_hw_set(hw, AMPDU_AGGREGATION);
	ieee80211_hw_set(hw, SUPPORTS_AMSDU_IN_AMPDU);
	band->ht_cap.ampdu_factor = IEEE80211_HT_MAX_AMPDU_64K;
	band->ht_cap.ampdu_density = IEEE80211_HT_MPDU_DENSITY_4;

	for (i = 0; i < ant_rx_no[priv->antenna_rx]; i++)
		band->ht_cap.mcs.rx_mask[i] = 0xff;
	band->ht_cap.mcs.rx_mask[4] = 0x01;

	band->ht_cap.mcs.tx_params = IEEE80211_HT_MCS_TX_DEFINED;
	/* 150 Mb/s per stream at 40 MHz with a short guard interval */
	band->ht_cap.mcs.rx_highest =
		cpu_to_le16(150 * ant_rx_no[priv->antenna_rx]);
}

static void mwl_set_vht_caps(struct mwl_priv *priv,
			     struct ieee80211_supported_band *band)
{
	/* Chains in each direction; 0 (auto) means all four. */
	u32 tx_chains = hweight32(priv->antenna_tx ? priv->antenna_tx : 0xf);
	u32 rx_chains = priv->antenna_rx ? priv->antenna_rx : 4;
	/* Highest long-GI 80 MHz rate of the streams in the MCS maps below */
	static const u16 highest[] = { 390, 390, 780, 1170, 1170 };

	band->vht_cap.vht_supported = 1;

	if (priv->chip_type == MWL8964) {
		band->vht_cap.cap |= IEEE80211_VHT_CAP_MAX_MPDU_LENGTH_11454;
		band->vht_cap.cap |= IEEE80211_VHT_CAP_SHORT_GI_160;
		band->vht_cap.cap |= IEEE80211_VHT_CAP_SUPP_CHAN_WIDTH_160MHZ;
	} else
		band->vht_cap.cap |= IEEE80211_VHT_CAP_MAX_MPDU_LENGTH_3895;
	band->vht_cap.cap |= IEEE80211_VHT_CAP_RXLDPC;
	band->vht_cap.cap |= IEEE80211_VHT_CAP_SHORT_GI_80;
	band->vht_cap.cap |= IEEE80211_VHT_CAP_RXSTBC_1;
	if (priv->antenna_tx != ANTENNA_TX_1) {
		band->vht_cap.cap |= IEEE80211_VHT_CAP_SU_BEAMFORMER_CAPABLE;
		if (priv->chip_type == MWL8964)
			band->vht_cap.cap |=
				IEEE80211_VHT_CAP_MU_BEAMFORMER_CAPABLE;
	}
	band->vht_cap.cap |= IEEE80211_VHT_CAP_SU_BEAMFORMEE_CAPABLE;
	if (priv->chip_type == MWL8964)
		band->vht_cap.cap |= IEEE80211_VHT_CAP_MU_BEAMFORMEE_CAPABLE;
	band->vht_cap.cap |= IEEE80211_VHT_CAP_MAX_A_MPDU_LENGTH_EXPONENT_MASK;
	band->vht_cap.cap |= IEEE80211_VHT_CAP_RX_ANTENNA_PATTERN;
	band->vht_cap.cap |= IEEE80211_VHT_CAP_TX_ANTENNA_PATTERN;
	if (priv->chip_type == MWL8997) {
		if (priv->antenna_tx != ANTENNA_TX_1)
			band->vht_cap.cap |= IEEE80211_VHT_CAP_TXSTBC;
	}

	if (priv->antenna_rx == ANTENNA_RX_1)
		band->vht_cap.vht_mcs.rx_mcs_map = cpu_to_le16(0xfffe);
	else if (priv->antenna_rx == ANTENNA_RX_2)
		band->vht_cap.vht_mcs.rx_mcs_map = cpu_to_le16(0xfffa);
	else
		band->vht_cap.vht_mcs.rx_mcs_map = cpu_to_le16(0xffea);

	if (priv->antenna_tx == ANTENNA_TX_1)
		band->vht_cap.vht_mcs.tx_mcs_map = cpu_to_le16(0xfffe);
	else if (priv->antenna_tx == ANTENNA_TX_2)
		band->vht_cap.vht_mcs.tx_mcs_map = cpu_to_le16(0xfffa);
	else
		band->vht_cap.vht_mcs.tx_mcs_map = cpu_to_le16(0xffea);

	/* Each from its own direction: a client limits what it sends by the
	 * AP's RX highest rate.
	 */
	band->vht_cap.vht_mcs.rx_highest = cpu_to_le16(highest[rx_chains]);
	band->vht_cap.vht_mcs.tx_highest = cpu_to_le16(highest[tx_chains]);

	if (band->vht_cap.cap & (IEEE80211_VHT_CAP_SU_BEAMFORMEE_CAPABLE |
	    IEEE80211_VHT_CAP_MU_BEAMFORMEE_CAPABLE)) {
		band->vht_cap.cap |=
			FIELD_PREP(IEEE80211_VHT_CAP_BEAMFORMEE_STS_MASK,
				   rx_chains - 1);
	}

	if (band->vht_cap.cap & (IEEE80211_VHT_CAP_SU_BEAMFORMER_CAPABLE |
	    IEEE80211_VHT_CAP_MU_BEAMFORMER_CAPABLE)) {
		band->vht_cap.cap |=
			FIELD_PREP(IEEE80211_VHT_CAP_SOUNDING_DIMENSIONS_MASK,
				   tx_chains - 1);
	}
}

/* Rebuild the HT and VHT capabilities of the bands for the current
 * antenna_tx and antenna_rx.
 */
void mwl_update_stream_caps(struct mwl_priv *priv)
{
	struct ieee80211_supported_band *bands[] = {
		priv->disable_2g ? NULL : &priv->band_24,
		priv->disable_5g ? NULL : &priv->band_50,
	};
	int i;

	for (i = 0; i < ARRAY_SIZE(bands); i++) {
		if (!bands[i])
			continue;
		memset(&bands[i]->ht_cap, 0, sizeof(bands[i]->ht_cap));
		memset(&bands[i]->vht_cap, 0, sizeof(bands[i]->vht_cap));
		mwl_set_ht_caps(priv, bands[i]);
		mwl_set_vht_caps(priv, bands[i]);
	}
}

static void mwl_set_caps(struct mwl_priv *priv)
{
	struct ieee80211_hw *hw;

	hw = priv->hw;

	/* set up band information for 2.4G */
	BUILD_BUG_ON(sizeof(priv->channels_24) != sizeof(mwl_channels_24));
	memcpy(priv->channels_24, mwl_channels_24, sizeof(mwl_channels_24));

	BUILD_BUG_ON(sizeof(priv->rates_24) != sizeof(mwl_rates_24));
	memcpy(priv->rates_24, mwl_rates_24, sizeof(mwl_rates_24));

	priv->band_24.band = NL80211_BAND_2GHZ;
	priv->band_24.channels = priv->channels_24;
	priv->band_24.n_channels = ARRAY_SIZE(mwl_channels_24);
	priv->band_24.bitrates = priv->rates_24;
	priv->band_24.n_bitrates = ARRAY_SIZE(mwl_rates_24);

	hw->wiphy->bands[NL80211_BAND_2GHZ] = &priv->band_24;

	/* set up band information for 5G */
	BUILD_BUG_ON(sizeof(priv->channels_50) != sizeof(mwl_channels_50));
	memcpy(priv->channels_50, mwl_channels_50, sizeof(mwl_channels_50));

	BUILD_BUG_ON(sizeof(priv->rates_50) != sizeof(mwl_rates_50));
	memcpy(priv->rates_50, mwl_rates_50, sizeof(mwl_rates_50));

	priv->band_50.band = NL80211_BAND_5GHZ;
	priv->band_50.channels = priv->channels_50;
	priv->band_50.n_channels = ARRAY_SIZE(mwl_channels_50);
	priv->band_50.bitrates = priv->rates_50;
	priv->band_50.n_bitrates = ARRAY_SIZE(mwl_rates_50);

	hw->wiphy->bands[NL80211_BAND_5GHZ] = &priv->band_50;

	mwl_update_stream_caps(priv);
}

static bool mwl_band_usable(const struct ieee80211_supported_band *sband)
{
	int i;

	for (i = 0; i < sband->n_channels; i++)
		if (!(sband->channels[i].flags & IEEE80211_CHAN_DISABLED))
			return true;

	return false;
}

/* ieee80211-freq-limit only disables the channels outside it. Drop a band
 * left without any, so that it isn't advertised to user space.
 */
static void mwl_apply_freq_limits(struct mwl_priv *priv)
{
	struct wiphy *wiphy = priv->hw->wiphy;

	wiphy_read_of_freq_limits(wiphy);

	if (priv->disable_2g || !mwl_band_usable(&priv->band_24)) {
		wiphy->bands[NL80211_BAND_2GHZ] = NULL;
		priv->disable_2g = true;
	}
	if (priv->disable_5g || !mwl_band_usable(&priv->band_50)) {
		wiphy->bands[NL80211_BAND_5GHZ] = NULL;
		priv->disable_5g = true;
	}
}

static void mwl_heartbeat_handle(struct work_struct *work)
{
	struct mwl_priv *priv =
		container_of(work, struct mwl_priv, heartbeat_handle);
	u32 val = 0;

	mwl_fwcmd_get_addr_value(priv->hw, 0, 1, &val, 0);
	priv->heartbeating = false;
}

static void mwl_watchdog_ba_events(struct work_struct *work)
{
	int rc;
	u8 bitmap = 0;
	unsigned int stream_index;
	struct mwl_ampdu_stream *streams;
	struct mwl_priv *priv =
		container_of(work, struct mwl_priv, watchdog_ba_handle);

	rc = mwl_fwcmd_get_watchdog_bitmap(priv->hw, &bitmap);

	if (rc)
		return;

	guard(spinlock_bh)(&priv->stream_lock);

	/* the bitmap is the hw queue number.  Map it to the ampdu queue. */
	if (bitmap != INVALID_WATCHDOG) {
		if (bitmap == priv->ampdu_num)
			stream_index = 0;
		else if (bitmap > priv->ampdu_num)
			stream_index = bitmap - priv->ampdu_num;
		else
			stream_index = bitmap + 3; /** queue 0 is stream 3*/

		if (bitmap != 0xFF) {
			if (stream_index >= priv->ampdu_num) {
				wiphy_warn(priv->hw->wiphy,
					   "BA watchdog: bad queue %u\n", bitmap);
				return;
			}

			/* Check if the stream is in use before disabling it */
			streams = &priv->ampdu[stream_index];

			if (streams->state == AMPDU_STREAM_ACTIVE)
				ieee80211_stop_tx_ba_session(streams->sta,
							     streams->tid);
		} else {
			for (stream_index = 0;
			     stream_index < priv->ampdu_num;
			     stream_index++) {
				streams = &priv->ampdu[stream_index];

				if (streams->state != AMPDU_STREAM_ACTIVE)
					continue;

				ieee80211_stop_tx_ba_session(streams->sta,
							     streams->tid);
			}
		}
	}
}

static void mwl_account_handle(struct work_struct *work)
{
	struct mwl_priv *priv =
		container_of(work, struct mwl_priv, account_handle);

	mwl_hif_process_account(priv->hw);
}

static void mwl_wds_check_handle(struct work_struct *work)
{
	struct mwl_priv *priv =
		container_of(work, struct mwl_priv, wds_check_handle);
	struct mwl_sta *sta_info;
	struct ieee80211_sta *sta;
	bool wds_sta = false;
	u8 addr[ETH_ALEN];
	u8 macid = 0;

	/* The station can be removed as soon as sta_lock is dropped, so
	 * take what the firmware command needs while holding it.
	 */
	scoped_guard(spinlock_bh, &priv->sta_lock) {
		list_for_each_entry(sta_info, &priv->sta_list, list) {
			if (sta_info->wds)
				continue;
			sta = mwl_sta_to_ieee80211(sta_info);
			if (ether_addr_equal(sta->addr, priv->wds_check_sta)) {
				ether_addr_copy(addr, sta->addr);
				macid = sta_info->mwl_vif->macid;
				wds_sta = true;
				break;
			}
		}
	}

	/* Mark the station only once the firmware has taken it, so that a
	 * later 4-address frame retries a failed command.
	 */
	if (wds_sta && mwl_fwcmd_set_new_stn_wds_sc4(priv->hw, macid, addr)) {
		wiphy_warn_ratelimited(priv->hw->wiphy,
				       "failed to set %pM as WDS station\n",
				       addr);
	} else if (wds_sta) {
		scoped_guard(spinlock_bh, &priv->sta_lock) {
			list_for_each_entry(sta_info, &priv->sta_list, list) {
				sta = mwl_sta_to_ieee80211(sta_info);
				if (ether_addr_equal(sta->addr, addr)) {
					WRITE_ONCE(sta_info->wds, true);
					break;
				}
			}
		}
	}

	WRITE_ONCE(priv->wds_check, false);
}

static void mwl_chnl_switch_event(struct work_struct *work)
{
	struct mwl_priv *priv =
		container_of(work, struct mwl_priv, chnl_switch_handle);
	struct mwl_vif *mwl_vif;
	struct ieee80211_vif *vif;

	if (!priv->csa_active) {
		wiphy_err(priv->hw->wiphy,
			  "csa is not active (got channel switch event)\n");
		return;
	}

	scoped_guard(spinlock_bh, &priv->vif_lock) {
		list_for_each_entry(mwl_vif, &priv->vif_list, list) {
			vif = mwl_vif_to_ieee80211(mwl_vif);

			if (vif->bss_conf.csa_active) {
				/* The beacon is only given to the firmware once,
				 * and its HT/VHT operation elements still describe
				 * the old channel. Take the one mac80211 sets after
				 * the switch.
				 */
				mwl_vif->set_beacon = false;
				ieee80211_csa_finish(vif, 0);
			}
		}
	}

	wiphy_info(priv->hw->wiphy, "channel switch is done\n");

	priv->csa_active = false;
}

static irqreturn_t mwl_isr(int irq, void *dev_id)
{
	struct ieee80211_hw *hw = dev_id;

	return mwl_hif_irq_handler(hw);
}

static void timer_routine(struct timer_list *t)
{
	struct mwl_priv *priv = timer_container_of(priv, t, period_timer);
	struct ieee80211_hw *hw = priv->hw;

	if (priv->heartbeat) {
		if ((jiffies - priv->pre_jiffies) >=
		    msecs_to_jiffies(priv->heartbeat * 1000)) {
			if (!priv->heartbeating) {
				priv->heartbeating = true;
				ieee80211_queue_work(hw,
						     &priv->heartbeat_handle);
			}
			priv->pre_jiffies = jiffies;
		}
	}

	mwl_hif_timer_routine(hw);

	mod_timer(&priv->period_timer, jiffies + priv->timer_period);
}

static int mwl_wl_init(struct mwl_priv *priv)
{
	struct ieee80211_hw *hw = priv->hw;
	int rc;
	u16 addr_num;
	struct mac_address *mac_addr;
	u8 last_nibble;
	bool count_up;

	hw->extra_tx_headroom = mwl_hif_get_tx_head_room(hw);
	hw->queues = SYSADPT_TX_WMM_QUEUES;

	/* Set rssi values to dBm */
	ieee80211_hw_set(hw, SIGNAL_DBM);
	ieee80211_hw_set(hw, HAS_RATE_CONTROL);

	ieee80211_hw_set(hw, SUPPORTS_PER_STA_GTK);
	/* The fast path builds the same headers; TKIP keys, which need
	 * the MIC from mac80211, keep using the slow path.
	 */
	ieee80211_hw_set(hw, SUPPORT_FAST_XMIT);
	/* TX only writes the 802.11 header mac80211 built and the headroom
	 * before it, and maps frames to the device read-only; the A-MSDUs
	 * of the 88W8864 and 88W8997 are built in a new skb.
	 */
	ieee80211_hw_set(hw, SUPPORTS_CLONED_SKBS);
	ieee80211_hw_set(hw, MFP_CAPABLE);
	/* A station associating to an 802.11h AP sends Power Capability
	 * and Supported Channels; the firmware already does 802.11h for
	 * the AP's beacons.
	 */
	ieee80211_hw_set(hw, SPECTRUM_MGMT);

	hw->wiphy->flags |= WIPHY_FLAG_IBSS_RSN;
	hw->wiphy->flags |= WIPHY_FLAG_HAS_CHANNEL_SWITCH;
	hw->wiphy->flags |= WIPHY_FLAG_SUPPORTS_TDLS;

	/* mac80211 monitors the signal itself, as beacons aren't filtered. */
	wiphy_ext_feature_set(hw->wiphy, NL80211_EXT_FEATURE_CQM_RSSI_LIST);

	if (priv->chip_type == MWL8964) {
		hw->wiphy->cipher_suites = cipher_suites_8964;
		hw->wiphy->n_cipher_suites = ARRAY_SIZE(cipher_suites_8964);
		/* It pulls frames through mac80211's scheduler and reports
		 * the airtime of every PPDU in its accounting records.
		 */
		wiphy_ext_feature_set(hw->wiphy,
				      NL80211_EXT_FEATURE_AIRTIME_FAIRNESS);
	} else {
		hw->wiphy->cipher_suites = cipher_suites;
		hw->wiphy->n_cipher_suites = ARRAY_SIZE(cipher_suites);
		/* The 88W8864 pulls frames too, and its driver computes the
		 * airtime.
		 */
		if (priv->chip_type == MWL8864)
			wiphy_ext_feature_set(hw->wiphy,
					      NL80211_EXT_FEATURE_AIRTIME_FAIRNESS);
	}

	hw->vif_data_size = sizeof(struct mwl_vif);
	hw->sta_data_size = sizeof(struct mwl_sta);

	/* Firmware MAC IDs 0..15 are for AP interfaces, the next for STA */
	priv->ap_macids_supported = GENMASK(SYSADPT_NUM_OF_AP - 1, 0);
	priv->sta_macids_supported =
		GENMASK(SYSADPT_NUM_OF_AP + SYSADPT_NUM_OF_CLIENT - 1,
			SYSADPT_NUM_OF_AP);
	priv->macids_used = 0;
	INIT_LIST_HEAD(&priv->vif_list);
	INIT_LIST_HEAD(&priv->sta_list);

	/* Set default radio state, preamble and wmm */
	priv->noise = -104;
	priv->radio_on = false;
	priv->radio_short_preamble = false;
	priv->wmm_enabled = false;
	priv->powinited = 0;
	priv->wds_check = false;
	priv->timer_period = msecs_to_jiffies(SYSADPT_TIMER_WAKEUP_TIME);
	if (priv->chip_type == MWL8997)
		priv->pwr_level = SYSADPT_TX_GRP_PWR_LEVEL_TOTAL;
	else
		priv->pwr_level = SYSADPT_TX_POWER_LEVEL_TOTAL;
	priv->csa_active = false;
	priv->dfs_chirp_count_min = 5;
	priv->dfs_chirp_time_interval = 1000;
	priv->dfs_pw_filter = 0;
	priv->dfs_min_num_radar = 5;
	priv->dfs_min_pri_count = 4;
	priv->bf_type = TXBF_MODE_AUTO;

	/* Handle watchdog ba events */
	INIT_WORK(&priv->heartbeat_handle, mwl_heartbeat_handle);
	INIT_WORK(&priv->watchdog_ba_handle, mwl_watchdog_ba_events);
	INIT_WORK(&priv->account_handle, mwl_account_handle);
	INIT_WORK(&priv->wds_check_handle, mwl_wds_check_handle);
	INIT_WORK(&priv->chnl_switch_handle, mwl_chnl_switch_event);

	mutex_init(&priv->fwcmd_mutex);
	spin_lock_init(&priv->vif_lock);
	spin_lock_init(&priv->sta_lock);
	spin_lock_init(&priv->stream_lock);
	spin_lock_init(&priv->stnid_lock);

	rc = mwl_hif_init(hw);
	if (rc)
		return rc;

	/* The cooling device sends firmware commands, so it can only be
	 * registered once the host interface is up.
	 */
	rc = mwl_thermal_register(priv);
	if (rc) {
		wiphy_err(hw->wiphy, "fail to register thermal framework\n");
		goto err_thermal_register;
	}

	/* The open-source firmware of the 88W8864 (jbsky/88w8864-open on
	 * GitHub) announces itself by its release number, and from
	 * MWL_OPEN_FW_MIN on it has everything the driver relies on.
	 * Marvell's is driven as it always was: it builds the beacons itself,
	 * and has no mesh.
	 */
	priv->open_fw = mwl_open_fw_at_least(priv, MWL_OPEN_FW_MIN);
	priv->open_fw_null = mwl_open_fw_at_least(priv, MWL_OPEN_FW_NULL);
	if (!priv->open_fw && mwl_open_fw_at_least(priv, 0)) {
		wiphy_err(hw->wiphy,
			  "open-source firmware 7.2.240.%u is too old, 7.2.240.%u or later is needed\n",
			  priv->hw_data.fw_release_num & ~MWL_OPEN_FW_MASK,
			  MWL_OPEN_FW_MIN);
		rc = -ENODEV;
		goto err_open_fw;
	}
	wiphy_info(hw->wiphy, "beacons built by %s, per-frame tx status %s\n",
		   priv->open_fw || mwl_host_beacon(priv) ?
		   "mac80211 (open firmware)" : "the firmware",
		   priv->open_fw || mwl_sc4_txs(priv) ?
		   "from the firmware" : "not available");

	/* With the open firmware, mac80211 builds the beacons (and so the
	 * TIM), tracks dozing stations and buffers their frames.  With
	 * Marvell's, the firmware keeps doing it.
	 */
	if (!priv->open_fw) {
		ieee80211_hw_set(hw, AP_LINK_PS);
		/* U-APSD needs end-of-service-period tx status we cannot report */
		hw->wiphy->flags |= WIPHY_FLAG_AP_UAPSD;
	} else {
		/* Our software beacons go through the tx path and get a tx
		 * status, which already shows them on monitor interfaces with
		 * their sequence number: keep ieee80211_beacon_get() from adding
		 * a second, unsequenced copy.
		 */
		ieee80211_hw_set(hw, BEACON_TX_STATUS);
	}


	/* An address from the device tree overrides the card's, as in
	 * mt76; a card without a valid one gets a random address.
	 */
	if (is_valid_ether_addr(priv->of_mac_addr))
		ether_addr_copy(priv->hw_data.mac_addr, priv->of_mac_addr);
	if (!is_valid_ether_addr(priv->hw_data.mac_addr)) {
		wiphy_warn(hw->wiphy, "invalid MAC address %pM, using a random one\n",
			   priv->hw_data.mac_addr);
		eth_random_addr(priv->hw_data.mac_addr);
	}
	SET_IEEE80211_PERM_ADDR(hw, priv->hw_data.mac_addr);

	if (priv->chip_type == MWL8964) {
		addr_num = SYSADPT_NUM_OF_AP + SYSADPT_NUM_OF_CLIENT;
		hw->wiphy->addresses = kzalloc_objs(*mac_addr, addr_num);
		if (!hw->wiphy->addresses) {
			rc = -ENOMEM;
			goto err_addresses;
		}
		hw->wiphy->n_addresses = addr_num;

		mac_addr = &hw->wiphy->addresses[0];
		ether_addr_copy(mac_addr->addr, priv->hw_data.mac_addr);
		last_nibble = mac_addr->addr[5] & 0x0F;
		/* Boards give the radios consecutive addresses, so have one
		 * count up and the other down from theirs. Decide by the
		 * address, not by the wiphy name, which changes when the
		 * module is reloaded.
		 */
		count_up = !(mac_addr->addr[5] & 1);
		for (addr_num = 0; addr_num < SYSADPT_NUM_OF_AP; addr_num++) {
			mac_addr = &hw->wiphy->addresses[addr_num + 1];
			ether_addr_copy(mac_addr->addr, priv->hw_data.mac_addr);
			if (count_up)
				last_nibble = (last_nibble + 1) & 0x0F;
			else
				last_nibble = (last_nibble - 1) & 0x0F;
			mac_addr->addr[5] =
				(mac_addr->addr[5] & 0xF0) | last_nibble;
			mac_addr->addr[0] |= 0x2;
		}
	}

	wiphy_info(hw->wiphy,
		   "firmware version: 0x%x\n", priv->hw_data.fw_release_num);

	if (priv->chip_type == MWL8997)
		mwl_fwcmd_get_txpwrlmt_cfg_data(hw);

	if (priv->chip_type == MWL8964)
		rc = mwl_fwcmd_get_fw_region_code_sc4(hw,
						      &priv->fw_region_code);
	else
		rc = mwl_fwcmd_get_fw_region_code(hw, &priv->fw_region_code);
	if (!rc) {
		priv->fw_device_pwrtbl = true;
		mwl_regd_init(priv);
		wiphy_info(hw->wiphy,
			   "firmware region code: %x\n", priv->fw_region_code);
	}

	if (priv->chip_type == MWL8997)
		mwl_fwcmd_dump_otp_data(hw);

	mwl_fwcmd_radio_disable(hw);
	mwl_fwcmd_rf_antenna(hw, WL_ANTENNATYPE_TX, priv->antenna_tx);
	mwl_fwcmd_rf_antenna(hw, WL_ANTENNATYPE_RX, priv->antenna_rx);

	hw->wiphy->interface_modes = 0;
	hw->wiphy->interface_modes |= BIT(NL80211_IFTYPE_AP);
	hw->wiphy->interface_modes |= BIT(NL80211_IFTYPE_STATION);
	if (priv->chip_type == MWL8997 || priv->chip_type == MWL8964 ||
	    priv->open_fw) {
#if defined(CPTCFG_MAC80211_MESH) || defined(CONFIG_MAC80211_MESH)
		hw->wiphy->interface_modes |= BIT(NL80211_IFTYPE_MESH_POINT);
#endif
		hw->wiphy->iface_combinations = &ap_if_comb;
	} else {
		hw->wiphy->iface_combinations = &ap_if_comb_no_mesh;
	}
	hw->wiphy->n_iface_combinations = 1;

	/* These are bitmaps of chains. antenna_tx already is one and
	 * antenna_rx is a count; 0 means all four for both.
	 */
	hw->wiphy->available_antennas_tx =
		priv->antenna_tx ? priv->antenna_tx : 0xf;
	hw->wiphy->available_antennas_rx =
		priv->antenna_rx ? GENMASK(priv->antenna_rx - 1, 0) : 0xf;

	mwl_set_caps(priv);

	priv->led_blink_enable = 1;
	priv->led_blink_rate = LED_BLINK_RATE_MID;
	mwl_fwcmd_led_ctrl(hw, priv->led_blink_enable, priv->led_blink_rate);

	mwl_apply_freq_limits(priv);

	/* Install the handler before mac80211 can call start(), which
	 * unmasks the device's interrupts: when the module loads after
	 * userspace is up, an interface can come up right away. The
	 * firmware download left them all masked.
	 */
	priv->irq = mwl_hif_get_irq_num(hw);
	rc = request_irq(priv->irq, mwl_isr, IRQF_SHARED,
			 mwl_hif_get_driver_name(hw), hw);
	if (rc) {
		priv->irq = -1;
		wiphy_err(hw->wiphy, "fail to register IRQ handler\n");
		goto err_register_irq;
	}

	rc = ieee80211_register_hw(hw);
	if (rc) {
		wiphy_err(hw->wiphy, "fail to register device\n");
		goto err_register_hw;
	}

	/* timer_routine() queues work on mac80211's workqueue, which
	 * ieee80211_register_hw() creates.
	 */
	timer_setup(&priv->period_timer, timer_routine, 0);
	mod_timer(&priv->period_timer, jiffies + priv->timer_period);

	priv->jiffies_ampdu = jiffies;
	return rc;

err_register_hw:
	free_irq(priv->irq, hw);
	priv->irq = -1;
err_register_irq:
	kfree(hw->wiphy->addresses);
	hw->wiphy->addresses = NULL;
	hw->wiphy->n_addresses = 0;
err_addresses:
err_open_fw:
	mwl_thermal_unregister(priv);
err_thermal_register:
	mwl_hif_deinit(hw);

	return rc;
}

static void mwl_wl_deinit(struct mwl_priv *priv)
{
	struct ieee80211_hw *hw = priv->hw;

	timer_shutdown_sync(&priv->period_timer);

	/* Unregistering stops the interfaces, which masks the device's
	 * interrupts; only then can the handler go.
	 */
	ieee80211_unregister_hw(hw);
	if (priv->irq != -1) {
		free_irq(priv->irq, hw);
		priv->irq = -1;
	}
	priv->rmmod = true;
	kfree(hw->wiphy->addresses);
	hw->wiphy->addresses = NULL;
	mwl_thermal_unregister(priv);
	cancel_work_sync(&priv->chnl_switch_handle);
	cancel_work_sync(&priv->account_handle);
	cancel_work_sync(&priv->wds_check_handle);
	cancel_work_sync(&priv->watchdog_ba_handle);
	cancel_work_sync(&priv->heartbeat_handle);
	mwl_hif_deinit(hw);
}

struct ieee80211_hw *mwl_alloc_hw(int bus_type,
				  int chip_type,
				  struct device *dev,
				  const struct mwl_hif_ops *ops,
				  size_t hif_data_len)
{
	struct mwl_ampdu_stream *ampdu;
	struct mwl_stnid *stnid;
	struct ieee80211_hw *hw;
	struct mwl_priv *priv;
	int stnid_num;
	int priv_size;

	ampdu = devm_kzalloc_objs(dev, *ampdu, ops->ampdu_num);
	if (!ampdu)
		return NULL;

	if (chip_type == MWL8964)
		stnid_num = SYSADPT_MAX_STA_SC4;
	else
		stnid_num = SYSADPT_MAX_STA;
	stnid = devm_kzalloc_objs(dev, *stnid, stnid_num);
	if (!stnid)
		return NULL;

	priv_size = struct_size(priv, hif_data, hif_data_len);

	hw = ieee80211_alloc_hw(priv_size, &mwl_mac80211_ops);
	if (!hw)
		return NULL;

	priv = hw->priv;
	priv->hw = hw;
	priv->dev = dev;
	priv->chip_type = chip_type;
	priv->fw_device_pwrtbl = false;
	priv->forbidden_setting = false;
	priv->regulatory_set = false;
	priv->use_short_slot = false;
	priv->use_short_preamble = false;
	priv->disable_2g = false;
	priv->disable_5g = false;
	priv->tx_amsdu = true;
	priv->hif.bus = bus_type;
	priv->hif.ops = ops;
	priv->hif.priv = priv->hif_data;
	priv->debug_ampdu = false;
	priv->rx_decrypt = false;
	priv->ampdu_num = ops->ampdu_num;
	priv->ampdu = ampdu;
	priv->stnid = stnid;
	priv->stnid_num = stnid_num;
	priv->available_stnid = 0;

	SET_IEEE80211_DEV(hw, dev);

	return hw;
}

void mwl_free_hw(struct mwl_priv *priv)
{
	fwnode_handle_put(priv->pwr_node);

	ieee80211_free_hw(priv->hw);
}

int mwl_init_hw(struct mwl_priv *priv, const char *fw_name)
{
	int tx_num = 4, rx_num = 4;
	int rc;

	/* mac-address, local-mac-address or an nvmem cell. Read it before
	 * the firmware download: an nvmem provider that isn't ready defers
	 * the probe, and the 88W8964 can't take its firmware a second time
	 * without a cold boot.
	 */
	rc = of_get_mac_address(priv->dev->of_node, priv->of_mac_addr);
	if (rc == -EPROBE_DEFER)
		return rc;

	rc = mwl_prepare_cmd_buf(priv);
	if (rc)
		return rc;

	rc = mwl_init_firmware(priv, fw_name);
	if (rc)
		return rc;

	/* firmware is loaded to H/W, it can be released now */
	release_firmware(priv->fw_ucode);

	mwl_process_fw_props(priv);

	rc = mwl_wl_init(priv);
	if (rc)
		return rc;

	wiphy_info(priv->hw->wiphy, "2G %s, 5G %s\n",
		   priv->disable_2g ? "disabled" : "enabled",
		   priv->disable_5g ? "disabled" : "enabled");

	if (priv->antenna_tx == ANTENNA_TX_2)
		tx_num = 2;
	else if (priv->antenna_tx == ANTENNA_TX_3)
		tx_num = 3;
	if (priv->antenna_rx == ANTENNA_RX_2)
		rx_num = 2;
	else if (priv->antenna_rx == ANTENNA_RX_3)
		rx_num = 3;
	wiphy_info(priv->hw->wiphy, "%d TX antennas, %d RX antennas\n",
		   tx_num, rx_num);

	mwl_debugfs_init(priv);

	return 0;
}

void mwl_deinit_hw(struct mwl_priv *priv)
{
	mwl_debugfs_remove(priv);
	mwl_wl_deinit(priv);
}

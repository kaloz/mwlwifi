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

/* Description:  This file defines core layer related functions. */

#ifndef _CORE_H_
#define _CORE_H_

#include <linux/bitfield.h>
#include <linux/interrupt.h>
#include <linux/firmware.h>
#include <linux/of.h>
#include <linux/workqueue.h>
#include <linux/hrtimer.h>
#include <net/mac80211.h>

#include "hif/hif.h"
#include "hif/hostcmd.h"

/* antenna control */
#define ANTENNA_TX_4_AUTO             0
#define ANTENNA_TX_1                  1
#define ANTENNA_TX_2                  3
#define ANTENNA_TX_3                  7
#define ANTENNA_RX_4_AUTO             0
#define ANTENNA_RX_1                  1
#define ANTENNA_RX_2                  2
#define ANTENNA_RX_3                  3
#define ANTENNA_RX_MAX                4

/* band related constants */
#define BAND_24_CHANNEL_NUM           14
#define BAND_24_RATE_NUM              13
#define BAND_50_CHANNEL_NUM           25
#define BAND_50_RATE_NUM              8

#define NUM_WEP_KEYS                  4
#define MWL_MAX_TID                   8
#define MWL_AMSDU_SIZE_4K             1
#define MWL_AMSDU_SIZE_8K             2
#define MWL_AMSDU_SIZE_11K            3

/* power init */
#define MWL_POWER_INIT_1              1
#define MWL_POWER_INIT_2              2

/* tx rate information constants */
#define TX_RATE_FORMAT_LEGACY         0
#define TX_RATE_FORMAT_11N            1
#define TX_RATE_FORMAT_11AC           2

#define TX_RATE_BANDWIDTH_20          0
#define TX_RATE_BANDWIDTH_40          1
#define TX_RATE_BANDWIDTH_80          2
#define TX_RATE_BANDWIDTH_160         3

#define TX_RATE_INFO_STD_GI           0
#define TX_RATE_INFO_SHORT_GI         1

/* tx rate information */
/* 0: legacy format 1: 11n format 2: 11ac format */
#define MWL_TX_RATE_FORMAT_MASK       GENMASK(1, 0)
#define MWL_TX_RATE_STBC_MASK         BIT(2)
/* 0: 20 MHz 1: 40 MHz 2: 80 MHz 3: 160 MHz      */
#define MWL_TX_RATE_BANDWIDTH_MASK    GENMASK(5, 4)
/* 0: normal 1: short                            */
#define MWL_TX_RATE_SHORTGI_MASK      BIT(6)
#define MWL_TX_RATE_RATEIDMCS_MASK    GENMASK(14, 8)
/* 0: long   1: short                            */
#define MWL_TX_RATE_PREAMBLE_MASK     BIT(15)
#define MWL_TX_RATE_POWERID_MASK      GENMASK(21, 16)
#define MWL_TX_RATE_ADVCODING_MASK    BIT(22)
/* 0: beam forming off 1: beam forming on        */
#define MWL_TX_RATE_BF_MASK           BIT(23)
#define MWL_TX_RATE_ANTSELECT_MASK    GENMASK(31, 24)

#define ACNT_BA_SIZE                  1000

/* Q stats */
#define QS_MAX_DATA_RATES_G           14
#define QS_NUM_SUPPORTED_11N_BW       2
#define QS_NUM_SUPPORTED_GI           2
#define QS_NUM_SUPPORTED_MCS          24
#define QS_NUM_SUPPORTED_11AC_NSS     3
#define QS_NUM_SUPPORTED_11AC_BW      4
#define QS_NUM_SUPPORTED_11AC_MCS     10
#define TX_RATE_HISTO_CUSTOM_CNT      1
#define TX_RATE_HISTO_PER_CNT         5
#define MAX_DATA_RATES_G              14
#define MAX_SUPPORTED_MCS             24
#define MAX_SUPPORTED_11AC_RATES      20
/* MAX_DATA_RATES_G + MAX_SUPPORTED_MCS + MAX_SUPPORTED_11AC_RATES */
#define MAX_SUPPORTED_RATES           58
#define SU_MIMO                       0
#define MU_MIMO                       1
#define SU_MU_TYPE_CNT                2 /* traffic type, SU and MU */

/* BF operation mode */
#define TXBF_MODE_OFF                 0x05
#define TXBF_MODE_AUTO                0x06
#define TXBF_MODE_BFMER_AUTO          0x07

extern const u8 TX_HISTO_PER_THRES[TX_RATE_HISTO_PER_CNT - 1];

enum {
	MWL8864 = 0,
	MWL8964,
	MWLUNKNOWN,
};

enum mwl_bus {
	MWL_BUS_PCIE,
	MWL_BUS_SDIO,
};

enum {
	AP_MODE_11AC = 0x10,         /* generic 11ac indication mode */
	AP_MODE_2_4GHZ_11AC_MIXED = 0x17,
};

enum {
	AMPDU_NO_STREAM = 0,
	AMPDU_STREAM_NEW,
	AMPDU_STREAM_IN_PROGRESS,
	AMPDU_STREAM_ACTIVE,
};

enum {
	LED_BLINK_RATE_LOW = 0x1,
	LED_BLINK_RATE_MID,
	LED_BLINK_RATE_HIGH,
};

struct mwl_chip_info {
	const char *part_name;
	const char *fw_image;
	int antenna_tx;
	int antenna_rx;
};

struct mwl_device_pwr_tbl {
	u8 channel;
	u8 tx_pwr[SYSADPT_TX_PWR_LEVEL_TOTAL_SC4];
	u8 dfs_capable;
	u8 ax_ant;
	u8 cdd;
};

struct mwl_tx_pwr_tbl {
	u8 channel;
	u8 setcap;
	u16 txantenna2;
	u16 tx_power[SYSADPT_TX_POWER_LEVEL_TOTAL];
	bool cdd;
};

/* release number reported by the open-source 88W8864 firmware (7.2.240.x) */
#define MWL_OPEN_FW_RELEASE	0x0702f000
#define MWL_OPEN_FW_MASK	0xfffff000
/* First open firmware release with everything the driver relies on: the
 * per-frame TX status report (7.2.240.2), 802.11s mesh with 4-address data
 * (.5), the RX decryption flag in the descriptor (.8), a key slot per mesh
 * peer group key (.10), the CCMP header of decrypted frames for the replay
 * check by mac80211 (.12) and the station rate block update 0x11F0 for iw
 * set bitrates (.14).  The client power save and the beacons go to mac80211.
 */
#define MWL_OPEN_FW_MIN		14
#define MWL_OPEN_FW_NULL	40	/* null frames of the host are sent */

struct mwl_hw_data {
	u32 fw_release_num;          /* MajNbr:MinNbr:SubMin:PatchLevel */
	u8 hw_version;               /* plain number indicating version */
	unsigned char mac_addr[ETH_ALEN]; /* well known -> AA:BB:CC:DD:EE:FF */
};

/* The open-source 88W8964 firmware announces itself as 9.3.240.x. From patch
 * level 1 on, a station can be added as a mesh peer, with its own group keys.
 */
#define MWL_SC4_OPEN_FW_RELEASE		0x0903f000
#define MWL_SC4_OPEN_FW_MASK		0xfffff000
#define MWL_SC4_OPEN_FW_MESH		1
/* From patch level 2 on, it sends the beacon that mac80211 built as is, with
 * its own TIM, since it buffers the frames of dozing stations itself.
 */
#define MWL_SC4_OPEN_FW_BEACON		2
/* It reports the fate of each frame, raises an interrupt for it, and sends
 * null frames.
 */
#define MWL_SC4_OPEN_FW_TXS		4
/* It ends an A-MPDU at about 100 full frames. */
#define MWL_SC4_OPEN_FW_AMPDU		5

/* That firmware only has group key blocks for the first station IDs. */
#define MWL_SC4_MESH_MAX_STNID		18

struct mwl_ampdu_stream {
	struct ieee80211_sta *sta;
	u8 tid;
	u8 state;
	int idx;
	int desc_num;
	unsigned long jiffies;
	unsigned long start_time;
};

struct mwl_stnid {
	int macid;                  /* keep macid for related stnid */
	u16 aid;                    /* keep aid for related stnid   */
};

/* host command counts, one entry per code sent (debugfs hostcmd_stats) */
#define MWL_HC_STATS_MAX	96

struct mwl_hc_stat {
	u16 code;
	u16 last_err;		/* last nonzero result */
	u32 sent;
	u32 ok;			/* completed with result 0 */
	u32 err;		/* completed with a nonzero result */
	u32 timeout;
	u32 busy;		/* not sent: a command was running */
};

struct mwl_priv {
	struct ieee80211_hw *hw;
	struct device *dev;
	const struct firmware *fw_ucode;
	bool fw_device_pwrtbl;
	bool forbidden_setting;
	bool regulatory_set;
	u32 fw_region_code;
	char fw_alpha2[2];
	u8 number_of_channels;
	struct mwl_device_pwr_tbl device_pwr_tbl[SYSADPT_MAX_NUM_CHANNELS];
	int chip_type;

	bool use_short_slot;
	bool use_short_preamble;
	int mgmt_rate; /* SET_FIXED_RATE management/multicast rate */

	struct {
		enum mwl_bus bus;
		const struct mwl_hif_ops *ops;
		void *priv;
	} hif;

	struct fwnode_handle *pwr_node;
	bool disable_2g;
	bool disable_5g;
	int antenna_tx;
	int antenna_rx;
	bool tx_amsdu;
	bool dump_hostcmd;

	struct mwl_tx_pwr_tbl tx_pwr_tbl[SYSADPT_MAX_NUM_CHANNELS];
	bool cdd;
	u16 txantenna2;
	u8 powinited;
	u16 max_tx_pow[SYSADPT_TX_POWER_LEVEL_TOTAL]; /* max tx power (dBm) */
	u16 target_powers[SYSADPT_TX_POWER_LEVEL_TOTAL]; /* target powers   */

	struct mutex fwcmd_mutex;	/* for firmware command         */
	void *pcmd_buf;			/* pointer to CmdBuf (virtual)  */
	dma_addr_t pphys_cmd_buf;	/* pointer to CmdBuf (physical) */
	bool in_send_cmd;
	/* firmware commands in a row that got no response */
	unsigned int cmd_timeouts;
	struct mwl_hc_stat hc_stats[MWL_HC_STATS_MAX];
	bool rmmod;
	int heartbeat;
	unsigned long jiffies_ampdu;
	u32 pre_jiffies;
	bool heartbeating;
	struct work_struct heartbeat_handle;
	/* DELBA of receive sessions, sent once the wiphy lock is free */
	struct wiphy_work delba_work;
	struct sk_buff_head delba_queue;

	int irq;
	struct mwl_hw_data hw_data;  /* Adapter HW specific info     */
	u8 of_mac_addr[ETH_ALEN];    /* From the device tree, if any */
	/* GET_HW_SPEC result from probe. The 88W8964 firmware stops
	 * beaconing if the command is sent again while it is running.
	 */
	struct hostcmd_get_hw_spec hw_spec;

	struct timer_list period_timer;
	unsigned long timer_period;	/* jiffies */

	/* keep survey information */
	bool sw_scanning;
	/* One entry per channel visited, kept across scans. */
	int survey_num;
	struct mwl_survey_info survey_info[SYSADPT_MAX_NUM_CHANNELS];
	/* Channel the survey counters are counting for. */
	struct ieee80211_channel *survey_chan;

	s8 noise;                    /* Most recently reported noise in dBm */

	struct ieee80211_supported_band band_24;
	struct ieee80211_channel channels_24[BAND_24_CHANNEL_NUM];
	struct ieee80211_rate rates_24[BAND_24_RATE_NUM];
	struct ieee80211_supported_band band_50;
	struct ieee80211_channel channels_50[BAND_50_CHANNEL_NUM];
	struct ieee80211_rate rates_50[BAND_50_RATE_NUM];

	u32 ap_macids_supported;
	u32 sta_macids_supported;
	u32 macids_used;
	u32 running_bsses;           /* bitmap of running BSSes             */

	struct {
		spinlock_t vif_lock;         /* for private interface info  */
		struct list_head vif_list;   /* List of interfaces.         */
	} ____cacheline_aligned_in_smp;

	/* Hardware TSF tracking for TBTT-aligned software beacons. */
	struct delayed_work tsf_work;
	s64 tsf_off_us;              /* hw TSF - ktime (us)                 */
	s64 tsf_cand_us;             /* pending offset after a large step   */
	u64 tsf_rtt_avg_ns;          /* usual TSF read round trip (EWMA)    */
	bool tsf_valid;
	bool open_fw;                /* 88W8864 on the open firmware (MWL_OPEN_FW_MIN+) */
	bool open_fw_null;           /* it also sends null frames (MWL_OPEN_FW_NULL+) */
	u32 txs_ack, txs_noack, txs_timeout, txs_report;

	struct {
		spinlock_t sta_lock;         /* for private sta info        */
		struct list_head sta_list;   /* List of stations            */
	} ____cacheline_aligned_in_smp;

	/* ampdu stream information */
	/* for ampdu stream */
	int ampdu_num;
	struct {
		spinlock_t stream_lock;      /* for BA stream               */
		struct mwl_ampdu_stream *ampdu;
	} ____cacheline_aligned_in_smp;
	struct work_struct watchdog_ba_handle;

	/* station id */
	int stnid_num;
	struct {
		spinlock_t stnid_lock;      /* for station id              */
		struct mwl_stnid *stnid;
		u16 available_stnid;
	} ____cacheline_aligned_in_smp;

	bool radio_on;
	bool radio_short_preamble;
	bool wmm_enabled;
	struct ieee80211_tx_queue_params wmm_params[SYSADPT_TX_WMM_QUEUES];

	struct work_struct account_handle;

	bool wds_check;
	struct work_struct wds_check_handle;
	u8 wds_check_sta[ETH_ALEN];

	bool csa_active;
	struct work_struct chnl_switch_handle;
	enum nl80211_dfs_regions dfs_region;
	u16 dfs_chirp_count_min;
	u16 dfs_chirp_time_interval;
	u16 dfs_pw_filter;
	u16 dfs_min_num_radar;
	u16 dfs_min_pri_count;

	u8 bf_type;

	struct thermal_cooling_device *cdev;
	struct device *hwmon_dev;
	u32 throttle_state;
	u32 quiet_period;
	int temperature;

	u8 led_blink_enable;
	u8 led_blink_rate;

	struct dentry *debugfs_phy;
	int ra_aid;
	int ba_aid;
	int fixed_rate;
	u32 ra_tx_attempt[2][6];

	bool debug_ampdu;
	bool rx_decrypt;

	/* The HIF private data is tail-allocated right after mwl_priv in the
	 * same ieee80211_alloc_hw() block. This marker lets HIF callbacks
	 * recover mwl_priv from their private pointer with container_of().
	 */
	u8 hif_data[] ____cacheline_aligned_in_smp;
};

#define MWL_CMD_BUF_SIZE 0x4000

struct beacon_info {
	bool valid;
	/* of the elements the BSS has to be set up again for */
	u32 crc;
	u16 cap_info;
	u8 power_constraint;
	u8 b_rate_set[SYSADPT_MAX_DATA_RATES_G];
	u8 op_rate_set[SYSADPT_MAX_DATA_RATES_G];
	u8 ie_list_ht[148];
	u8 ie_list_vht[24];
	u8 *ie_wmm_ptr;
	u8 *ie_wsc_ptr;
	u8 *ie_wpa_ptr;
	u8 *ie_rsn48_ptr;
	u8 *ie_mde_ptr;
	u8 *ie_rsnx_ptr;
	u8 *ie_ht_ptr;
	u8 *ie_vht_ptr;
	void *ie_country_ptr;
	u8 *ie_meshid_ptr;
	u8 *ie_meshcfg_ptr;
	u8 *ie_meshchsw_ptr;

	/* An element with its header can be 257 bytes long. */
	u16 ie_wmm_len;
	u16 ie_wsc_len;
	u16 ie_wpa_len;
	u16 ie_rsn48_len;
	u16 ie_mde_len;
	u16 ie_rsnx_len;
	u16 ie_ht_len;
	u16 ie_vht_len;
	u16 ie_meshid_len;
	u16 ie_meshcfg_len;
	u16 ie_meshchsw_len;
	/* Elements not handled above, passed through to the firmware */
	u8 ie_list_other[MWL_IE_LIST_PROPRIETARY_LEN];
	u8 ie_other_len;
	bool ie_other_dropped;
};

struct mwl_vif {
	struct list_head list;
	enum nl80211_iftype type;
	int macid;       /* Firmware macid for this vif.  */
	u16 seqno;       /* Non AMPDU sequence number assigned by driver.  */
	struct {         /* Saved WEP keys */
		u8 enabled;
		u8 key[sizeof(struct ieee80211_key_conf) + WLAN_KEY_LEN_WEP104];
	} wep_key_conf[NUM_WEP_KEYS];
	u8 bssid[ETH_ALEN];          /* BSSID */
	u8 sta_mac[ETH_ALEN];        /* Station mac address */
	/* A flag to indicate is HW crypto is enabled for this bssid */
	bool is_hw_crypto_enabled;
	/* 88W8964: type of encryption that the slot of this BSS got */
	u8 group_encr_type;
	/* 88W8964 mesh interface that was given a key */
	bool mesh_secured;
	/* The group key the firmware uses if group_encr_type isn't used, NULL if
	 * none. Not for WEP.
	 */
	struct ieee80211_key_conf *group_key;
	/* Indicate if this is station mode */
	struct beacon_info beacon_info;
	u8 *beacon_data;             /* copy of the template beacon_info points into */
	bool set_beacon;
	/* WSC element last given to the firmware, see
	 * mwl_fwcmd_update_beacon()
	 */
	u8 wsc_ie[WSC_IE_MAX_LENGTH];
	u8 wsc_ie_len;
	/* beacon_info.crc of the beacon the firmware has */
	u32 beacon_crc;
	u8 broadcast_ssid;
	/* Software (driver-side) beacon TX - see mwl_beacon_timer(). */
	struct ieee80211_hw *hw;
	struct hrtimer beacon_timer;
	bool beacon_enabled;
	u16 beacon_seqno;            /* beacons only, owned by the timer */
	struct sk_buff_head bcq;     /* group data held until the DTIM beacon */
	spinlock_t seqno_lock;       /* protects seqno */
	/* iw set bitrates: mask ANDed into every peer's rate block */
	bool rate_mask_set;
	struct cfg80211_bitrate_mask rate_mask;
};

/* AP group-addressed data: with software beacons the driver holds it until
 * the DTIM beacon (mwl_bcq_hold()) and sends it typed as management
 */
static inline bool mwl_tx_is_ap_group_data(struct ieee80211_tx_info *info,
					   struct ieee80211_hdr *hdr)
{
	return info->control.vif &&
	       info->control.vif->type == NL80211_IFTYPE_AP &&
	       ieee80211_is_data(hdr->frame_control) &&
	       is_multicast_ether_addr(hdr->addr1);
}

struct mwl_tx_info {
	unsigned long start_time;
	u32 pkts;
};

struct mwl_amsdu_frag {
	struct sk_buff *skb;
	u8 pad;
	u8 num;
};

struct mwl_amsdu_ctrl {
	struct mwl_amsdu_frag frag[SYSADPT_TX_WMM_QUEUES];
	u8 cap;
	int amsdu_allow_size;
};

struct mwl_tx_ba_stats {
	u8 ba_hole;     /* Total pkt not acked in a BA bitmap */
	u8 ba_expected; /* Total Tx pkt expected to be acked  */
	u8 no_ba;       /* No BA is received                  */
	u8 pad;         /* Unused                             */
};

struct mwl_tx_ba_hist {
	u16 index;      /* Current buffer index               */
	u8 type;        /* 0:SU, 1: MU                        */
	bool enable;
	struct mwl_tx_ba_stats *ba_stats;
};

struct mwl_tx_hist_data {
	u32 rateinfo;
	u32 cnt;
	/* store according to TX_HISTO_PER_THRES threshold    */
	u32 per[TX_RATE_HISTO_PER_CNT];
};

struct mwl_tx_hist {
	struct mwl_tx_hist_data su_rate[MAX_SUPPORTED_RATES];
	struct mwl_tx_hist_data mu_rate
		[QS_NUM_SUPPORTED_11AC_NSS - 1][QS_NUM_SUPPORTED_11AC_BW]
		[QS_NUM_SUPPORTED_GI][QS_NUM_SUPPORTED_11AC_MCS];
	struct mwl_tx_hist_data custom_rate[TX_RATE_HISTO_CUSTOM_CNT];
	/* Current rate for 0:SU, 1:MU         */
	u32 cur_rate_info[SU_MU_TYPE_CNT];
	/* Total tx attempt cnt for 0:SU, 1:MU */
	u32 total_tx_cnt[SU_MU_TYPE_CNT];
};

struct mwl_sta {
	struct list_head list;
	struct mwl_vif *mwl_vif;
	u16 stnid;
	u16 sta_stnid;
	u16 grp_stnid;		/* mesh: station id reserved for the key slot of
				 * the peer's group key */
	bool wds;
	/* A 4-address station's AP: switch the firmware entry to WDS once
	 * the port is authorized, so that EAPOL goes out as 3-address
	 * frames like mac80211 sends it.
	 */
	bool wds_on_authorize;
	/* How the station was linked by set_sta_id(), so that removing it
	 * clears the same slot.
	 */
	bool link_sta_mode;
	/* Taken out of the firmware because the station moved to another BSS
	 * of this radio, while mac80211 still has it on this one.
	 */
	bool fw_removed;
	bool is_mesh_node;
	bool is_ampdu_allowed;
	struct mwl_tx_info tx_stats[MWL_MAX_TID];
	u32 check_ba_failed[MWL_MAX_TID];
	struct mwl_tx_ba_hist ba_hist;
	bool is_amsdu_allowed;
	bool is_key_set;
	u64 tx_pn; /* 88W8864: last packet number of the pairwise key */
	/* 88W8964: type of encryption that the slot of this station got */
	u8 encr_type;
	/* for amsdu aggregation */
	struct {
		spinlock_t amsdu_lock;   /* for amsdu */
		struct mwl_amsdu_ctrl amsdu_ctrl;
	} ____cacheline_aligned_in_smp;
	struct mwl_tx_hist tx_hist;
	u32 tx_rate_info;
	/* 88W8864, for the airtime */
	struct ieee80211_tx_rate tx_last_rate;
	u32 tx_frame_us;	/* that of a frame, on average */
	u16 rx_format;
	u16 rx_nss;
	u16 rx_bw;
	u16 rx_gi;
	u16 rx_rate_mcs;
	u8 rx_signal;
};

static inline struct mwl_vif *mwl_dev_get_vif(const struct ieee80211_vif *vif)
{
	return (struct mwl_vif *)&vif->drv_priv;
}

static inline struct mwl_sta *mwl_dev_get_sta(const struct ieee80211_sta *sta)
{
	return (struct mwl_sta *)&sta->drv_priv;
}

/* Inverses of the above: drv_priv is a u8[], so container_of()'s type check
 * needs the void * cast, kept here instead of at every caller.
 */
static inline struct ieee80211_vif *mwl_vif_to_ieee80211(struct mwl_vif *mwl_vif)
{
	return container_of((void *)mwl_vif, struct ieee80211_vif, drv_priv);
}

static inline struct ieee80211_sta *mwl_sta_to_ieee80211(struct mwl_sta *sta_info)
{
	return container_of((void *)sta_info, struct ieee80211_sta, drv_priv);
}

struct ieee80211_hw *mwl_alloc_hw(int bus_type,
				  int chip_type,
				  struct device *dev,
				  const struct mwl_hif_ops *ops,
				  size_t hif_data_len);

void mwl_free_hw(struct mwl_priv *priv);

void mwl_update_stream_caps(struct mwl_priv *priv);

int mwl_init_hw(struct mwl_priv *priv, const char *fw_name);

void mwl_deinit_hw(struct mwl_priv *priv);

void mwl_delba_work(struct wiphy *wiphy, struct wiphy_work *work);

/* Defined in mac80211.c. */
extern const struct ieee80211_ops mwl_mac80211_ops;

/* Whether the 88W8964 runs the open firmware, at this patch level or later. */
static inline bool mwl_sc4_open_fw(const struct mwl_priv *priv, u32 patch)
{
	u32 rel = priv->hw_data.fw_release_num;

	return priv->chip_type == MWL8964 &&
	       (rel & MWL_SC4_OPEN_FW_MASK) == MWL_SC4_OPEN_FW_RELEASE &&
	       (rel & ~MWL_SC4_OPEN_FW_MASK) >= patch;
}

/* Whether the firmware encrypts and decrypts the frames of a mesh. */
static inline bool mwl_mesh_hw_crypto(const struct mwl_priv *priv)
{
	return mwl_sc4_open_fw(priv, MWL_SC4_OPEN_FW_MESH);
}

/* Whether the firmware takes whole beacons from mac80211. */
static inline bool mwl_host_beacon(const struct mwl_priv *priv)
{
	return mwl_sc4_open_fw(priv, MWL_SC4_OPEN_FW_BEACON);
}

/* Whether the firmware reports the fate of each frame, with an interrupt. */
static inline bool mwl_sc4_txs(const struct mwl_priv *priv)
{
	return mwl_sc4_open_fw(priv, MWL_SC4_OPEN_FW_TXS);
}

/* Whether the firmware keeps its A-MPDUs short. */
static inline bool mwl_sc4_short_ampdu(const struct mwl_priv *priv)
{
	return mwl_sc4_open_fw(priv, MWL_SC4_OPEN_FW_AMPDU);
}

#endif /* _CORE_H_ */

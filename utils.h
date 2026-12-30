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

/* Description:  This file defines common utility functions. */

#ifndef _UTILS_H_
#define _UTILS_H_

#include <net/arp.h>
#include <net/ip.h>
#include <net/udp.h>
#include <net/icmp.h>
#include <linux/bitfield.h>
#include <linux/ieee80211.h>
#include <linux/unaligned.h>

/* DHCP message types */
#define DHCPDISCOVER    1
#define DHCPOFFER       2
#define DHCPREQUEST     3
#define DHCPDECLINE     4
#define DHCPACK         5
#define DHCPNAK         6
#define DHCPRELEASE     7
#define DHCPINFORM      8

static inline bool utils_is_crypted(struct ieee80211_hdr *wh)
{
	if (!ieee80211_has_protected(wh->frame_control))
		return false;

	if (ieee80211_is_auth(wh->frame_control))
		return false;

	return true;
}


/* TID of an unprotected ADDBA request for TIDs 0-7, or -1 for any other
 * frame. The fixed fields are read from the frame bytes (category, action
 * code, dialog token, capability) rather than through struct
 * ieee80211_mgmt, whose layout of them differs between the mac80211
 * versions the driver builds against.
 */
static inline int utils_addba_req_tid(const struct ieee80211_mgmt *mgmt)
{
	const u8 *act = &mgmt->u.action.category;
	int tid;

	/* The body of a protected frame starts with its CCMP header (or is
	 * encrypted). mac80211 queues ADDBA requests on the right AC anyway.
	 */
	if (!ieee80211_is_action(mgmt->frame_control) ||
	    ieee80211_has_protected(mgmt->frame_control) ||
	    act[0] != WLAN_CATEGORY_BACK || act[1] != WLAN_ACTION_ADDBA_REQ)
		return -1;

	tid = FIELD_GET(IEEE80211_ADDBA_PARAM_TID_MASK,
			get_unaligned_le16(act + 3));

	/* utils_tid_to_ac() has no AC for the TSPEC TIDs 8-15. */
	return tid < IEEE80211_FIRST_TSPEC_TSID ? tid : -1;
}

static inline int utils_tid_to_ac(u8 tid)
{
	switch (tid) {
	case 0:
	case 3:
		return IEEE80211_AC_BE;
	case 1:
	case 2:
		return IEEE80211_AC_BK;
	case 4:
	case 5:
		return IEEE80211_AC_VI;
	case 6:
	case 7:
		return IEEE80211_AC_VO;
	default:
		break;
	}

	return -1;
}

static inline int utils_assign_stnid(struct mwl_priv *priv, int macid, u16 aid)
{
	int stnid;
	int i;

	spin_lock_bh(&priv->stnid_lock);
	stnid = priv->available_stnid;
	if (stnid >= priv->stnid_num) {
		spin_unlock_bh(&priv->stnid_lock);
		return 0;
	}
	priv->stnid[stnid].macid = macid;
	priv->stnid[stnid].aid = aid;
	stnid++;
	for (i = stnid; i < priv->stnid_num; i++) {
		if (!priv->stnid[i].aid)
			break;
	}
	priv->available_stnid = i;
	spin_unlock_bh(&priv->stnid_lock);
	return stnid;
}

static inline void utils_free_stnid(struct mwl_priv *priv, u16 stnid)
{
	spin_lock_bh(&priv->stnid_lock);
	if (stnid && (stnid <= priv->stnid_num)) {
		stnid--;
		priv->stnid[stnid].macid = 0;
		priv->stnid[stnid].aid = 0;
		if (priv->available_stnid > stnid)
			priv->available_stnid = stnid;
	}
	spin_unlock_bh(&priv->stnid_lock);
}

int utils_get_phy_rate(u8 format, u8 bandwidth, u8 short_gi, u8 mcs_id);

u8 utils_get_rate_id(u8 rate);

u32 utils_get_init_tx_rate(struct mwl_priv *priv, struct ieee80211_conf *conf,
			   struct ieee80211_sta *sta);

/* The caller holds vif_lock (utils_find_vif_bss()) or sta_lock (the
 * others) for as long as it uses what they return: the interface or
 * station can be freed once it is dropped.
 */
struct mwl_vif *utils_find_vif_bss(struct mwl_priv *priv, u8 *bssid);

struct mwl_sta *utils_find_sta(struct mwl_priv *priv, u8 *addr);

struct mwl_sta *utils_find_sta_by_aid(struct mwl_priv *priv, u16 aid);

struct mwl_sta *utils_find_sta_by_id(struct mwl_priv *priv, u16 stnid);

void utils_dump_data_info(const char *prefix_str, const void *buf, size_t len);

bool utils_is_non_amsdu_packet(const void *packet, bool mac80211);

bool utils_is_arp(const void *packet, bool mac80211, u16 *arp_op);

bool utils_is_icmp_echo(const void *packet, bool mac80211, u8 *type);

bool utils_is_dhcp(const void *packet, bool mac80211, u8 *op, u8 *dhcp_client);

void utils_dump_arp(const void *packet, bool mac80211, size_t len);

void utils_dump_icmp_echo(const void *packet, bool mac80211, size_t len);

void utils_dump_dhcp(const void *packet, bool mac80211, size_t len);

#endif /* _UTILS_H_ */

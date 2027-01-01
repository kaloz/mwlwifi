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

/* Description:  This file implements receive related functions for new data
 * path.
 */

#include <linux/etherdevice.h>
#include <linux/skbuff.h>
#include <linux/unaligned.h>

#include "sysadpt.h"
#include "core.h"
#include "utils.h"
#include "hif/pcie/dev.h"
#include "hif/pcie/8964/rx_ndp.h"
#include "hif/pcie/8964/tx_ndp.h"

#define MAX_NUM_RX_RING_BYTES   (MAX_NUM_RX_DESC * \
				sizeof(struct pcie_rx_desc_ndp))
#define MAX_NUM_RX_RING_DONE_BYTES (MAX_NUM_RX_DESC * \
				sizeof(struct rx_ring_done))

static int pcie_rx_ring_alloc_ndp(struct mwl_priv *priv)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct pcie_desc_data_ndp *desc = &pcie_priv->desc_data_ndp;

	desc->prx_ring = dmam_alloc_coherent(priv->dev, MAX_NUM_RX_RING_BYTES,
					     &desc->pphys_rx_ring, GFP_KERNEL);
	desc->prx_ring_done = dmam_alloc_coherent(priv->dev,
						  MAX_NUM_RX_RING_DONE_BYTES,
						  &desc->pphys_rx_ring_done,
						  GFP_KERNEL);
	if (!desc->prx_ring || !desc->prx_ring_done) {
		wiphy_err(priv->hw->wiphy, "cannot alloc RX ring\n");
		return -ENOMEM;
	}

	BUILD_BUG_ON(SKB_HEAD_ALIGN(RX_HEADROOM_NDP + MAX_AGGR_SIZE) > PAGE_SIZE);

	pcie_priv->rx_page_pool =
		pcie_rx_create_page_pool(pcie_priv, MAX_NUM_RX_DESC,
					 RX_HEADROOM_NDP, MAX_AGGR_SIZE);
	if (IS_ERR(pcie_priv->rx_page_pool)) {
		int rc = PTR_ERR(pcie_priv->rx_page_pool);

		pcie_priv->rx_page_pool = NULL;
		wiphy_err(priv->hw->wiphy, "cannot create RX page pool\n");
		return rc;
	}
	return 0;
}

static int pcie_rx_ring_init_ndp(struct mwl_priv *priv)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct pcie_desc_data_ndp *desc = &pcie_priv->desc_data_ndp;
	struct page_pool *pool = pcie_priv->rx_page_pool;
	int i;
	struct page *page;

	if (desc->prx_ring) {
		desc->rx_buf_size = MAX_AGGR_SIZE;

		for (i = 0; i < MAX_NUM_RX_DESC; i++) {
			page = page_pool_dev_alloc_pages(pool);
			if (!page) {
				wiphy_err(priv->hw->wiphy,
					  "rxdesc %i: no page available\n",
					  i);
				return -ENOMEM;
			}

			desc->rx_vbuflist[i] = page;
			desc->prx_ring[i].user = cpu_to_le32(i);
			desc->prx_ring[i].data =
				cpu_to_le32(pcie_rx_page_dma(pool, page));
		}

		writel(1023, pcie_priv->iobase1 + MACREG_REG_RXDESCHEAD);
		return 0;
	}

	wiphy_err(priv->hw->wiphy, "no valid RX mem\n");
	return -ENOMEM;
}

static void pcie_rx_ring_cleanup_ndp(struct mwl_priv *priv)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct pcie_desc_data_ndp *desc = &pcie_priv->desc_data_ndp;
	int i;

	if (desc->prx_ring) {
		for (i = 0; i < MAX_NUM_RX_DESC; i++) {
			if (desc->rx_vbuflist[i]) {
				page_pool_put_full_page(pcie_priv->rx_page_pool,
							desc->rx_vbuflist[i],
							false);
				desc->rx_vbuflist[i] = NULL;
			}
		}
	}
}

static void pcie_rx_ring_free_ndp(struct mwl_priv *priv)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct pcie_desc_data_ndp *desc = &pcie_priv->desc_data_ndp;

	/* The ring memory is freed when the device detaches. */
	if (desc->prx_ring) {
		pcie_rx_ring_cleanup_ndp(priv);
		desc->prx_ring = NULL;
	}
	desc->prx_ring_done = NULL;

	page_pool_destroy(pcie_priv->rx_page_pool);
	pcie_priv->rx_page_pool = NULL;
}

static inline void pcie_rx_update_ndp_cnts(struct mwl_priv *priv, u32 ctrl)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;

	switch (ctrl) {
	case RXRING_CASE_DROP:
		pcie_priv->rx_cnts.drop_cnt++;
		break;
	case RXRING_CASE_FAST_BAD_AMSDU:
		pcie_priv->rx_cnts.fast_bad_amsdu_cnt++;
		break;
	case RXRING_CASE_FAST_DATA:
		pcie_priv->rx_cnts.fast_data_cnt++;
		break;
	case RXRING_CASE_SLOW_BAD_MIC:
		pcie_priv->rx_cnts.slow_bad_mic_cnt++;
		break;
	case RXRING_CASE_SLOW_BAD_PN:
		pcie_priv->rx_cnts.slow_bad_pn_cnt++;
		break;
	case RXRING_CASE_SLOW_BAD_STA:
		pcie_priv->rx_cnts.slow_bad_sta_cnt++;
		break;
	case RXRING_CASE_SLOW_MCAST:
		pcie_priv->rx_cnts.slow_mcast_cnt++;
		break;
	case RXRING_CASE_SLOW_MGMT:
		pcie_priv->rx_cnts.slow_mgmt_cnt++;
		break;
	case RXRING_CASE_SLOW_NOQUEUE:
		pcie_priv->rx_cnts.slow_noqueue_cnt++;
		break;
	case RXRING_CASE_SLOW_NORUN:
		pcie_priv->rx_cnts.slow_norun_cnt++;
		break;
	case RXRING_CASE_SLOW_PROMISC:
		pcie_priv->rx_cnts.slow_promisc_cnt++;
		break;
	}
}

static void pcie_rx_status_ndp(struct mwl_priv *priv,
			       struct mwl_sta *sta_info,
			       struct ieee80211_rx_status *status)
{
	memset(status, 0, sizeof(*status));
	pcie_rx_prepare_status(priv,
			       sta_info->rx_format,
			       sta_info->rx_nss,
			       sta_info->rx_bw,
			       sta_info->rx_gi,
			       sta_info->rx_rate_mcs,
			       status);
	status->signal = -sta_info->rx_signal;
	status->band = priv->hw->conf.chandef.chan->band;
	status->freq = ieee80211_channel_to_frequency(
		priv->hw->conf.chandef.chan->hw_value, status->band);
}

static inline void pcie_rx_process_fast_data(struct mwl_priv *priv,
					     struct sk_buff *skb,
					     u16 stnid)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct ieee80211_sta *sta;
	struct mwl_sta *sta_info;
	struct mwl_vif *mwl_vif;
	struct ieee80211_hdr hdr;
	u16 hdrlen;
	__le16 fc;
	struct ieee80211_rx_status *status;

	if (stnid == RXRING_CTRL_STA_FROMDS)
		stnid = 0;

	if (stnid > SYSADPT_MAX_STA_SC4)
		goto drop_packet;

	/* mac80211 frees the station right after removing it from the
	 * driver, which waits for this section to end.
	 */
	rcu_read_lock();
	sta = rcu_dereference(pcie_priv->sta_link[stnid]);
	if (!sta)
		goto drop_packet_unlock;

	sta_info = mwl_dev_get_sta(sta);
	mwl_vif = sta_info->mwl_vif;
	if (!mwl_vif)
		goto drop_packet_unlock;

	fc = cpu_to_le16(IEEE80211_FTYPE_DATA | IEEE80211_STYPE_DATA);

	memset(&hdr, 0, sizeof(hdr));
	switch (mwl_vif->type) {
	case NL80211_IFTYPE_AP:
		if (sta_info->wds) {
			fc |= (cpu_to_le16(IEEE80211_FCTL_TODS) |
				cpu_to_le16(IEEE80211_FCTL_FROMDS));
			/* RA TA DA SA */
			ether_addr_copy(hdr.addr1, mwl_vif->bssid);
			ether_addr_copy(hdr.addr2, sta->addr);
			ether_addr_copy(hdr.addr3, skb->data);
			ether_addr_copy(hdr.addr4, skb->data + ETH_ALEN);
			hdrlen = 30;
		} else {
			fc |= cpu_to_le16(IEEE80211_FCTL_TODS);
			/* BSSID SA DA */
			ether_addr_copy(hdr.addr1, mwl_vif->bssid);
			ether_addr_copy(hdr.addr2, skb->data + ETH_ALEN);
			ether_addr_copy(hdr.addr3, skb->data);
			hdrlen = 24;
		}
		break;
	case NL80211_IFTYPE_STATION:
		if (sta_info->wds) {
			fc |= (cpu_to_le16(IEEE80211_FCTL_TODS) |
				cpu_to_le16(IEEE80211_FCTL_FROMDS));
			/* RA TA DA SA */
			ether_addr_copy(hdr.addr1, mwl_vif->sta_mac);
			ether_addr_copy(hdr.addr2, mwl_vif->bssid);
			ether_addr_copy(hdr.addr3, skb->data);
			ether_addr_copy(hdr.addr4, skb->data + ETH_ALEN);
			hdrlen = 30;
		} else {
			fc |= cpu_to_le16(IEEE80211_FCTL_FROMDS);
			/* DA BSSID SA */
			ether_addr_copy(hdr.addr1, skb->data);
			ether_addr_copy(hdr.addr2, mwl_vif->bssid);
			ether_addr_copy(hdr.addr3, skb->data + ETH_ALEN);
			hdrlen = 24;
		}
		break;
	case NL80211_IFTYPE_MESH_POINT:
		/* The firmware leaves the mesh control field at the start
		 * of the payload, so only the header has to be rebuilt.
		 */
		if (is_multicast_ether_addr(skb->data)) {
			fc |= cpu_to_le16(IEEE80211_FCTL_FROMDS);
			/* DA TA SA */
			ether_addr_copy(hdr.addr1, skb->data);
			ether_addr_copy(hdr.addr2, sta->addr);
			ether_addr_copy(hdr.addr3, skb->data + ETH_ALEN);
			hdrlen = 24;
		} else {
			fc |= (cpu_to_le16(IEEE80211_FCTL_TODS) |
			       cpu_to_le16(IEEE80211_FCTL_FROMDS));
			/* RA TA DA SA */
			ether_addr_copy(hdr.addr1, mwl_vif->bssid);
			ether_addr_copy(hdr.addr2, sta->addr);
			ether_addr_copy(hdr.addr3, skb->data);
			ether_addr_copy(hdr.addr4, skb->data + ETH_ALEN);
			hdrlen = 30;
		}
		break;
	default:
		goto drop_packet_unlock;
	}

	/* Mesh data always has a QoS field, to flag the mesh control. */
	if (sta->wme || mwl_vif->type == NL80211_IFTYPE_MESH_POINT) {
		fc |= cpu_to_le16(IEEE80211_STYPE_QOS_DATA);
		hdrlen += 2;
	}

	status = IEEE80211_SKB_RXCB(skb);
	pcie_rx_status_ndp(priv, sta_info, status);
	if (mwl_vif->is_hw_crypto_enabled) {
		fc |= cpu_to_le16(IEEE80211_FCTL_PROTECTED);
		status->flag |= RX_FLAG_IV_STRIPPED |
				RX_FLAG_DECRYPTED |
				RX_FLAG_MMIC_STRIPPED;
	}

	hdr.frame_control = fc;
	hdr.duration_id = 0;

	skb_pull(skb, ETH_HLEN);

	if (ieee80211_is_data_qos(fc)) {
		__le16 *qos_control;
		__be16 ethertype;

		if (skb->len < sizeof(rfc1042_header) + sizeof(ethertype) ||
		    !ieee80211_get_8023_tunnel_proto(skb->data, &ethertype))
			ethertype = cpu_to_be16(ETH_P_802_2);

		qos_control = skb_push(skb, IEEE80211_QOS_CTL_LEN);
		memcpy(skb_push(skb, hdrlen - IEEE80211_QOS_CTL_LEN), &hdr, hdrlen - IEEE80211_QOS_CTL_LEN);
		if (ethertype == cpu_to_be16(ETH_P_PAE))
			*qos_control = cpu_to_le16(
				IEEE80211_QOS_CTL_ACK_POLICY_NOACK | 7);
		else
			*qos_control = cpu_to_le16(IEEE80211_QOS_CTL_ACK_POLICY_NOACK);
		if (mwl_vif->type == NL80211_IFTYPE_MESH_POINT)
			*qos_control |= cpu_to_le16(IEEE80211_QOS_CTL_MESH_CONTROL_PRESENT);
	} else
		memcpy(skb_push(skb, hdrlen), &hdr, hdrlen);
	rcu_read_unlock();

	status->flag |= RX_FLAG_DUP_VALIDATED;
	ieee80211_rx_napi(priv->hw, NULL, skb, &pcie_priv->napi);

	return;
drop_packet_unlock:
	rcu_read_unlock();
drop_packet:

	dev_kfree_skb_any(skb);
}

/* Cut a truncated A-MSDU after its last complete subframe. */
static bool pcie_rx_trim_amsdu(struct sk_buff *skb)
{
	struct ieee80211_hdr *wh = (void *)skb->data;
	unsigned int start, pos, len, end = 0;

	start = ieee80211_hdrlen(wh->frame_control);
	if (ieee80211_has_protected(wh->frame_control))
		start += IEEE80211_CCMP_HDR_LEN;

	for (pos = start; pos + ETH_HLEN <= skb->len;
	     pos = start + ALIGN(end - start, 4)) {
		len = ETH_HLEN +
		      get_unaligned_be16(skb->data + pos + 2 * ETH_ALEN);
		if (len > skb->len - pos)
			break;
		end = pos + len;
	}

	if (!end)
		return false;

	skb_trim(skb, end);

	return true;
}

static inline void pcie_rx_process_slow_data(struct mwl_priv *priv,
					     struct sk_buff *skb,
					     u32 ctrl_case, u8 signal,
					     __le16 qos, bool truncated)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct ieee80211_rx_status *status;
	struct ieee80211_hdr *wh;
	struct mwl_vif *mwl_vif = NULL;
	struct sk_buff *monitor_skb;
	struct pcie_dma_data *dma_data = (void *)skb->data;

	/* The DMA header has no QoS field, and with it the flag for the
	 * mesh control field: set it again for data from a mesh peer.
	 */
	if (ieee80211_is_data_qos(dma_data->wh.frame_control) &&
	    ieee80211_has_fromds(dma_data->wh.frame_control)) {
		struct mwl_sta *peer;

		scoped_guard(spinlock_bh, &priv->sta_lock) {
			peer = utils_find_sta(priv, dma_data->wh.addr2);
			if (peer && peer->is_mesh_node)
				qos |= cpu_to_le16(IEEE80211_QOS_CTL_MESH_CONTROL_PRESENT);
		}
	}

	if (unlikely(!pcie_rx_remove_dma_header(skb, qos))) {
		dev_kfree_skb_any(skb);
		return;
	}
	status = IEEE80211_SKB_RXCB(skb);
	memset(status, 0, sizeof(*status));
	wh = (void *)skb->data;
	if (truncated && ieee80211_is_data_qos(wh->frame_control) &&
	    (qos & cpu_to_le16(IEEE80211_QOS_CTL_A_MSDU_PRESENT))) {
		if (!pcie_rx_trim_amsdu(skb)) {
			dev_kfree_skb_any(skb);
			return;
		}
		status->flag |= RX_FLAG_MIC_STRIPPED;
	}
	status->signal = -signal;
	status->band = priv->hw->conf.chandef.chan->band;
	status->freq = ieee80211_channel_to_frequency(
		priv->hw->conf.chandef.chan->hw_value, status->band);

	/* A frame for none of our stations comes as it was on the air: were it
	 * marked as decrypted, a TKIP client would check the Michael code of the
	 * encrypted data, and report an attack.
	 */
	if (ctrl_case == RXRING_CASE_SLOW_BAD_MIC) {
		status->flag |= RX_FLAG_MMIC_ERROR;
	} else if (ctrl_case != RXRING_CASE_SLOW_PROMISC) {
		if (ieee80211_has_protected(wh->frame_control)) {
			bool hw_crypto = false;

			scoped_guard(spinlock_bh, &priv->vif_lock) {
				if (ieee80211_has_tods(wh->frame_control)) {
					mwl_vif = utils_find_vif_bss(priv,
								     wh->addr1);
					if (!mwl_vif &&
					    ieee80211_has_a4(wh->frame_control))
						mwl_vif = utils_find_vif_bss(priv,
									     wh->addr2);
				} else {
					mwl_vif = utils_find_vif_bss(priv,
								     wh->addr2);
				}
				if (mwl_vif)
					hw_crypto = mwl_vif->is_hw_crypto_enabled;
			}

			if (hw_crypto ||
			    is_multicast_ether_addr(wh->addr1) ||
			    (ieee80211_is_mgmt(wh->frame_control) &&
			    !is_multicast_ether_addr(wh->addr1))) {
				/* On the slow path the firmware decrypts
				 * data and management frames in place, but
				 * leaves the CCMP header and MIC for
				 * mac80211 to remove. Only the fast path
				 * strips them.
				 */
				if (!ieee80211_is_auth(wh->frame_control))
					status->flag |= RX_FLAG_DECRYPTED;
			}
		}

		/* 4-address mesh data doesn't come from a WDS station. */
		if (ieee80211_has_a4(wh->frame_control) && !qos && !READ_ONCE(priv->wds_check)) {
			/* Set the flag before queueing: the work clears it
			 * and may run before this function continues.
			 */
			WRITE_ONCE(priv->wds_check, true);
			ether_addr_copy(priv->wds_check_sta, wh->addr2);
			ieee80211_queue_work(priv->hw, &priv->wds_check_handle);
		}

		if (status->flag & RX_FLAG_DECRYPTED) {
			monitor_skb = skb_copy(skb, GFP_ATOMIC);
			if (monitor_skb) {
				IEEE80211_SKB_RXCB(monitor_skb)->flag |= RX_FLAG_ONLY_MONITOR;
				utils_clear_protected(monitor_skb);
				ieee80211_rx_napi(priv->hw, NULL, monitor_skb, &pcie_priv->napi);
			}
			status->flag |= RX_FLAG_SKIP_MONITOR;
		}
	}

	status->flag |= RX_FLAG_DUP_VALIDATED;
	ieee80211_rx_napi(priv->hw, NULL, skb, &pcie_priv->napi);
}

int pcie_rx_init_ndp(struct ieee80211_hw *hw)
{
	struct mwl_priv *priv = hw->priv;
	int rc;

	rc = pcie_rx_ring_alloc_ndp(priv);
	if (rc) {
		pcie_rx_ring_free_ndp(priv);
		return rc;
	}

	rc = pcie_rx_ring_init_ndp(priv);
	if (rc) {
		pcie_rx_ring_free_ndp(priv);
		return rc;
	}

	return 0;
}

void pcie_rx_deinit_ndp(struct ieee80211_hw *hw)
{
	struct mwl_priv *priv = hw->priv;

	pcie_rx_ring_cleanup_ndp(priv);
	pcie_rx_ring_free_ndp(priv);
}

int pcie_rx_poll_ndp(struct napi_struct *napi, int budget)
{
	struct pcie_priv *pcie_priv = container_of(napi, struct pcie_priv, napi);
	struct mwl_priv *priv = pcie_mwl_priv(pcie_priv);
	struct ieee80211_hw *hw = priv->hw;
	struct page_pool *pool = pcie_priv->rx_page_pool;
	struct pcie_desc_data_ndp *desc = &pcie_priv->desc_data_ndp;
	struct rx_ring_done *prx_ring_done;
	struct pcie_rx_desc_ndp *prx_desc;
	u32 rx_done_head;
	u32 rx_done_tail;
	u32 rx_desc_head;
	struct sk_buff *psk_buff;
	struct page *page, *new_page;
	u32 buf_idx;
	u32 rx_cnt;
	u32 ctrl, ctrl_case;
	bool bad_mic;
	u16 stnid;
	u32 pktlen;
	u32 recheck;
	bool pending = false;
	struct rx_info *rx_info;
	struct pcie_dma_data *dma_data;
	u8 signal;

	/* Mask the ring indices like the TX path does: they come from
	 * device registers and index host arrays.
	 */
	rx_done_head = readl(pcie_priv->iobase1 + MACREG_REG_RXDONEHEAD) &
		       (MAX_RX_RING_DONE_SIZE - 1);
	rx_done_tail = readl(pcie_priv->iobase1 + MACREG_REG_RXDONETAIL) &
		       (MAX_RX_RING_DONE_SIZE - 1);
	rx_desc_head = readl(pcie_priv->iobase1 + MACREG_REG_RXDESCHEAD) &
		       (MAX_RX_RING_SEND_SIZE - 1);
	rx_cnt = 0;

	while ((rx_done_tail != rx_done_head) &&
	       (rx_cnt < budget)) {
		prx_ring_done = &desc->prx_ring_done[rx_done_tail];
		/* The firmware may not have written the entry yet. Wait a
		 * little, but don't spin in NAPI context: leave the entry
		 * for the next poll.
		 */
		for (recheck = 0;
		     le32_to_cpu(READ_ONCE(prx_ring_done->user)) == 0xdeadbeef;
		     recheck++) {
			if (recheck == 100) {
				pending = true;
				goto done;
			}
			pcie_priv->recheck_rxringdone++;
			udelay(1);
		}
		/* Read the rest of the entry only after its user field. */
		dma_rmb();
		buf_idx = le32_to_cpu(prx_ring_done->user) & 0x3fff;
		prx_ring_done->user = cpu_to_le32(0xdeadbeef);
		rx_done_tail++;
		prx_desc = &desc->prx_ring[buf_idx];
		page = desc->rx_vbuflist[buf_idx];

		bad_mic = false;
		ctrl = le32_to_cpu(prx_ring_done->ctrl);
		ctrl_case = FIELD_GET(RXRING_CTRL_CASE_MASK, ctrl);
		stnid = FIELD_GET(RXRING_CTRL_STA_MASK, ctrl);
		pcie_rx_update_ndp_cnts(priv, ctrl_case);

		if (ctrl_case == RXRING_CASE_SLOW_DEL_DONE) {
			wiphy_debug(hw->wiphy, "staid %d deleted\n", stnid);
			utils_free_stnid(priv, stnid);
		}

		/* Replace the buffer before handing this one up. If there
		 * is no replacement, drop the frame and reuse its buffer.
		 */
		new_page = page_pool_dev_alloc_pages(pool);
		if (unlikely(!new_page))
			goto out;

		desc->rx_vbuflist[buf_idx] = new_page;
		prx_desc->data = cpu_to_le32(pcie_rx_page_dma(pool, new_page));

		page_pool_dma_sync_for_cpu(pool, page, 0, desc->rx_buf_size);

		psk_buff = pcie_rx_build_skb(pool, page);
		if (unlikely(!psk_buff)) {
			page_pool_recycle_direct(pool, page);
			goto out;
		}

		switch (ctrl_case) {
		case RXRING_CASE_FAST_DATA:
			if (stnid == RXRING_CTRL_STA_UNKNOWN) {
				dev_kfree_skb_any(psk_buff);
				break;
			}
			pktlen = get_unaligned_be16(&psk_buff->data[12]);
			pktlen += ETH_HLEN;

			if (pktlen <= desc->rx_buf_size) {
				skb_put(psk_buff, pktlen);
				pcie_rx_process_fast_data(priv, psk_buff,
							  stnid);
			} else {
				wiphy_err_ratelimited(hw->wiphy,
						      "fast: space %d(%d) is not enough\n",
						      desc->rx_buf_size, pktlen);
				dev_kfree_skb_any(psk_buff);
			}
			break;
		case RXRING_CASE_FAST_BAD_AMSDU:
		case RXRING_CASE_SLOW_BAD_STA:
		case RXRING_CASE_SLOW_DEL_DONE:
		case RXRING_CASE_DROP:
		case RXRING_CASE_SLOW_BAD_PN:
			dev_kfree_skb_any(psk_buff);
			break;
		case RXRING_CASE_SLOW_BAD_MIC:
		case RXRING_CASE_SLOW_NOQUEUE:
		case RXRING_CASE_SLOW_NORUN:
		case RXRING_CASE_SLOW_MGMT:
		case RXRING_CASE_SLOW_MCAST:
		case RXRING_CASE_SLOW_PROMISC:
			if (RXRING_CASE_SLOW_BAD_MIC == ctrl_case)
				bad_mic = true;

			rx_info = (void *)psk_buff->data;
			dma_data = (void *)&rx_info->hdr[0];
			pktlen = le16_to_cpu(dma_data->fwlen);
			pktlen += sizeof(*rx_info);
			pktlen += sizeof(struct pcie_dma_data);
			if (bad_mic) {
				memset(&dma_data->data, 0, 4);
				pktlen += 4;
			}
			/* The length is that of the whole packet. */
			if (ctrl & RXRING_CTRL_TRUNC)
				pktlen = min(pktlen, RX_TRUNC_LEN);
			if (pktlen <= desc->rx_buf_size) {
				skb_put(psk_buff, pktlen);
				skb_pull(psk_buff, sizeof(*rx_info));
				signal = FIELD_GET(RXINFO_RSSI_X,
						   le32_to_cpu(rx_info->rssi_x));
				pcie_rx_process_slow_data(priv, psk_buff,
							  ctrl_case, signal,
							  rx_info->qos_ctrl,
							  ctrl & RXRING_CTRL_TRUNC);
			} else {
				wiphy_err_ratelimited(hw->wiphy,
						      "slow: space %d(%d) is not enough\n",
						      desc->rx_buf_size, pktlen);
				dev_kfree_skb_any(psk_buff);
			}
			break;
		default:
			wiphy_err_ratelimited(hw->wiphy,
					      "unknown control case: %d\n",
					      ctrl_case);
			dev_kfree_skb_any(psk_buff);
			break;
		}
out:
		if (rx_done_tail >= MAX_RX_RING_DONE_SIZE)
			rx_done_tail = 0;

		rx_done_head =
			readl(pcie_priv->iobase1 + MACREG_REG_RXDONEHEAD) &
			(MAX_RX_RING_DONE_SIZE - 1);
		rx_cnt++;
	}
done:
	rx_desc_head += rx_cnt;
	if (rx_desc_head >= MAX_RX_RING_SEND_SIZE)
		rx_desc_head = rx_desc_head - MAX_RX_RING_SEND_SIZE;
	writel(rx_done_tail, pcie_priv->iobase1 + MACREG_REG_RXDONETAIL);
	writel(rx_desc_head, pcie_priv->iobase1 + MACREG_REG_RXDESCHEAD);

	/* Keep polling for an entry the firmware hasn't finished. */
	if (pending)
		return budget;

	/* Reap TX completions here too, and refill the TX ring if frames
	 * are waiting. The stock firmware raises no interrupt for them:
	 * poll again while frames are in flight.
	 */
	if (pcie_priv->desc_data_ndp.tx_desc_busy_cnt) {
		pcie_tx_done_ndp(hw);
		if (pcie_tx_pending_ndp(pcie_priv))
			pcie_schedule_tx(pcie_priv);
		if (pcie_priv->desc_data_ndp.tx_desc_busy_cnt)
			pcie_arm_tx_poll(pcie_priv);
	}

	/* A frame that came in meanwhile has set its bit in the cause
	 * register: the interrupt follows as soon as it is enabled.
	 */
	if (rx_cnt < budget && napi_complete_done(napi, rx_cnt))
		priv->hif.ops->irq_enable(hw);

	return rx_cnt;
}

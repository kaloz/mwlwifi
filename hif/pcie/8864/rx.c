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

/* Description:  This file implements receive related functions. */

#include <linux/etherdevice.h>
#include <linux/skbuff.h>

#include "sysadpt.h"
#include "core.h"
#include "utils.h"
#include "hif/pcie/dev.h"
#include "hif/pcie/8864/rx.h"

#define MAX_NUM_RX_RING_BYTES  (PCIE_MAX_NUM_RX_DESC * \
				sizeof(struct pcie_rx_desc))

#define MAX_NUM_RX_HNDL_BYTES  (PCIE_MAX_NUM_RX_DESC * \
				sizeof(struct pcie_rx_hndl))

#define DECRYPT_ERR_MASK        0x80
#define GENERAL_DECRYPT_ERR     0xFF
#define TKIP_DECRYPT_MIC_ERR    0x02
#define WEP_DECRYPT_ICV_ERR     0x04
#define TKIP_DECRYPT_ICV_ERR    0x08

#define W836X_RSSI_OFFSET       8

static int pcie_rx_ring_alloc(struct mwl_priv *priv)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct pcie_desc_data *desc;

	desc = &pcie_priv->desc_data[0];

	desc->prx_ring = (struct pcie_rx_desc *)
		dma_alloc_coherent(priv->dev,
				   MAX_NUM_RX_RING_BYTES,
				   &desc->pphys_rx_ring,
				   GFP_KERNEL);

	if (!desc->prx_ring) {
		wiphy_err(priv->hw->wiphy, "cannot alloc mem\n");
		return -ENOMEM;
	}

	memset(desc->prx_ring, 0x00, MAX_NUM_RX_RING_BYTES);

	desc->rx_hndl = kzalloc(MAX_NUM_RX_HNDL_BYTES, GFP_KERNEL);

	if (!desc->rx_hndl) {
		dma_free_coherent(priv->dev,
				  MAX_NUM_RX_RING_BYTES,
				  desc->prx_ring,
				  desc->pphys_rx_ring);
		return -ENOMEM;
	}

	return 0;
}

static int pcie_rx_ring_init(struct mwl_priv *priv)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct pcie_desc_data *desc;
	int i;
	struct pcie_rx_hndl *rx_hndl;
	dma_addr_t dma;
	u32 val;

	desc = &pcie_priv->desc_data[0];

	if (desc->prx_ring) {
		desc->rx_buf_size = SYSADPT_MAX_AGGR_SIZE;

		for (i = 0; i < PCIE_MAX_NUM_RX_DESC; i++) {
			rx_hndl = &desc->rx_hndl[i];
			rx_hndl->psk_buff =
				dev_alloc_skb(desc->rx_buf_size);

			if (!rx_hndl->psk_buff) {
				wiphy_err(priv->hw->wiphy,
					  "rxdesc %i: no skbuff available\n",
					  i);
				return -ENOMEM;
			}

			skb_reserve(rx_hndl->psk_buff,
				    PCIE_MIN_BYTES_HEADROOM);
			desc->prx_ring[i].rx_control =
				EAGLE_RXD_CTRL_DRIVER_OWN;
			desc->prx_ring[i].status = EAGLE_RXD_STATUS_OK;
			desc->prx_ring[i].qos_ctrl = 0x0000;
			desc->prx_ring[i].channel = 0x00;
			desc->prx_ring[i].rssi = 0x00;
			desc->prx_ring[i].pkt_len =
				cpu_to_le16(SYSADPT_MAX_AGGR_SIZE);
			dma = dma_map_single(&(pcie_priv->pdev)->dev,
					     rx_hndl->psk_buff->data,
					     desc->rx_buf_size,
					     DMA_FROM_DEVICE);
			if (dma_mapping_error(&(pcie_priv->pdev)->dev, dma)) {
				wiphy_err(priv->hw->wiphy,
					  "failed to map pci memory!\n");
				return -ENOMEM;
			}
			desc->prx_ring[i].pphys_buff_data = cpu_to_le32(dma);
			val = (u32)desc->pphys_rx_ring +
			      ((i + 1) * sizeof(struct pcie_rx_desc));
			desc->prx_ring[i].pphys_next = cpu_to_le32(val);
			rx_hndl->pdesc = &desc->prx_ring[i];
			if (i < (PCIE_MAX_NUM_RX_DESC - 1))
				rx_hndl->pnext = &desc->rx_hndl[i + 1];
		}
		desc->prx_ring[PCIE_MAX_NUM_RX_DESC - 1].pphys_next =
			cpu_to_le32((u32)desc->pphys_rx_ring);
		desc->rx_hndl[PCIE_MAX_NUM_RX_DESC - 1].pnext =
			&desc->rx_hndl[0];
		desc->pnext_rx_hndl = &desc->rx_hndl[0];

		return 0;
	}

	wiphy_err(priv->hw->wiphy, "no valid RX mem\n");

	return -ENOMEM;
}

static void pcie_rx_ring_cleanup(struct mwl_priv *priv)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct pcie_desc_data *desc;
	int i;
	struct pcie_rx_hndl *rx_hndl;

	desc = &pcie_priv->desc_data[0];

	if (desc->prx_ring) {
		for (i = 0; i < PCIE_MAX_NUM_RX_DESC; i++) {
			rx_hndl = &desc->rx_hndl[i];
			if (!rx_hndl->psk_buff)
				continue;

			dma_unmap_single(&(pcie_priv->pdev)->dev,
					 le32_to_cpu
					 (rx_hndl->pdesc->pphys_buff_data),
					 desc->rx_buf_size,
					 DMA_FROM_DEVICE);

			dev_kfree_skb_any(rx_hndl->psk_buff);

			wiphy_debug(priv->hw->wiphy,
				    "unmapped+free'd %i 0x%p 0x%x %i\n",
				    i, rx_hndl->psk_buff->data,
				    le32_to_cpu(
				    rx_hndl->pdesc->pphys_buff_data),
				    desc->rx_buf_size);

			rx_hndl->psk_buff = NULL;
		}
	}
}

static void pcie_rx_ring_free(struct mwl_priv *priv)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct pcie_desc_data *desc;

	desc = &pcie_priv->desc_data[0];

	if (desc->prx_ring) {
		pcie_rx_ring_cleanup(priv);

		dma_free_coherent(priv->dev,
				  MAX_NUM_RX_RING_BYTES,
				  desc->prx_ring,
				  desc->pphys_rx_ring);

		desc->prx_ring = NULL;
	}

	kfree(desc->rx_hndl);

	desc->pnext_rx_hndl = NULL;
}

static inline void pcie_rx_status(struct mwl_priv *priv,
				  struct pcie_rx_desc *pdesc,
				  struct ieee80211_rx_status *status)
{
	u16 rx_rate;

	memset(status, 0, sizeof(*status));

	status->signal = -(pdesc->rssi + W836X_RSSI_OFFSET);

	rx_rate = le16_to_cpu(pdesc->rate);
	pcie_rx_prepare_status(priv,
			       rx_rate & MWL_RX_RATE_FORMAT_MASK,
			       (rx_rate & MWL_RX_RATE_NSS_MASK) >>
			       MWL_RX_RATE_NSS_SHIFT,
			       (rx_rate & MWL_RX_RATE_BW_MASK) >>
			       MWL_RX_RATE_BW_SHIFT,
			       (rx_rate & MWL_RX_RATE_GI_MASK) >>
			       MWL_RX_RATE_GI_SHIFT,
			       (rx_rate & MWL_RX_RATE_RT_MASK) >>
			       MWL_RX_RATE_RT_SHIFT,
			       status);

	status->freq = ieee80211_channel_to_frequency(pdesc->channel,
						      status->band);

	/* check if status has a specific error bit (bit 7) set or indicates
	 * a general decrypt error
	 */
	if ((pdesc->status == GENERAL_DECRYPT_ERR) ||
	    (pdesc->status & DECRYPT_ERR_MASK)) {
		/* check if status is not equal to 0xFF
		 * the 0xFF check is for backward compatibility
		 */
		if (pdesc->status != GENERAL_DECRYPT_ERR) {
			if (((pdesc->status & (~DECRYPT_ERR_MASK)) &
			    TKIP_DECRYPT_MIC_ERR) && !((pdesc->status &
			    (WEP_DECRYPT_ICV_ERR | TKIP_DECRYPT_ICV_ERR)))) {
				status->flag |= RX_FLAG_MMIC_ERROR;
			}
		}
	}
}

/* put back the CCMP header the firmware stripped (open firmware 7.2.240.12+
 * copies it to the descriptor): mac80211 then checks the packet number
 * against replays, after its A-MPDU reordering */
static void pcie_rx_put_ccmp_hdr(struct sk_buff *skb, const u8 *iv)
{
	int hdrlen = ieee80211_hdrlen(((struct ieee80211_hdr *)skb->data)->frame_control);

	skb_push(skb, IEEE80211_CCMP_HDR_LEN);
	memmove(skb->data, skb->data + IEEE80211_CCMP_HDR_LEN, hdrlen);
	memcpy(skb->data + hdrlen, iv, IEEE80211_CCMP_HDR_LEN);
	skb->data[hdrlen + 2] = 0;	/* reserved byte, not always 0 in the buffer */
}

/* Crypto status of a received frame, once its header is in place (the body
 * pointer skb->data + hdrlen is then reliable).
 *
 * The open firmware (7.2.240.8+) says in the descriptor whether it decrypted
 * the frame and stripped IV / MIC.  The stock firmware does not: guess from
 * the body - a CCMP header still in place (ExtIV set, reserved bits clear)
 * means it did not; anything else, including a body too short to hold an IV
 * (a DELBA is 6 bytes once decrypted), means it did.
 *
 * Returns the CCMP header the open firmware (7.2.240.12+) copied to the
 * descriptor when the frame is to get it back (mac80211 then checks the
 * packet number), NULL otherwise.
 */
static const u8 *pcie_rx_crypto_status(struct mwl_priv *priv,
				       struct pcie_rx_desc *pdesc,
				       struct sk_buff *skb,
				       struct ieee80211_rx_status *status)
{
	struct ieee80211_hdr *wh = (struct ieee80211_hdr *)skb->data;
	bool decrypted;

	if (!ieee80211_has_protected(wh->frame_control) ||
	    (status->flag & RX_FLAG_MMIC_ERROR))
		return NULL;

	if (priv->open_fw) {
		decrypted = pdesc->fw_flags & MWL_RXD_FW_DECRYPTED;
	} else {
		int hdrlen = ieee80211_hdrlen(wh->frame_control);
		int body_len = skb->len - hdrlen;
		u8 *body = skb->data + hdrlen;

		decrypted = body_len < 8 ||
			    !((body[3] & 0x1F) == 0 &&
			      (body[3] & 0x20) && body[2] == 0);
	}
	if (decrypted && priv->open_fw &&
	    (pdesc->fw_flags & MWL_RXD_FW_CCMP_HDR) &&
	    skb_headroom(skb) >= IEEE80211_CCMP_HDR_LEN) {
		/* set above for any protected frame: with the IV stripped,
		 * mac80211 would skip its replay check and take the header
		 * for payload */
		status->flag &= ~(RX_FLAG_IV_STRIPPED |
				  RX_FLAG_MMIC_STRIPPED |
				  RX_FLAG_PN_VALIDATED);
		status->flag |= RX_FLAG_DECRYPTED |
				RX_FLAG_MIC_STRIPPED;
		return (const u8 *)pdesc->reserved1;
	}
	if (decrypted)
		status->flag |= RX_FLAG_IV_STRIPPED |
				RX_FLAG_DECRYPTED |
				RX_FLAG_MMIC_STRIPPED |
				RX_FLAG_PN_VALIDATED;
	return NULL;
}

static inline int pcie_rx_process_amsdu(struct mwl_priv *priv,
					     struct sk_buff *skb,
					     struct ieee80211_rx_status *status,
					     const u8 *iv)
{
	struct ieee80211_hdr *wh;
	u8 *qc;
	int wh_len;
	int len;
	u8 pad;
	u8 *data;
	u16 frame_len;
	struct sk_buff *newskb;
	int work_done = 0;
	struct pcie_priv *pcie_priv = priv->hif.priv;

	wh = (struct ieee80211_hdr *)skb->data;

	qc = ieee80211_get_qos_ctl(wh);
	*qc &= ~IEEE80211_QOS_CTL_A_MSDU_PRESENT;

	if(priv->rx_decrypt)
		if(status->flag & RX_FLAG_DECRYPTED)
			status->flag |= RX_FLAG_SKIP_MONITOR;

	wh_len = ieee80211_hdrlen(wh->frame_control);
	len = wh_len;
	data = skb->data;

	while (len < skb->len) {
		frame_len = *(u8 *)(data + len + ETH_HLEN - 1) |
			(*(u8 *)(data + len + ETH_HLEN - 2) << 8);

		if ((len + ETH_HLEN + frame_len) > skb->len)
			break;

		newskb = dev_alloc_skb(IEEE80211_CCMP_HDR_LEN + wh_len + frame_len);
		if (!newskb)
			break;
		skb_reserve(newskb, IEEE80211_CCMP_HDR_LEN);

		ether_addr_copy(wh->addr3, data + len);
		ether_addr_copy(wh->addr4, data + len + ETH_ALEN);
		memcpy(newskb->data, wh, wh_len);
		memcpy(newskb->data + wh_len, data + len + ETH_HLEN, frame_len);
		skb_put(newskb, wh_len + frame_len);

		pad = ((ETH_HLEN + frame_len) % 4) ?
			(4 - (ETH_HLEN + frame_len) % 4) : 0;
		len += (ETH_HLEN + frame_len + pad);
		if (len < skb->len)
			status->flag |= RX_FLAG_AMSDU_MORE;
		else
			status->flag &= ~RX_FLAG_AMSDU_MORE;
		memcpy(IEEE80211_SKB_RXCB(newskb), status, sizeof(*status));
		if (iv) {
			/* the subframes share the packet number of the first */
			pcie_rx_put_ccmp_hdr(newskb, iv);
			status->flag |= RX_FLAG_ALLOW_SAME_PN;
		}
		ieee80211_rx_napi(priv->hw, NULL, newskb, &pcie_priv->napi);
		work_done++;
	}

	if(priv->rx_decrypt) {
		if (status->flag & RX_FLAG_DECRYPTED) {

			status->flag &= ~RX_FLAG_SKIP_MONITOR;
			status->flag |= RX_FLAG_ONLY_MONITOR;
			((struct ieee80211_hdr *)skb->data)->frame_control &= ~__cpu_to_le16(IEEE80211_FCTL_PROTECTED);
			ieee80211_rx_napi(priv->hw, NULL, skb, &pcie_priv->napi);
		}
	}
	else
		dev_kfree_skb_any(skb);

	return work_done;
}

static inline int pcie_rx_refill(struct mwl_priv *priv,
				 struct pcie_rx_hndl *rx_hndl)
{
	struct pcie_priv *pcie_priv = priv->hif.priv;
	struct pcie_desc_data *desc;
	dma_addr_t dma;

	desc = &pcie_priv->desc_data[0];

	rx_hndl->psk_buff = dev_alloc_skb(desc->rx_buf_size);

	if (!rx_hndl->psk_buff)
		return -ENOMEM;

	skb_reserve(rx_hndl->psk_buff, PCIE_MIN_BYTES_HEADROOM);

	rx_hndl->pdesc->status = EAGLE_RXD_STATUS_OK;
	rx_hndl->pdesc->qos_ctrl = 0x0000;
	rx_hndl->pdesc->channel = 0x00;
	rx_hndl->pdesc->rssi = 0x00;
	rx_hndl->pdesc->pkt_len = cpu_to_le16(desc->rx_buf_size);

	dma = dma_map_single(&(pcie_priv->pdev)->dev,
			     rx_hndl->psk_buff->data,
			     desc->rx_buf_size,
			     DMA_FROM_DEVICE);
	if (dma_mapping_error(&(pcie_priv->pdev)->dev, dma)) {
		dev_kfree_skb_any(rx_hndl->psk_buff);
		wiphy_err(priv->hw->wiphy,
			  "failed to map pci memory!\n");
		return -ENOMEM;
	}

	rx_hndl->pdesc->pphys_buff_data = cpu_to_le32(dma);

	return 0;
}

int pcie_8864_rx_init(struct ieee80211_hw *hw)
{
	struct mwl_priv *priv = hw->priv;
	int rc;

	rc = pcie_rx_ring_alloc(priv);
	if (rc) {
		wiphy_err(hw->wiphy, "allocating RX ring failed\n");
		return rc;
	}

	rc = pcie_rx_ring_init(priv);
	if (rc) {
		pcie_rx_ring_free(priv);
		wiphy_err(hw->wiphy,
			  "initializing RX ring failed\n");
		return rc;
	}

	return 0;
}

void pcie_8864_rx_deinit(struct ieee80211_hw *hw)
{
	struct mwl_priv *priv = hw->priv;

	pcie_rx_ring_cleanup(priv);
	pcie_rx_ring_free(priv);
}

int pcie_8864_poll_napi(struct napi_struct *napi, int budget)
{
	struct pcie_priv *pcie_priv = container_of(napi, struct pcie_priv, napi);
	struct mwl_priv *priv = pcie_priv->mwl_priv;
	struct ieee80211_hw *hw = priv->hw;
	struct pcie_desc_data *desc;
	struct pcie_rx_hndl *curr_hndl;
	int work_done = 0;
	struct sk_buff *prx_skb = NULL;
	struct sk_buff *monitor_skb;
	int pkt_len;
	struct ieee80211_rx_status *status;
	struct ieee80211_hdr *wh;
	u8 *_data;
	u8 *qc;
	const u8 *iv;
	const u8 eapol[] = {0x88, 0x8e};

	desc = &pcie_priv->desc_data[0];
	curr_hndl = desc->pnext_rx_hndl;

	if (!curr_hndl) {
		wiphy_warn(hw->wiphy, "busy or no receiving packets\n");
		goto end_poll;
	}

	while ((curr_hndl->pdesc->rx_control == EAGLE_RXD_CTRL_DMA_OWN) &&
	       (work_done < budget)) {
		prx_skb = curr_hndl->psk_buff;
		if (unlikely(!prx_skb))
			goto out;
		dma_unmap_single(&(pcie_priv->pdev)->dev,
				 le32_to_cpu(curr_hndl->pdesc->pphys_buff_data),
				 desc->rx_buf_size,
				 DMA_FROM_DEVICE);
		pkt_len = le16_to_cpu(curr_hndl->pdesc->pkt_len);

		if (unlikely(skb_tailroom(prx_skb) < pkt_len)) {
			dev_kfree_skb_any(prx_skb);
			goto out;
		}

		if (unlikely(curr_hndl->pdesc->channel !=
		    hw->conf.chandef.chan->hw_value)) {
			dev_kfree_skb_any(prx_skb);
			goto out;
		}

		status = IEEE80211_SKB_RXCB(prx_skb);
		pcie_rx_status(priv, curr_hndl->pdesc, status);

		priv->noise = -curr_hndl->pdesc->noise_floor;

		wh = &((struct pcie_dma_data *)prx_skb->data)->wh;

		if (utils_is_crypted(wh)) {
			/* When MMIC ERROR is encountered
			* by the firmware, payload is
			* dropped and only 32 bytes of
			* mwlwifi Firmware header is sent
			* to the host.
			*
			* We need to add four bytes of
			* key information.  In it
			* MAC80211 expects keyidx set to
			* 0 for triggering Counter
			* Measure of MMIC failure.
			*/
			if (status->flag & RX_FLAG_MMIC_ERROR) {
				struct pcie_dma_data *dma_data;

				dma_data = (struct pcie_dma_data *)
				     prx_skb->data;
				memset((void *)&dma_data->data, 0, 4);
				pkt_len += 4;
			}

			status->flag |=
				RX_FLAG_IV_STRIPPED |
				RX_FLAG_DECRYPTED |
				RX_FLAG_MMIC_STRIPPED;
		}

		skb_put(prx_skb, pkt_len);
		if (unlikely(!pcie_rx_remove_dma_header(prx_skb,
						curr_hndl->pdesc->qos_ctrl))) {
			dev_kfree_skb_any(prx_skb);
			goto out;
		}

		wh = (struct ieee80211_hdr *)prx_skb->data;

		iv = pcie_rx_crypto_status(priv, curr_hndl->pdesc, prx_skb, status);

		if (ieee80211_is_data_qos(wh->frame_control)) {
			qc = ieee80211_get_qos_ctl(wh);
			_data = prx_skb->data +
				ieee80211_hdrlen(wh->frame_control) + 6;

			if (!memcmp(_data, eapol, sizeof(eapol)))
				*qc |= 7;

			if ((*qc & IEEE80211_QOS_CTL_A_MSDU_PRESENT) && (ieee80211_has_a4(wh->frame_control))) {
				work_done += pcie_rx_process_amsdu(priv, prx_skb, status, iv);
				goto out;
			}
		}

		if (iv) {
			pcie_rx_put_ccmp_hdr(prx_skb, iv);
			wh = (struct ieee80211_hdr *)prx_skb->data;
		}

		if(priv->rx_decrypt) {
			if (status->flag & RX_FLAG_DECRYPTED) {
				monitor_skb = skb_copy(prx_skb, GFP_ATOMIC);
				if (monitor_skb) {
					IEEE80211_SKB_RXCB(monitor_skb)->flag |= RX_FLAG_ONLY_MONITOR;
					((struct ieee80211_hdr *)monitor_skb->data)->frame_control &= ~__cpu_to_le16(IEEE80211_FCTL_PROTECTED);

					ieee80211_rx_napi(hw, NULL, monitor_skb, &pcie_priv->napi);
				}
				status->flag |= RX_FLAG_SKIP_MONITOR;
			}
		}

		ieee80211_rx_napi(hw, NULL, prx_skb, &pcie_priv->napi);
out:
		pcie_rx_refill(priv, curr_hndl);
		curr_hndl->pdesc->rx_control = EAGLE_RXD_CTRL_DRIVER_OWN;
		curr_hndl->pdesc->qos_ctrl = 0;
		curr_hndl = curr_hndl->pnext;
		work_done++;
	}

	desc->pnext_rx_hndl = curr_hndl;

end_poll:
	if (work_done < budget) {
		napi_complete(napi);
		priv->hif.ops->irq_enable(hw);
	}
	return work_done;
}

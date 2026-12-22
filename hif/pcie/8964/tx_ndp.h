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

/* Description:  This file defines transmit related functions for new data path.
 */

#ifndef _TX_NDP_H_
#define _TX_NDP_H_

int pcie_tx_init_ndp(struct ieee80211_hw *hw);
void pcie_tx_deinit_ndp(struct ieee80211_hw *hw);
void pcie_tx_skbs_ndp(struct work_struct *work);
void pcie_wake_tx_queue_ndp(struct ieee80211_hw *hw,
			    struct ieee80211_txq *txq);
bool pcie_tx_pending_ndp(struct pcie_priv *pcie_priv);
void pcie_tx_done_ndp(struct ieee80211_hw *hw);
void pcie_tx_release_tcp_ndp(struct ieee80211_hw *hw);
void pcie_tx_xmit_ndp(struct ieee80211_hw *hw,
		      struct ieee80211_tx_control *control,
		      struct sk_buff *skb);

#endif /* _TX_NDP_H_ */

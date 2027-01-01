// SPDX-License-Identifier: GPL-2.0-only
/* KUnit tests of the TX path of the 88W8964, included at the end of tx_ndp.c. */

#include <kunit/test.h>

#define FAKE_QOS    0x0105	/* TID 5, with the mesh control present */
#define FAKE_BODY   40

/* A frame sent with a DMA header comes back as mac80211 gave it.  The DMA
 * header has no room for the QoS field: mesh data lost it there.
 */
static void expect_header_back(struct kunit *test, __le16 fc)
{
	struct mwl_priv *priv = kunit_kzalloc(test, sizeof(*priv), GFP_KERNEL);
	struct sk_buff *skb = dev_alloc_skb(256);
	struct pcie_tx_ctrl_ndp *tx_ctrl;
	u8 before[sizeof(struct ieee80211_qos_hdr_4addr) + FAKE_BODY];
	int hdrlen = ieee80211_hdrlen(fc), len = hdrlen + FAKE_BODY, i;
	struct ieee80211_hdr *wh;

	KUNIT_ASSERT_NOT_NULL(test, priv);
	KUNIT_ASSERT_NOT_NULL(test, skb);
	KUNIT_ASSERT_LE(test, len, (int)sizeof(before));

	skb_reserve(skb, 128);
	for (i = 0; i < len; i++)
		skb_put_u8(skb, i);
	wh = (void *)skb->data;
	wh->frame_control = fc;
	if (ieee80211_is_data_qos(fc))
		put_unaligned_le16(FAKE_QOS, ieee80211_get_qos_ctl(wh));
	memcpy(before, skb->data, len);

	tx_ctrl = (void *)IEEE80211_SKB_CB(skb)->driver_data;
	tx_ctrl->flags = TX_CTRL_MESH;
	tx_ctrl->hdrlen = hdrlen;
	tx_ctrl->qos = ieee80211_is_data_qos(fc) ? FAKE_QOS : 0xFFFF;

	KUNIT_ASSERT_EQ(test, pcie_tx_encapsulate_frame(priv, skb, NULL), 0);
	KUNIT_EXPECT_EQ(test, get_unaligned_le16(skb->data), FAKE_BODY);
	pcie_tx_restore_hdr_ndp(skb);

	KUNIT_ASSERT_EQ(test, (int)skb->len, len);
	KUNIT_EXPECT_MEMEQ(test, skb->data, before, len);
	kfree_skb(skb);
}

static void returned_frame_keeps_header(struct kunit *test)
{
	__le16 data = cpu_to_le16(IEEE80211_FTYPE_DATA);
	__le16 qos = cpu_to_le16(IEEE80211_FTYPE_DATA |
				 IEEE80211_STYPE_QOS_DATA);
	__le16 to = cpu_to_le16(IEEE80211_FCTL_TODS);
	__le16 from = cpu_to_le16(IEEE80211_FCTL_FROMDS);

	expect_header_back(test, qos | from | to);	/* to a mesh peer */
	expect_header_back(test, qos | from);		/* to the mesh group */
	expect_header_back(test, data | from | to);
	expect_header_back(test, cpu_to_le16(IEEE80211_FTYPE_MGMT |
					     IEEE80211_STYPE_ACTION));
}

static struct kunit_case tx_ndp_cases[] = {
	KUNIT_CASE(returned_frame_keeps_header),
	{}
};

static struct kunit_suite tx_ndp_suite = {
	.name = "mwlwifi_tx_8964",
	.test_cases = tx_ndp_cases,
};

kunit_test_suite(tx_ndp_suite);

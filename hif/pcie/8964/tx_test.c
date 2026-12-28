// SPDX-License-Identifier: GPL-2.0-only
/* KUnit tests of the TX path of the 88W8964, included at the end of tx_ndp.c. */

#include <kunit/test.h>

#define FAKE_BODY   40

/* A management frame is sent with a DMA header, and with room for the MIC
 * when it is protected.  It comes back as mac80211 gave it.
 */
static void expect_frame_back(struct kunit *test, __le16 fc, u8 mic_room)
{
	struct mwl_priv *priv = kunit_kzalloc(test, sizeof(*priv), GFP_KERNEL);
	struct sk_buff *skb = dev_alloc_skb(256);
	u8 before[sizeof(struct ieee80211_hdr) + FAKE_BODY];
	int hdrlen = ieee80211_hdrlen(fc), len = hdrlen + FAKE_BODY, i;
	struct pcie_tx_ctrl_ndp *tx_ctrl;

	KUNIT_ASSERT_NOT_NULL(test, priv);
	KUNIT_ASSERT_NOT_NULL(test, skb);
	KUNIT_ASSERT_LE(test, len, (int)sizeof(before));

	priv->chip_type = MWL8964;
	skb_reserve(skb, 128);
	for (i = 0; i < len; i++)
		skb_put_u8(skb, i);
	((struct ieee80211_hdr *)skb->data)->frame_control = fc;
	memcpy(before, skb->data, len);

	tx_ctrl = (void *)IEEE80211_SKB_CB(skb)->driver_data;
	tx_ctrl->flags = 0;
	tx_ctrl->hdrlen = hdrlen;
	tx_ctrl->mic_room = mic_room;

	KUNIT_ASSERT_EQ(test, pcie_tx_encapsulate_frame(priv, skb, NULL), 0);
	KUNIT_EXPECT_EQ(test, get_unaligned_le16(skb->data), FAKE_BODY);
	skb_put_zero(skb, mic_room);
	pcie_tx_restore_hdr_ndp(skb);

	KUNIT_EXPECT_EQ(test, (int)skb->len, len);
	KUNIT_EXPECT_MEMEQ(test, skb->data, before, len);
	kfree_skb(skb);
}

static void returned_frame_is_unchanged(struct kunit *test)
{
	__le16 action = cpu_to_le16(IEEE80211_FTYPE_MGMT |
				    IEEE80211_STYPE_ACTION);

	expect_frame_back(test, action, 0);
	expect_frame_back(test, action, IEEE80211_CCMP_MIC_LEN);
	expect_frame_back(test, action, IEEE80211_GCMP_MIC_LEN);
}

static struct kunit_case tx_ndp_cases[] = {
	KUNIT_CASE(returned_frame_is_unchanged),
	{}
};

static struct kunit_suite tx_ndp_suite = {
	.name = "mwlwifi_tx_8964",
	.test_cases = tx_ndp_cases,
};

kunit_test_suite(tx_ndp_suite);

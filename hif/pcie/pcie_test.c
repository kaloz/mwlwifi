// SPDX-License-Identifier: GPL-2.0-only
/* KUnit tests of the firmware command path, included at the end of pcie.c.
 *
 * No card is needed: BAR 1 and the command buffer are ordinary memory, and
 * a thread plays the firmware. It waits for the doorbell and writes the
 * response where the chip would.
 */

#include <kunit/test.h>
#include <linux/kthread.h>
#include <linux/ktime.h>

#define FAKE_BAR_SIZE    0x1000
#define FAKE_CMD_SIZE    0x4000
#define FAKE_CMD         HOSTCMD_CMD_802_11_GET_STAT

struct fake_fw {
	struct ieee80211_hw *hw;
	struct mwl_priv *priv;
	struct task_struct *task;
	bool hung;		/* takes the commands and never answers */
	u16 result;		/* result field of the responses */
	unsigned int doorbells;
};

static int fake_fw_thread(void *data)
{
	struct fake_fw *fw = data;
	struct pcie_priv *pcie_priv = fw->priv->hif.priv;
	void __iomem *bell = pcie_priv->iobase1 + MACREG_REG_H2A_INTERRUPT_EVENTS;
	struct hostcmd_header *hdr = fw->priv->pcmd_buf;

	while (!kthread_should_stop()) {
		if (readl(bell) & MACREG_H2ARIC_BIT_DOOR_BELL) {
			writel(0, bell);
			fw->doorbells++;
			if (!READ_ONCE(fw->hung)) {
				hdr->result = cpu_to_le16(fw->result);
				/* The response code comes last. */
				dma_wmb();
				WRITE_ONCE(hdr->cmd,
					   hdr->cmd | cpu_to_le16(0x8000));
			}
		}
		usleep_range(50, 100);
	}
	return 0;
}

/* Send one command; returns what the driver made of it, and how long the
 * caller was held.
 */
static int fake_fw_cmd(struct fake_fw *fw, s64 *ms)
{
	struct hostcmd_header *hdr = fw->priv->pcmd_buf;
	ktime_t start = ktime_get();
	int rc;

	hdr->cmd = cpu_to_le16(FAKE_CMD);
	hdr->result = 0;
	rc = pcie_exec_cmd(fw->hw, FAKE_CMD);
	if (ms)
		*ms = ktime_ms_delta(ktime_get(), start);
	return rc;
}

static int fake_fw_init(struct kunit *test)
{
	struct pcie_priv *pcie_priv;
	struct fake_fw *fw;

	fw = kunit_kzalloc(test, sizeof(*fw), GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, fw);
	test->priv = fw;

	fw->hw = ieee80211_alloc_hw(ALIGN(sizeof(struct mwl_priv),
					  NETDEV_ALIGN) +
				    sizeof(struct pcie_priv),
				    &mwl_mac80211_ops);
	KUNIT_ASSERT_NOT_NULL(test, fw->hw);
	fw->priv = fw->hw->priv;
	fw->priv->hw = fw->hw;
	fw->priv->chip_type = MWL8964;
	fw->priv->hif.priv = (char *)fw->priv +
			     ALIGN(sizeof(*fw->priv), NETDEV_ALIGN);
	fw->priv->pcmd_buf = kunit_kzalloc(test, FAKE_CMD_SIZE, GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, fw->priv->pcmd_buf);

	pcie_priv = fw->priv->hif.priv;
	pcie_priv->mwl_priv = fw->priv;
	pcie_priv->iobase1 = (void __iomem *)kunit_kzalloc(test, FAKE_BAR_SIZE,
							   GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, (__force void *)pcie_priv->iobase1);

	fw->task = kthread_run(fake_fw_thread, fw, "fake-mwl-fw");
	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, fw->task);
	return 0;
}

static void fake_fw_exit(struct kunit *test)
{
	struct fake_fw *fw = test->priv;

	if (!fw)
		return;
	if (!IS_ERR_OR_NULL(fw->task))
		kthread_stop(fw->task);
	if (fw->hw)
		ieee80211_free_hw(fw->hw);
}

static void cmd_answered(struct kunit *test)
{
	struct fake_fw *fw = test->priv;
	s64 ms;

	KUNIT_EXPECT_EQ(test, fake_fw_cmd(fw, &ms), 0);
	KUNIT_EXPECT_LT(test, ms, 1000);
	KUNIT_EXPECT_EQ(test, fw->doorbells, 1);
	KUNIT_EXPECT_EQ(test, fw->priv->cmd_timeouts, 0);
	KUNIT_EXPECT_FALSE(test, fw->priv->in_send_cmd);
}

/* A command the firmware refuses is an answer: the firmware is not taken for
 * a hung one.
 */
static void cmd_refused(struct kunit *test)
{
	struct fake_fw *fw = test->priv;

	fw->result = 1;
	KUNIT_EXPECT_EQ(test, fake_fw_cmd(fw, NULL), 0);
	KUNIT_EXPECT_EQ(test, fw->priv->cmd_timeouts, 0);
}

/* The callers hold the wiphy mutex: once the firmware has missed a few
 * commands in a row, the next ones must fail soon. One answer, and it is
 * trusted again.
 */
static void firmware_hangs(struct kunit *test)
{
	struct fake_fw *fw = test->priv;
	s64 ms;
	int i;

	WRITE_ONCE(fw->hung, true);
	for (i = 0; i < FW_CMD_HUNG_COUNT; i++)
		KUNIT_EXPECT_EQ(test, fake_fw_cmd(fw, NULL), -EIO);

	KUNIT_EXPECT_EQ(test, fake_fw_cmd(fw, &ms), -EIO);
	KUNIT_EXPECT_GE(test, ms, FW_CMD_HUNG_TIMEOUT_US / USEC_PER_MSEC);
	KUNIT_EXPECT_LT(test, ms, 1000);
	KUNIT_EXPECT_EQ(test, fw->doorbells, FW_CMD_HUNG_COUNT + 1);

	WRITE_ONCE(fw->hung, false);
	KUNIT_EXPECT_EQ(test, fake_fw_cmd(fw, NULL), 0);
	KUNIT_EXPECT_EQ(test, fw->priv->cmd_timeouts, 0);
}

/* A card that is gone reads as all ones: nothing to wait for. */
static void card_gone(struct kunit *test)
{
	struct fake_fw *fw = test->priv;
	struct pcie_priv *pcie_priv = fw->priv->hif.priv;
	s64 ms;

	writel(0xffffffff, pcie_priv->iobase1 + MACREG_REG_INT_CODE);
	KUNIT_EXPECT_EQ(test, fake_fw_cmd(fw, &ms), -EIO);
	KUNIT_EXPECT_LT(test, ms, 1000);
	KUNIT_EXPECT_EQ(test, fw->doorbells, 0);
}

static struct kunit_case pcie_cmd_cases[] = {
	KUNIT_CASE(cmd_answered),
	KUNIT_CASE(cmd_refused),
	KUNIT_CASE_SLOW(firmware_hangs),
	KUNIT_CASE(card_gone),
	{}
};

static struct kunit_suite pcie_cmd_suite = {
	.name = "mwlwifi_cmd",
	.init = fake_fw_init,
	.exit = fake_fw_exit,
	.test_cases = pcie_cmd_cases,
};

kunit_test_suite(pcie_cmd_suite);

// SPDX-License-Identifier: GPL-2.0-only
/*
 * HACK(degas): MT6897 MCUPM time synchronisation for the LK mailbox layout.
 * Based on MediaTek mcupm_timesync.h and the RV33_A image on Xiaomi 14T.
 * Only the AP timestamp fields belong to this driver. Firmware owns MCDI.
 */
#include <clocksource/arm_arch_timer.h>
#include <linux/bitfield.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/sched/clock.h>

#define MCUPM_MBOX0		0x0c0bf600
#define MCUPM_STRIDE		0xa0
#define MCUPM_MCDI		3
#define MCUPM_SUSPEND		4
#define MCUPM_STATE		(8 * sizeof(u32))
#define MCUPM_READY		(16 * sizeof(u32))
#define MCUPM_READY_MAGIC	0xa5a55a5a
#define MCUPM_TIMESTAMP		(12 * sizeof(u32))
#define MCUPM_VERSION		GENMASK(30, 28)
#define MCUPM_FREEZE		BIT(31)
#define MCUPM_HIGH		GENMASK(27, 0)

struct degas_mcupm {
	void __iomem *time;
	void __iomem *send;
	void __iomem *mcdi;
};

static ssize_t mcdi_ready_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct degas_mcupm *mcupm = dev_get_drvdata(dev);
	u32 status = readl(mcupm->mcdi + MCUPM_STATE);

	return sysfs_emit(buf, "%u\n", (status == 2 || status == 3) &&
			  readl(mcupm->mcdi + MCUPM_READY) == MCUPM_READY_MAGIC);
}
static DEVICE_ATTR_RO(mcdi_ready);

static struct attribute *degas_mcupm_attrs[] = {
	&dev_attr_mcdi_ready.attr,
	NULL
};
ATTRIBUTE_GROUPS(degas_mcupm);

static int degas_mcupm_sync(struct device *dev, bool freeze)
{
	struct degas_mcupm *mcupm = dev_get_drvdata(dev);
	void __iomem *base = mcupm->time;
	unsigned long flags;
	u32 header, tick_hi, time_hi;
	u64 tick, ns;

	if (readl(mcupm->send) & BIT(MCUPM_SUSPEND))
		return -EBUSY;

	tick_hi = readl(base);
	time_hi = readl(base + 8);
	if ((tick_hi ^ time_hi) & (MCUPM_VERSION | MCUPM_FREEZE))
		return -EIO;

	header = FIELD_PREP(MCUPM_VERSION, FIELD_GET(MCUPM_VERSION, time_hi) + 1);
	if (freeze)
		header |= MCUPM_FREEZE;

	/* The matching version in TIME_H commits the pair to the reader. */
	local_irq_save(flags);
	tick = arch_timer_read_counter();
	ns = sched_clock();
	tick_hi = header | (upper_32_bits(tick) & MCUPM_HIGH);
	time_hi = header | (upper_32_bits(ns) & MCUPM_HIGH);
	writel(tick_hi, base);
	mb(); /* Invalidate the previous version before updating TICK_L. */
	writel(lower_32_bits(tick), base + 4);
	mb(); /* Publish the counter before its corresponding time. */
	writel(lower_32_bits(ns), base + 12);
	mb(); /* Both low words must be visible before committing TIME_H. */
	writel(time_hi, base + 8);
	mb(); /* Finish the transaction before checking the new version. */
	local_irq_restore(flags);

	return readl(base + 8) == time_hi ? 0 : -EIO;
}

static int degas_mcupm_suspend(struct device *dev)
{
	return degas_mcupm_sync(dev, true);
}

static int degas_mcupm_resume(struct device *dev)
{
	return degas_mcupm_sync(dev, false);
}

static DEFINE_SIMPLE_DEV_PM_OPS(degas_mcupm_pm, degas_mcupm_suspend, degas_mcupm_resume);

static bool degas_mcupm_board(void)
{
	const char *fw;

	if (!of_machine_is_compatible("mediatek,MT6897"))
		return false;

	for_each_compatible_node_scoped(np, NULL, "xiaomi,touch-spi") {
		if (!of_property_read_string(np, "goodix,firmware-name", &fw) &&
		    !strcmp(fw, "goodix_firmware_degas"))
			return true;
	}
	return false;
}

static int degas_mcupm_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct resource *ram, *mbox, *send;
	struct degas_mcupm *mcupm;
	struct resource timestamp;
	u32 count, status;
	int ret;

	if (!degas_mcupm_board() ||
	    of_property_read_u32(dev->of_node, "mbox-extend", &count) || count != 16)
		return -ENODEV;

	ram = platform_get_resource_byname(pdev, IORESOURCE_MEM, "mcupm_base");
	mbox = platform_get_resource_byname(pdev, IORESOURCE_MEM, "mbox0_base");
	send = platform_get_resource_byname(pdev, IORESOURCE_MEM, "mbox0_send");
	if (!ram || !mbox || !send || mbox->start != MCUPM_MBOX0 ||
	    resource_size(mbox) != MCUPM_STRIDE || send->start != 0x0c072000 ||
	    resource_size(send) != sizeof(u32) || !resource_contains(ram, send) ||
	    !resource_contains(ram, mbox) ||
	    mbox->start + count * MCUPM_STRIDE - 1 > ram->end)
		return -EINVAL;

	mcupm = devm_kzalloc(dev, sizeof(*mcupm), GFP_KERNEL);
	if (!mcupm)
		return -ENOMEM;
	mcupm->send = devm_ioremap(dev, send->start, sizeof(u32));
	mcupm->mcdi = devm_ioremap(dev, mbox->start + MCUPM_MCDI * MCUPM_STRIDE,
				   MCUPM_STRIDE);
	if (!mcupm->send || !mcupm->mcdi)
		return -ENOMEM;

	status = readl(mcupm->mcdi + MCUPM_STATE);
	if (status < 1 || status > 3)
		return dev_err_probe(dev, -EAGAIN, "unexpected MCDI state %u\n", status);

	timestamp = DEFINE_RES_MEM(mbox->start + MCUPM_SUSPEND * MCUPM_STRIDE +
				   MCUPM_TIMESTAMP, 4 * sizeof(u32));
	mcupm->time = devm_ioremap_resource(dev, &timestamp);
	if (IS_ERR(mcupm->time))
		return PTR_ERR(mcupm->time);

	platform_set_drvdata(pdev, mcupm);
	ret = degas_mcupm_sync(dev, false);
	if (ret)
		return dev_err_probe(dev, ret, "MCUPM time sync failed\n");

	dev_info(dev, "MCUPM time synchronized, initial MCDI state %u\n", status);
	return 0;
}

static const struct of_device_id degas_mcupm_match[] = {
	{ .compatible = "mediatek,mcupm" },
	{ }
};

static struct platform_driver degas_mcupm_driver = {
	.probe = degas_mcupm_probe,
	.driver = {
		.name = "degas-mcupm",
		.dev_groups = degas_mcupm_groups,
		.of_match_table = degas_mcupm_match,
		.pm = pm_sleep_ptr(&degas_mcupm_pm),
	},
};
module_platform_driver(degas_mcupm_driver);

MODULE_DESCRIPTION("Xiaomi 14T MCUPM time synchronization");
MODULE_LICENSE("GPL");

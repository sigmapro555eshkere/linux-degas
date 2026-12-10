// SPDX-License-Identifier: GPL-2.0-only

#include <linux/bitops.h>
#include <linux/debugfs.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/seq_file.h>

#define SRCLKEN_CENTRAL_CFG1	0x004
#define SRCLKEN_RC_ENABLE	BIT(0)

/* Each MT6897 request feeds both XO-BBCK2 and XO-RFCK1A. */
#define SRCLKEN_WF_ID		8
#define SRCLKEN_CONN_ID		9
#define SRCLKEN_SUBSYS_CFG(id)	(0x020 + (id) * sizeof(u32))
#define SRCLKEN_SUBSYS_STA(id)	(0x014 + (id) * sizeof(u32))

struct mt6897_srclken_diag {
	void __iomem *cfg;
	void __iomem *sta;
};

static int mt6897_srclken_show(struct seq_file *s, void *unused)
{
	struct mt6897_srclken_diag *diag = s->private;
	u32 central, wf_cfg, wf_sta, conn_cfg, conn_sta;

	central = readl(diag->cfg + SRCLKEN_CENTRAL_CFG1);
	wf_cfg = readl(diag->cfg + SRCLKEN_SUBSYS_CFG(SRCLKEN_WF_ID));
	conn_cfg = readl(diag->cfg + SRCLKEN_SUBSYS_CFG(SRCLKEN_CONN_ID));
	wf_sta = readl(diag->sta + SRCLKEN_SUBSYS_STA(SRCLKEN_WF_ID));
	conn_sta = readl(diag->sta + SRCLKEN_SUBSYS_STA(SRCLKEN_CONN_ID));

	seq_printf(s, "RC=%u central_cfg1=0x%08x\n",
		   !!(central & SRCLKEN_RC_ENABLE), central);
	seq_printf(s, "WF[%u] cfg=0x%08x req_sta=0x%08x\n",
		   SRCLKEN_WF_ID, wf_cfg, wf_sta);
	seq_printf(s, "CONN[%u] cfg=0x%08x req_sta=0x%08x\n",
		   SRCLKEN_CONN_ID, conn_cfg, conn_sta);

	return 0;
}
DEFINE_SHOW_ATTRIBUTE(mt6897_srclken);

static void mt6897_srclken_remove_debugfs(void *entry)
{
	debugfs_remove(entry);
}

static int mt6897_srclken_diag_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct resource *cfg_res, *sta_res;
	struct mt6897_srclken_diag *diag;
	struct dentry *entry;

	/* The vendor node's compatible does not identify the register layout. */
	if (!of_machine_is_compatible("mediatek,MT6897"))
		return -ENODEV;

	cfg_res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	sta_res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	if (!cfg_res || !sta_res ||
	    resource_size(cfg_res) < SRCLKEN_SUBSYS_CFG(SRCLKEN_CONN_ID) + sizeof(u32) ||
	    resource_size(sta_res) < SRCLKEN_SUBSYS_STA(SRCLKEN_CONN_ID) + sizeof(u32))
		return dev_err_probe(dev, -EINVAL, "missing or short RC registers\n");

	diag = devm_kzalloc(dev, sizeof(*diag), GFP_KERNEL);
	if (!diag)
		return -ENOMEM;

	diag->cfg = devm_ioremap_resource(dev, cfg_res);
	if (IS_ERR(diag->cfg))
		return PTR_ERR(diag->cfg);

	diag->sta = devm_ioremap_resource(dev, sta_res);
	if (IS_ERR(diag->sta))
		return PTR_ERR(diag->sta);

	entry = debugfs_create_file("mt6897-srclken", 0400, NULL, diag,
				    &mt6897_srclken_fops);
	if (IS_ERR(entry))
		return PTR_ERR(entry);

	return devm_add_action_or_reset(dev, mt6897_srclken_remove_debugfs, entry);
}

static const struct of_device_id mt6897_srclken_diag_of_match[] = {
	{ .compatible = "mediatek,srclken-rc" },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6897_srclken_diag_of_match);

/* HACK(degas): sample the stock RC before implementing clock voting. */
static struct platform_driver mt6897_srclken_diag_driver = {
	.probe = mt6897_srclken_diag_probe,
	.driver = {
		.name = "mt6897-srclken-diag",
		.of_match_table = mt6897_srclken_diag_of_match,
	},
};
module_platform_driver(mt6897_srclken_diag_driver);

MODULE_DESCRIPTION("MT6897 CONNSYS source-clock diagnostics");
MODULE_LICENSE("GPL");

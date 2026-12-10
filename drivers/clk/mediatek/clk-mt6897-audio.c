// SPDX-License-Identifier: GPL-2.0-only
/* MediaTek MT6897 peripheral gates used by the audio power domain. */

#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#include <dt-bindings/clock/mt6897-clk.h>

#include "clk-gate.h"
#include "clk-mtk.h"

static const struct mtk_gate_regs periao_audio_regs = {
	.set_ofs = 0x34,
	.clr_ofs = 0x38,
	.sta_ofs = 0x18,
};

static const struct mtk_gate periao_audio_clks[] = {
	GATE_MTK(CLK_PERAOP_AUDIO_SLV_CK, "peraop_audio_slv_ck",
		 "peri_faxi_ck", &periao_audio_regs, 0, &mtk_clk_gate_ops_setclr),
	GATE_MTK(CLK_PERAOP_AUDIO_MST_CK, "peraop_audio_mst_ck",
		 "peri_faxi_ck", &periao_audio_regs, 1, &mtk_clk_gate_ops_setclr),
	GATE_MTK(CLK_PERAOP_AUDIO_INTBUS_CK, "peraop_aud_intbusck",
		 "aud_intbus_ck", &periao_audio_regs, 2, &mtk_clk_gate_ops_setclr),
};

static int mt6897_audio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct clk_hw_onecell_data *data;
	int ret;

	/* Keep the LK indices, including the holes before the audio gates. */
	data = mtk_alloc_clk_data(CLK_PERAO_NR_CLK);
	if (!data)
		return -ENOMEM;

	ret = mtk_clk_register_gates(dev, dev->of_node, periao_audio_clks,
				     ARRAY_SIZE(periao_audio_clks), data);
	if (ret)
		goto free_data;

	ret = of_clk_add_hw_provider(dev->of_node, of_clk_hw_onecell_get, data);
	if (ret)
		goto unregister;

	platform_set_drvdata(pdev, data);
	return 0;

unregister:
	mtk_clk_unregister_gates(periao_audio_clks, ARRAY_SIZE(periao_audio_clks), data);
free_data:
	mtk_free_clk_data(data);
	return ret;
}

static void mt6897_audio_remove(struct platform_device *pdev)
{
	struct clk_hw_onecell_data *data = platform_get_drvdata(pdev);

	of_clk_del_provider(pdev->dev.of_node);
	mtk_clk_unregister_gates(periao_audio_clks, ARRAY_SIZE(periao_audio_clks), data);
	mtk_free_clk_data(data);
}

static const struct of_device_id mt6897_audio_match[] = {
	{ .compatible = "mediatek,mt6897-degas-pericfg-audio" },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6897_audio_match);

static struct platform_driver mt6897_audio_driver = {
	.probe = mt6897_audio_probe,
	.remove = mt6897_audio_remove,
	.driver = {
		.name = "clk-mt6897-audio",
		.of_match_table = mt6897_audio_match,
	},
};
module_platform_driver(mt6897_audio_driver);

MODULE_DESCRIPTION("MediaTek MT6897 audio peripheral clocks");
MODULE_LICENSE("GPL");

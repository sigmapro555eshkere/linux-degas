// SPDX-License-Identifier: GPL-2.0
/*
 * MediaTek MT6897 AFE clock control
 *
 * Copyright (c) 2021 MediaTek Inc.
 * Author: Tina Tsai <tina.tsai@mediatek.com>
 *
 * The audio gates live in the AFE's own AUDIO_TOP_CON registers and are
 * handled with the rest of the AFE, so this file only deals with the clocks
 * that come from outside.
 */

#include <linux/arm-smccc.h>
#include <linux/clk.h>
#include <linux/regmap.h>
#include <linux/soc/mediatek/mtk_sip_svc.h>

#include "mt6897-afe-clk.h"
#include "mt6897-afe-common.h"

static const char *const aud_clks[MT6897_CLK_NUM] = {
	[MT6897_CLK_AUD_INTBUS] = "top_aud_intbus",
	[MT6897_CLK_AUD_H] = "top_aud_h",
	[MT6897_CLK_AUD_1] = "top_aud_1",
	[MT6897_CLK_AUD_2] = "top_aud_2",
	[MT6897_CLK_AUD_ENG1] = "top_aud_eng1",
	[MT6897_CLK_AUD_ENG2] = "top_aud_eng2",
	[MT6897_CLK_APLL1] = "apll1",
	[MT6897_CLK_APLL2] = "apll2",
	[MT6897_CLK_APLL1_D2] = "apll1_d2",
	[MT6897_CLK_APLL2_D2] = "apll2_d2",
	[MT6897_CLK_APLL1_D4] = "apll1_d4",
	[MT6897_CLK_APLL2_D4] = "apll2_d4",
	[MT6897_CLK_26M] = "clk26m",
};

static int mt6897_afe_enable_mux(struct mtk_base_afe *afe, int mux, int parent)
{
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	int ret;

	ret = clk_prepare_enable(afe_priv->clk[mux]);
	if (ret) {
		dev_err(afe->dev, "failed to enable %s: %d\n", aud_clks[mux], ret);
		return ret;
	}

	ret = clk_set_parent(afe_priv->clk[mux], afe_priv->clk[parent]);
	if (ret) {
		dev_err(afe->dev, "failed to set %s to %s: %d\n",
			aud_clks[mux], aud_clks[parent], ret);
		clk_disable_unprepare(afe_priv->clk[mux]);
	}

	return ret;
}

/* Back on 26 MHz before the gate closes, so that the APLL can stop */
static void mt6897_afe_disable_mux(struct mtk_base_afe *afe, int mux)
{
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	int ret;

	ret = clk_set_parent(afe_priv->clk[mux], afe_priv->clk[MT6897_CLK_26M]);
	if (ret)
		dev_warn(afe->dev, "failed to set %s to 26 MHz: %d\n",
			 aud_clks[mux], ret);

	clk_disable_unprepare(afe_priv->clk[mux]);
}

int mt6897_afe_enable_clock(struct mtk_base_afe *afe)
{
	struct arm_smccc_res res;
	int ret;

	ret = mt6897_afe_enable_mux(afe, MT6897_CLK_AUD_INTBUS, MT6897_CLK_26M);
	if (ret)
		return ret;

	ret = mt6897_afe_enable_mux(afe, MT6897_CLK_AUD_H, MT6897_CLK_26M);
	if (ret) {
		mt6897_afe_disable_mux(afe, MT6897_CLK_AUD_INTBUS);
		return ret;
	}

	/* The firmware tells the SPM about the domain's sidebands */
	arm_smccc_smc(MTK_SIP_AUDIO_CONTROL, MTK_AUDIO_SMC_OP_DOMAIN_SIDEBANDS,
		      0, 0, 0, 0, 0, 0, &res);
	arm_smccc_smc(MTK_SIP_AUDIO_CONTROL, MTK_AUDIO_SMC_OP_SRAM_REQUEST,
		      0, 0, 0, 0, 0, 0, &res);

	return 0;
}

void mt6897_afe_disable_clock(struct mtk_base_afe *afe)
{
	struct arm_smccc_res res;

	arm_smccc_smc(MTK_SIP_AUDIO_CONTROL, MTK_AUDIO_SMC_OP_SRAM_RELEASE,
		      0, 0, 0, 0, 0, 0, &res);

	mt6897_afe_disable_mux(afe, MT6897_CLK_AUD_H);
	mt6897_afe_disable_mux(afe, MT6897_CLK_AUD_INTBUS);
}

void mt6897_afe_dram_request(struct mtk_base_afe *afe)
{
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	struct arm_smccc_res res;

	guard(mutex)(&afe_priv->dram_lock);

	if (!afe_priv->dram_users++)
		arm_smccc_smc(MTK_SIP_AUDIO_CONTROL, MTK_AUDIO_SMC_OP_DRAM_REQUEST,
			      0, 0, 0, 0, 0, 0, &res);
}

void mt6897_afe_dram_release(struct mtk_base_afe *afe)
{
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	struct arm_smccc_res res;

	guard(mutex)(&afe_priv->dram_lock);

	if (!--afe_priv->dram_users)
		arm_smccc_smc(MTK_SIP_AUDIO_CONTROL, MTK_AUDIO_SMC_OP_DRAM_RELEASE,
			      0, 0, 0, 0, 0, 0, &res);
}

int mt6897_apll_enable(struct mtk_base_afe *afe, int apll)
{
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	bool first = apll == MT6897_APLL1;
	int aud = first ? MT6897_CLK_AUD_1 : MT6897_CLK_AUD_2;
	int eng = first ? MT6897_CLK_AUD_ENG1 : MT6897_CLK_AUD_ENG2;
	int pll = first ? MT6897_CLK_APLL1 : MT6897_CLK_APLL2;
	int ret;

	ret = mt6897_afe_enable_mux(afe, aud, pll);
	if (ret)
		return ret;

	/* The 22.5792 or 24.576 MHz family, APLL / 4 */
	ret = mt6897_afe_enable_mux(afe, eng,
				    first ? MT6897_CLK_APLL1_D4 : MT6897_CLK_APLL2_D4);
	if (ret)
		goto err_aud;

	ret = clk_set_parent(afe_priv->clk[MT6897_CLK_AUD_H],
			     afe_priv->clk[first ? MT6897_CLK_APLL1_D2 : MT6897_CLK_APLL2_D2]);
	if (ret) {
		dev_err(afe->dev, "failed to set the audio_h parent: %d\n", ret);
		goto err_eng;
	}

	ret = clk_prepare_enable(afe_priv->clk[pll]);
	if (ret) {
		dev_err(afe->dev, "failed to enable %s: %d\n", aud_clks[pll], ret);
		goto err_h;
	}

	if (first) {
		regmap_update_bits(afe->regmap, AFE_APLL1_TUNER_CFG, 0xfff7, 0x372);
		regmap_update_bits(afe->regmap, AFE_APLL1_TUNER_CFG, 0x1, 0x1);
		regmap_update_bits(afe->regmap, AUDIO_ENGEN_CON0,
				   AUDIO_APLL1_EN_ON_MASK_SFT,
				   BIT(AUDIO_APLL1_EN_ON_SFT));
	} else {
		regmap_update_bits(afe->regmap, AFE_APLL2_TUNER_CFG, 0xfff7, 0x374);
		regmap_update_bits(afe->regmap, AFE_APLL2_TUNER_CFG, 0x1, 0x1);
		regmap_update_bits(afe->regmap, AUDIO_ENGEN_CON0,
				   AUDIO_APLL2_EN_ON_MASK_SFT,
				   BIT(AUDIO_APLL2_EN_ON_SFT));
	}

	return 0;

err_h:
	clk_set_parent(afe_priv->clk[MT6897_CLK_AUD_H],
		       afe_priv->clk[MT6897_CLK_26M]);
err_eng:
	mt6897_afe_disable_mux(afe, eng);
err_aud:
	mt6897_afe_disable_mux(afe, aud);

	return ret;
}

void mt6897_apll_disable(struct mtk_base_afe *afe, int apll)
{
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	bool first = apll == MT6897_APLL1;

	if (first) {
		regmap_update_bits(afe->regmap, AUDIO_ENGEN_CON0,
				   AUDIO_APLL1_EN_ON_MASK_SFT, 0);
		regmap_update_bits(afe->regmap, AFE_APLL1_TUNER_CFG, 0x1, 0);
	} else {
		regmap_update_bits(afe->regmap, AUDIO_ENGEN_CON0,
				   AUDIO_APLL2_EN_ON_MASK_SFT, 0);
		regmap_update_bits(afe->regmap, AFE_APLL2_TUNER_CFG, 0x1, 0);
	}

	clk_disable_unprepare(afe_priv->clk[first ? MT6897_CLK_APLL1 : MT6897_CLK_APLL2]);

	clk_set_parent(afe_priv->clk[MT6897_CLK_AUD_H],
		       afe_priv->clk[MT6897_CLK_26M]);

	mt6897_afe_disable_mux(afe, first ? MT6897_CLK_AUD_ENG1 : MT6897_CLK_AUD_ENG2);
	mt6897_afe_disable_mux(afe, first ? MT6897_CLK_AUD_1 : MT6897_CLK_AUD_2);
}

int mt6897_get_apll_by_rate(unsigned int rate)
{
	return rate % 8000 ? MT6897_APLL1 : MT6897_APLL2;
}

int mt6897_get_apll_by_name(const char *name)
{
	return strcmp(name, APLL1_W_NAME) ? MT6897_APLL2 : MT6897_APLL1;
}

int mt6897_init_clock(struct mtk_base_afe *afe)
{
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	int i;

	afe_priv->clk = devm_kcalloc(afe->dev, MT6897_CLK_NUM,
				     sizeof(*afe_priv->clk), GFP_KERNEL);
	if (!afe_priv->clk)
		return -ENOMEM;

	for (i = 0; i < MT6897_CLK_NUM; i++) {
		afe_priv->clk[i] = devm_clk_get(afe->dev, aud_clks[i]);
		if (IS_ERR(afe_priv->clk[i]))
			return dev_err_probe(afe->dev, PTR_ERR(afe_priv->clk[i]),
					     "failed to get %s\n", aud_clks[i]);
	}

	return 0;
}

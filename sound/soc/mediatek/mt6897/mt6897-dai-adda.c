// SPDX-License-Identifier: GPL-2.0
/*
 * MediaTek ALSA SoC Audio DAI ADDA control, the capture path for now
 *
 * Copyright (c) 2021 MediaTek Inc.
 * Author: Tina Tsai <tina.tsai@mediatek.com>
 */

#include <linux/delay.h>
#include <linux/regmap.h>
#include <sound/pcm_params.h>

#include "mt6897-afe-common.h"
#include "mt6897-interconnection.h"

enum {
	MTK_AFE_ADDA_UL_RATE_8K,
	MTK_AFE_ADDA_UL_RATE_16K,
	MTK_AFE_ADDA_UL_RATE_32K,
	MTK_AFE_ADDA_UL_RATE_48K,
	MTK_AFE_ADDA_UL_RATE_96K,
	MTK_AFE_ADDA_UL_RATE_192K,
};

enum {
	SUPPLY_SEQ_ADDA_AFE_ON,
	SUPPLY_SEQ_ADDA_AUD_PAD_TOP,
	SUPPLY_SEQ_ADDA_MTKAIF_CFG,
	SUPPLY_SEQ_ADDA_UL_ON,
};

/* The data of the two pins are delayed against each other by one of these */
enum {
	DELAY_DATA_MISO1,
	DELAY_DATA_MISO2,
};

#define MT6897_UL_IIR_SW	0

static int adda_ul_rate_transform(unsigned int rate)
{
	switch (rate) {
	case 8000:
		return MTK_AFE_ADDA_UL_RATE_8K;
	case 16000:
		return MTK_AFE_ADDA_UL_RATE_16K;
	case 32000:
		return MTK_AFE_ADDA_UL_RATE_32K;
	case 48000:
		return MTK_AFE_ADDA_UL_RATE_48K;
	case 96000:
		return MTK_AFE_ADDA_UL_RATE_96K;
	case 192000:
		return MTK_AFE_ADDA_UL_RATE_192K;
	default:
		return -EINVAL;
	}
}

/* 1/fs at the lowest rate, before the AFE may go down */
static int mtk_adda_ul_event(struct snd_soc_dapm_widget *w,
			     struct snd_kcontrol *kcontrol, int event)
{
	if (event == SND_SOC_DAPM_POST_PMD)
		usleep_range(125, 150);

	return 0;
}

static int mtk_adda_pad_top_event(struct snd_soc_dapm_widget *w,
				  struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_component *cmpnt = snd_soc_dapm_to_component(w->dapm);
	struct mtk_base_afe *afe = snd_soc_component_get_drvdata(cmpnt);
	struct mt6897_afe_private *afe_priv = afe->platform_priv;

	regmap_write(afe->regmap, AFE_AUD_PAD_TOP_CFG0,
		     afe_priv->mtkaif_protocol == MTKAIF_PROTOCOL_2_CLK_P2 ?
		     0xb8 : 0xb0);

	return 0;
}

static int mtk_adda_mtkaif_cfg_event(struct snd_soc_dapm_widget *w,
				     struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_component *cmpnt = snd_soc_dapm_to_component(w->dapm);
	struct mtk_base_afe *afe = snd_soc_component_get_drvdata(cmpnt);
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	int delay_data, delay_cycle;

	switch (afe_priv->mtkaif_protocol) {
	case MTKAIF_PROTOCOL_2_CLK_P2:
		regmap_write(afe->regmap, AFE_MTKAIF0_CFG0, 0x00010000);
		regmap_write(afe->regmap, AFE_MTKAIF1_CFG0, 0x00010000);

		/* The clock is inverted for the calibrated phase */
		regmap_update_bits(afe->regmap, AFE_MTKAIF0_CFG0,
				   RG_MTKAIF0_RXIF_CLKINV_MASK_SFT,
				   0x1 << RG_MTKAIF0_RXIF_CLKINV_SFT);
		regmap_update_bits(afe->regmap, AFE_MTKAIF1_CFG0,
				   RG_MTKAIF1_RXIF_CLKINV_ADC_MASK_SFT,
				   0x1 << RG_MTKAIF1_RXIF_CLKINV_ADC_SFT);

		if (afe_priv->mtkaif_chosen_phase[0] < 0 ||
		    afe_priv->mtkaif_chosen_phase[1] < 0) {
			dev_warn(afe->dev, "no calibrated MTKAIF phase\n");
			break;
		}

		/* Align the data of the two pins */
		if (afe_priv->mtkaif_phase_cycle[0] >=
		    afe_priv->mtkaif_phase_cycle[1]) {
			delay_data = DELAY_DATA_MISO1;
			delay_cycle = afe_priv->mtkaif_phase_cycle[0] -
				      afe_priv->mtkaif_phase_cycle[1];
		} else {
			delay_data = DELAY_DATA_MISO2;
			delay_cycle = afe_priv->mtkaif_phase_cycle[1] -
				      afe_priv->mtkaif_phase_cycle[0];
		}

		regmap_update_bits(afe->regmap, AFE_MTKAIF0_RX_CFG2,
				   RG_MTKAIF0_RXIF_DELAY_DATA_MASK_SFT,
				   delay_data << RG_MTKAIF0_RXIF_DELAY_DATA_SFT);
		regmap_update_bits(afe->regmap, AFE_MTKAIF0_RX_CFG2,
				   RG_MTKAIF0_RXIF_DELAY_CYCLE_MASK_SFT,
				   delay_cycle << RG_MTKAIF0_RXIF_DELAY_CYCLE_SFT);
		break;
	case MTKAIF_PROTOCOL_2:
		regmap_write(afe->regmap, AFE_MTKAIF0_CFG0, 0x00010000);
		regmap_write(afe->regmap, AFE_MTKAIF1_CFG0, 0x00010000);
		break;
	default:
		regmap_write(afe->regmap, AFE_MTKAIF0_CFG0, 0x0);
		regmap_write(afe->regmap, AFE_MTKAIF1_CFG0, 0x0);
		break;
	}

	return 0;
}

static const struct snd_soc_dapm_widget mtk_dai_adda_widgets[] = {
	SND_SOC_DAPM_SUPPLY_S("ADDA Enable", SUPPLY_SEQ_ADDA_AFE_ON,
			      AUDIO_ENGEN_CON0, AUDIO_F3P25M_EN_ON_SFT, 0,
			      NULL, 0),
	SND_SOC_DAPM_SUPPLY_S("ADDA Capture Enable", SUPPLY_SEQ_ADDA_UL_ON,
			      AFE_ADDA_UL0_SRC_CON0, UL_SRC_ON_TMP_CTL_SFT, 0,
			      mtk_adda_ul_event, SND_SOC_DAPM_POST_PMD),
	SND_SOC_DAPM_SUPPLY_S("AUD_PAD_TOP", SUPPLY_SEQ_ADDA_AUD_PAD_TOP,
			      AFE_AUD_PAD_TOP_CFG0, RG_RX_FIFO_ON_SFT, 0,
			      mtk_adda_pad_top_event, SND_SOC_DAPM_PRE_PMU),
	SND_SOC_DAPM_SUPPLY_S("ADDA_MTKAIF_CFG", SUPPLY_SEQ_ADDA_MTKAIF_CFG,
			      SND_SOC_NOPM, 0, 0,
			      mtk_adda_mtkaif_cfg_event, SND_SOC_DAPM_PRE_PMU),
};

static const struct snd_soc_dapm_route mtk_dai_adda_routes[] = {
	{"ADDA Capture", NULL, "ADDA Enable"},
	{"ADDA Capture", NULL, "ADDA Capture Enable"},
	{"ADDA Capture", NULL, "AUD_PAD_TOP"},
	{"ADDA Capture", NULL, "ADDA_MTKAIF_CFG"},
};

static int mtk_dai_adda_hw_params(struct snd_pcm_substream *substream,
				  struct snd_pcm_hw_params *params,
				  struct snd_soc_dai *dai)
{
	struct mtk_base_afe *afe = snd_soc_dai_get_drvdata(dai);
	int voice_mode = adda_ul_rate_transform(params_rate(params));
	unsigned int ul_src_con0;

	if (voice_mode < 0) {
		dev_err(afe->dev, "unsupported rate %u\n", params_rate(params));
		return voice_mode;
	}

	ul_src_con0 = (voice_mode & 0x7) << 17;
	ul_src_con0 |= 1 << UL_IIR_ON_TMP_CTL_SFT;
	ul_src_con0 |= (MT6897_UL_IIR_SW << UL_IIRMODE_CTL_SFT) & UL_IIRMODE_CTL_MASK_SFT;

	/* A high pass at 35 Hz, for 48 kHz */
	regmap_write(afe->regmap, AFE_ADDA_UL0_IIR_COEF_02_01, 0x00000000);
	regmap_write(afe->regmap, AFE_ADDA_UL0_IIR_COEF_04_03, 0x00003fb8);
	regmap_write(afe->regmap, AFE_ADDA_UL0_IIR_COEF_06_05, 0x3fb80000);
	regmap_write(afe->regmap, AFE_ADDA_UL0_IIR_COEF_08_07, 0x3fb80000);
	regmap_write(afe->regmap, AFE_ADDA_UL0_IIR_COEF_10_09, 0x0000c048);

	regmap_update_bits(afe->regmap, AFE_ADDA_UL0_SRC_CON0,
			   ~(u32)(1 << UL_SRC_ON_TMP_CTL_SFT), ul_src_con0);

	/* The data on the link comes from analog microphones */
	regmap_update_bits(afe->regmap, AFE_MTKAIF0_RX_CFG0, 0x1, 0x0);

	return 0;
}

static const struct snd_soc_dai_ops mtk_dai_adda_ops = {
	.hw_params = mtk_dai_adda_hw_params,
};

#define MTK_ADDA_CAPTURE_RATES (SNDRV_PCM_RATE_8000 |\
				SNDRV_PCM_RATE_16000 |\
				SNDRV_PCM_RATE_32000 |\
				SNDRV_PCM_RATE_48000 |\
				SNDRV_PCM_RATE_96000 |\
				SNDRV_PCM_RATE_192000)

#define MTK_ADDA_FORMATS (SNDRV_PCM_FMTBIT_S16_LE |\
			  SNDRV_PCM_FMTBIT_S24_LE |\
			  SNDRV_PCM_FMTBIT_S32_LE)

static struct snd_soc_dai_driver mtk_dai_adda_driver[] = {
	{
		.name = "ADDA",
		.id = MT6897_DAI_ADDA,
		.capture = {
			.stream_name = "ADDA Capture",
			.channels_min = 1,
			.channels_max = 2,
			.rates = MTK_ADDA_CAPTURE_RATES,
			.formats = MTK_ADDA_FORMATS,
		},
		.ops = &mtk_dai_adda_ops,
	},
};

int mt6897_dai_adda_register(struct mtk_base_afe *afe)
{
	struct mtk_base_afe_dai *dai;

	dai = devm_kzalloc(afe->dev, sizeof(*dai), GFP_KERNEL);
	if (!dai)
		return -ENOMEM;

	dai->dai_drivers = mtk_dai_adda_driver;
	dai->num_dai_drivers = ARRAY_SIZE(mtk_dai_adda_driver);
	dai->dapm_widgets = mtk_dai_adda_widgets;
	dai->num_dapm_widgets = ARRAY_SIZE(mtk_dai_adda_widgets);
	dai->dapm_routes = mtk_dai_adda_routes;
	dai->num_dapm_routes = ARRAY_SIZE(mtk_dai_adda_routes);

	list_add(&dai->list, &afe->sub_dais);

	return 0;
}

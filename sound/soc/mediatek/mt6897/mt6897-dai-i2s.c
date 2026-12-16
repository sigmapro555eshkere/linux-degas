// SPDX-License-Identifier: GPL-2.0
/*
 * MediaTek MT6897 ALSA SoC audio I2S (ETDM) control
 *
 * Copyright (c) 2021 MediaTek Inc.
 * Author: Tina Tsai <tina.tsai@mediatek.com>
 *
 * Only ETDM 4 for now, the TDM link of the smart amplifiers. ETDM_OUT4 makes
 * the clocks, which leave on the I2SIN4 pads, and ETDM_IN4 follows it.
 */

#include <linux/bitops.h>
#include <linux/regmap.h>
#include <sound/pcm_params.h>

#include "mt6897-afe-clk.h"
#include "mt6897-afe-common.h"
#include "mt6897-interconnection.h"
#include "../common/mtk-afe-fe-dai.h"

enum {
	ETDM_CLK_SOURCE_H26M,
	ETDM_CLK_SOURCE_APLL,
};

enum {
	ETDM_RELATCH_SEL_H26M,
	ETDM_RELATCH_SEL_APLL,
};

enum {
	ETDM_RATE_8K,
	ETDM_RATE_12K,
	ETDM_RATE_16K,
	ETDM_RATE_24K,
	ETDM_RATE_32K,
	ETDM_RATE_48K,
	ETDM_RATE_64K,
	ETDM_RATE_96K,
	ETDM_RATE_128K,
	ETDM_RATE_192K,
	ETDM_RATE_11025 = 16,
	ETDM_RATE_22050,
	ETDM_RATE_44100,
	ETDM_RATE_88200,
	ETDM_RATE_176400,
};

enum {
	ETDM_CONN_8K,
	ETDM_CONN_11K,
	ETDM_CONN_12K,
	ETDM_CONN_16K = 4,
	ETDM_CONN_22K,
	ETDM_CONN_24K,
	ETDM_CONN_32K = 8,
	ETDM_CONN_44K,
	ETDM_CONN_48K,
	ETDM_CONN_88K = 13,
	ETDM_CONN_96K,
	ETDM_CONN_176K = 17,
	ETDM_CONN_192K,
};

enum {
	ETDM_WLEN_16_BIT = 0xf,
	ETDM_WLEN_32_BIT = 0x1f,
};

enum {
	ETDM_SLAVE_SEL_ETDMOUT0_MASTER = 8,
	ETDM_SLAVE_SEL_ETDMIN4_MASTER = 0,
	ETDM_SLAVE_SEL_ETDMOUT4_MASTER = 8,
};

enum {
	MTK_DAI_ETDM_FORMAT_I2S,
	MTK_DAI_ETDM_FORMAT_LJ,
	MTK_DAI_ETDM_FORMAT_RJ,
	MTK_DAI_ETDM_FORMAT_EIAJ,
	MTK_DAI_ETDM_FORMAT_DSPA,
	MTK_DAI_ETDM_FORMAT_DSPB,
};

struct mtk_afe_i2s_priv {
	unsigned int rate;
	unsigned int format;
};

static unsigned int get_etdm_wlen(snd_pcm_format_t format)
{
	return snd_pcm_format_physical_width(format) < 16 ?
		ETDM_WLEN_16_BIT : ETDM_WLEN_32_BIT;
}

static unsigned int get_etdm_lrck_width(snd_pcm_format_t format)
{
	return snd_pcm_format_physical_width(format) - 1;
}

static int get_etdm_rate(unsigned int rate)
{
	switch (rate) {
	case 8000:
		return ETDM_RATE_8K;
	case 11025:
		return ETDM_RATE_11025;
	case 12000:
		return ETDM_RATE_12K;
	case 16000:
		return ETDM_RATE_16K;
	case 22050:
		return ETDM_RATE_22050;
	case 24000:
		return ETDM_RATE_24K;
	case 32000:
		return ETDM_RATE_32K;
	case 44100:
		return ETDM_RATE_44100;
	case 48000:
		return ETDM_RATE_48K;
	case 88200:
		return ETDM_RATE_88200;
	case 96000:
		return ETDM_RATE_96K;
	case 176400:
		return ETDM_RATE_176400;
	case 192000:
		return ETDM_RATE_192K;
	default:
		return -EINVAL;
	}
}

static int get_etdm_conn_rate(unsigned int rate)
{
	switch (rate) {
	case 8000:
		return ETDM_CONN_8K;
	case 11025:
		return ETDM_CONN_11K;
	case 12000:
		return ETDM_CONN_12K;
	case 16000:
		return ETDM_CONN_16K;
	case 22050:
		return ETDM_CONN_22K;
	case 24000:
		return ETDM_CONN_24K;
	case 32000:
		return ETDM_CONN_32K;
	case 44100:
		return ETDM_CONN_44K;
	case 48000:
		return ETDM_CONN_48K;
	case 88200:
		return ETDM_CONN_88K;
	case 96000:
		return ETDM_CONN_96K;
	case 176400:
		return ETDM_CONN_176K;
	case 192000:
		return ETDM_CONN_192K;
	default:
		return -EINVAL;
	}
}

static struct mtk_afe_i2s_priv *get_i2s_priv(struct mtk_base_afe *afe, int id)
{
	struct mt6897_afe_private *afe_priv = afe->platform_priv;

	return afe_priv->dai_priv[id];
}

/* A loopback from ETDM_OUT4 to ETDM_IN4 checks the TDM frames without a codec */
static const char *const i2sin4_loopback_text[] = { "Off", "ETDMOUT4" };
static const u32 i2sin4_loopback_values[] = { 0, 8 };

static SOC_VALUE_ENUM_SINGLE_DECL(i2sin4_loopback_enum, ETDM_4_7_COWORK_CON1,
				  ETDM_IN4_SDATA0_SEL_SFT, ETDM_IN4_SDATA0_SEL_MASK,
				  i2sin4_loopback_text, i2sin4_loopback_values);

static const struct snd_kcontrol_new mtk_dai_i2s_controls[] = {
	SOC_ENUM("I2SIN4 Loopback", i2sin4_loopback_enum),
};

static const struct snd_kcontrol_new mtk_i2sout0_ch1_mix[] = {
	SOC_DAPM_SINGLE_AUTODISABLE("DL0_CH1", AFE_CONN108_1, I_DL0_CH1, 1, 0),
	SOC_DAPM_SINGLE_AUTODISABLE("PCM_1_CAP_CH1", AFE_CONN108_4, I_PCM_1_CAP_CH1, 1, 0),
};

static const struct snd_kcontrol_new mtk_i2sout0_ch2_mix[] = {
	SOC_DAPM_SINGLE_AUTODISABLE("DL0_CH2", AFE_CONN109_1, I_DL0_CH2, 1, 0),
	SOC_DAPM_SINGLE_AUTODISABLE("PCM_1_CAP_CH1", AFE_CONN109_4, I_PCM_1_CAP_CH1, 1, 0),
};

/*
 * The stereo memifs can reach any slot, so that the speakers can be laid out
 * from the interconnect alone.
 */
#define MTK_I2SOUT4_MIX(_n, _reg) \
static const struct snd_kcontrol_new mtk_i2sout4_ch##_n##_mix[] = { \
	SOC_DAPM_SINGLE_AUTODISABLE("DL0_CH1", _reg, I_DL0_CH1, 1, 0), \
	SOC_DAPM_SINGLE_AUTODISABLE("DL0_CH2", _reg, I_DL0_CH2, 1, 0), \
	SOC_DAPM_SINGLE_AUTODISABLE("DL1_CH1", _reg, I_DL1_CH1, 1, 0), \
	SOC_DAPM_SINGLE_AUTODISABLE("DL1_CH2", _reg, I_DL1_CH2, 1, 0), \
	SOC_DAPM_SINGLE_AUTODISABLE("DL2_CH1", _reg, I_DL2_CH1, 1, 0), \
	SOC_DAPM_SINGLE_AUTODISABLE("DL2_CH2", _reg, I_DL2_CH2, 1, 0), \
}

MTK_I2SOUT4_MIX(1, AFE_CONN116_1);
MTK_I2SOUT4_MIX(2, AFE_CONN117_1);
MTK_I2SOUT4_MIX(3, AFE_CONN118_1);
MTK_I2SOUT4_MIX(4, AFE_CONN119_1);

enum {
	SUPPLY_SEQ_APLL,
	SUPPLY_SEQ_I2S_EN,
};

static int mtk_apll_event(struct snd_soc_dapm_widget *w,
			  struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_component *cmpnt = snd_soc_dapm_to_component(w->dapm);
	struct mtk_base_afe *afe = snd_soc_component_get_drvdata(cmpnt);
	int apll = mt6897_get_apll_by_name(w->name);

	switch (event) {
	case SND_SOC_DAPM_PRE_PMU:
		return mt6897_apll_enable(afe, apll);
	case SND_SOC_DAPM_POST_PMD:
		mt6897_apll_disable(afe, apll);
		return 0;
	default:
		return 0;
	}
}

static const struct snd_soc_dapm_widget mtk_dai_i2s_widgets[] = {
	SND_SOC_DAPM_MIXER("I2SOUT0_CH1", SND_SOC_NOPM, 0, 0,
			   mtk_i2sout0_ch1_mix, ARRAY_SIZE(mtk_i2sout0_ch1_mix)),
	SND_SOC_DAPM_MIXER("I2SOUT0_CH2", SND_SOC_NOPM, 0, 0,
			   mtk_i2sout0_ch2_mix, ARRAY_SIZE(mtk_i2sout0_ch2_mix)),
	SND_SOC_DAPM_SUPPLY_S("I2SOUT0_EN", SUPPLY_SEQ_I2S_EN,
			      ETDM_OUT0_CON0, OUT_REG_ETDM_OUT_EN_SFT, 0, NULL, 0),
	SND_SOC_DAPM_SUPPLY_S("I2SIN0_EN", SUPPLY_SEQ_I2S_EN,
			      ETDM_IN0_CON0, REG_ETDM_IN_EN_SFT, 0, NULL, 0),
	SND_SOC_DAPM_MIXER("I2SOUT4_CH1", SND_SOC_NOPM, 0, 0,
			   mtk_i2sout4_ch1_mix, ARRAY_SIZE(mtk_i2sout4_ch1_mix)),
	SND_SOC_DAPM_MIXER("I2SOUT4_CH2", SND_SOC_NOPM, 0, 0,
			   mtk_i2sout4_ch2_mix, ARRAY_SIZE(mtk_i2sout4_ch2_mix)),
	SND_SOC_DAPM_MIXER("I2SOUT4_CH3", SND_SOC_NOPM, 0, 0,
			   mtk_i2sout4_ch3_mix, ARRAY_SIZE(mtk_i2sout4_ch3_mix)),
	SND_SOC_DAPM_MIXER("I2SOUT4_CH4", SND_SOC_NOPM, 0, 0,
			   mtk_i2sout4_ch4_mix, ARRAY_SIZE(mtk_i2sout4_ch4_mix)),

	SND_SOC_DAPM_SUPPLY_S("I2SIN4_EN", SUPPLY_SEQ_I2S_EN,
			      ETDM_IN4_CON0, REG_ETDM_IN_EN_SFT, 0, NULL, 0),
	SND_SOC_DAPM_SUPPLY_S("I2SOUT4_EN", SUPPLY_SEQ_I2S_EN,
			      ETDM_OUT4_CON0, OUT_REG_ETDM_OUT_EN_SFT, 0, NULL, 0),

	SND_SOC_DAPM_SUPPLY_S(APLL1_W_NAME, SUPPLY_SEQ_APLL, SND_SOC_NOPM, 0, 0,
			      mtk_apll_event,
			      SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMD),
	SND_SOC_DAPM_SUPPLY_S(APLL2_W_NAME, SUPPLY_SEQ_APLL, SND_SOC_NOPM, 0, 0,
			      mtk_apll_event,
			      SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMD),
};

static int mtk_afe_i2s_apll_connect(struct snd_soc_dapm_widget *source,
				    struct snd_soc_dapm_widget *sink)
{
	struct snd_soc_component *cmpnt = snd_soc_dapm_to_component(sink->dapm);
	struct mtk_base_afe *afe = snd_soc_component_get_drvdata(cmpnt);
	struct mtk_afe_i2s_priv *i2s_priv = get_i2s_priv(afe, MT6897_DAI_I2S_OUT4);

	return mt6897_get_apll_by_rate(i2s_priv->rate) ==
	       mt6897_get_apll_by_name(source->name);
}

static const struct snd_soc_dapm_route mtk_dai_i2s_routes[] = {
	{"I2SOUT0", NULL, "I2SOUT0_CH1"},
	{"I2SOUT0", NULL, "I2SOUT0_CH2"},
	{"I2SOUT0_CH1", "DL0_CH1", "DL0"},
	{"I2SOUT0_CH2", "DL0_CH2", "DL0"},
	{"I2SOUT0_CH1", "PCM_1_CAP_CH1", "Hostless Speech DL"},
	{"I2SOUT0_CH2", "PCM_1_CAP_CH1", "Hostless Speech DL"},
	{"I2SOUT0", NULL, "I2SOUT0_EN"},
	{"I2SOUT0", NULL, "I2SIN0_EN"},
	{"I2SOUT0", NULL, APLL2_W_NAME},
	{"I2SOUT4", NULL, "I2SOUT4_CH1"},
	{"I2SOUT4_CH1", "DL0_CH1", "DL0"},
	{"I2SOUT4_CH1", "DL0_CH2", "DL0"},
	{"I2SOUT4_CH1", "DL1_CH1", "DL1"},
	{"I2SOUT4_CH1", "DL1_CH2", "DL1"},
	{"I2SOUT4_CH1", "DL2_CH1", "DL2"},
	{"I2SOUT4_CH1", "DL2_CH2", "DL2"},

	{"I2SOUT4", NULL, "I2SOUT4_CH2"},
	{"I2SOUT4_CH2", "DL0_CH1", "DL0"},
	{"I2SOUT4_CH2", "DL0_CH2", "DL0"},
	{"I2SOUT4_CH2", "DL1_CH1", "DL1"},
	{"I2SOUT4_CH2", "DL1_CH2", "DL1"},
	{"I2SOUT4_CH2", "DL2_CH1", "DL2"},
	{"I2SOUT4_CH2", "DL2_CH2", "DL2"},

	{"I2SOUT4", NULL, "I2SOUT4_CH3"},
	{"I2SOUT4_CH3", "DL0_CH1", "DL0"},
	{"I2SOUT4_CH3", "DL0_CH2", "DL0"},
	{"I2SOUT4_CH3", "DL1_CH1", "DL1"},
	{"I2SOUT4_CH3", "DL1_CH2", "DL1"},
	{"I2SOUT4_CH3", "DL2_CH1", "DL2"},
	{"I2SOUT4_CH3", "DL2_CH2", "DL2"},

	{"I2SOUT4", NULL, "I2SOUT4_CH4"},
	{"I2SOUT4_CH4", "DL0_CH1", "DL0"},
	{"I2SOUT4_CH4", "DL0_CH2", "DL0"},
	{"I2SOUT4_CH4", "DL1_CH1", "DL1"},
	{"I2SOUT4_CH4", "DL1_CH2", "DL1"},
	{"I2SOUT4_CH4", "DL2_CH1", "DL2"},
	{"I2SOUT4_CH4", "DL2_CH2", "DL2"},

	/* One clock domain, whichever direction is in use */
	{"I2SOUT4", NULL, "I2SOUT4_EN"},
	{"I2SOUT4", NULL, "I2SIN4_EN"},
	{"I2SIN4", NULL, "I2SOUT4_EN"},
	{"I2SIN4", NULL, "I2SIN4_EN"},

	{"I2SOUT4", NULL, APLL1_W_NAME, mtk_afe_i2s_apll_connect},
	{"I2SOUT4", NULL, APLL2_W_NAME, mtk_afe_i2s_apll_connect},
	{"I2SIN4", NULL, APLL1_W_NAME, mtk_afe_i2s_apll_connect},
	{"I2SIN4", NULL, APLL2_W_NAME, mtk_afe_i2s_apll_connect},
};

static void mtk_dai_etdm4_config(struct mtk_base_afe *afe,
				 struct mtk_afe_i2s_priv *i2s_priv,
				 unsigned int rate_reg, unsigned int conn_rate,
				 snd_pcm_format_t format, unsigned int channels)
{
	struct regmap *map = afe->regmap;
	unsigned int cowork;

	/* The data of the internal loopback does not go through the pads */
	regmap_read(map, ETDM_4_7_COWORK_CON1, &cowork);

	/* ETDM_IN4 follows the clocks of ETDM_OUT4 */
	regmap_update_bits(map, ETDM_IN4_CON1, REG_INITIAL_COUNT_MASK_SFT,
			   0x5 << REG_INITIAL_COUNT_SFT);
	/* 3: pad top, 5: no pad top */
	regmap_update_bits(map, ETDM_IN4_CON1, REG_INITIAL_POINT_MASK_SFT,
			   (cowork & ETDM_IN4_SDATA0_SEL_MASK ? 0x5 : 0x3) <<
			   REG_INITIAL_POINT_SFT);
	regmap_update_bits(map, ETDM_IN4_CON1, REG_LRCK_RESET_MASK_SFT,
			   0x1 << REG_LRCK_RESET_SFT);
	regmap_update_bits(map, ETDM_IN4_CON2, REG_CLOCK_SOURCE_SEL_MASK_SFT,
			   ETDM_CLK_SOURCE_APLL << REG_CLOCK_SOURCE_SEL_SFT);
	/* 0: manual, 1: auto */
	regmap_update_bits(map, ETDM_IN4_CON2, REG_CK_EN_SEL_AUTO_MASK_SFT,
			   0x1 << REG_CK_EN_SEL_AUTO_SFT);
	regmap_update_bits(map, ETDM_IN4_CON2, REG_MULTI_IP_MODE_MASK_SFT, 0);
	regmap_update_bits(map, ETDM_IN4_CON3, REG_FS_TIMING_SEL_MASK_SFT,
			   rate_reg << REG_FS_TIMING_SEL_SFT);
	regmap_update_bits(map, ETDM_IN4_CON4, REG_RELATCH_1X_EN_SEL_MASK_SFT,
			   conn_rate << REG_RELATCH_1X_EN_SEL_SFT);
	regmap_update_bits(map, ETDM_IN4_CON8, REG_ETDM_USE_AFIFO_MASK_SFT, 0);
	regmap_update_bits(map, ETDM_IN4_CON8, REG_AFIFO_MODE_MASK_SFT, 0);
	regmap_update_bits(map, ETDM_IN4_CON9, REG_ALMOST_END_CH_COUNT_MASK_SFT, 0);
	regmap_update_bits(map, ETDM_IN4_CON9, REG_ALMOST_END_BIT_COUNT_MASK_SFT, 0);
	regmap_update_bits(map, ETDM_IN4_CON9, REG_OUT2LATCH_TIME_MASK_SFT,
			   0x6 << REG_OUT2LATCH_TIME_SFT);
	regmap_update_bits(map, ETDM_IN4_CON0, REG_FMT_MASK_SFT,
			   i2s_priv->format << REG_FMT_SFT);
	regmap_update_bits(map, ETDM_IN4_CON0, REG_RELATCH_1X_EN_DOMAIN_SEL_MASK_SFT,
			   ETDM_RELATCH_SEL_APLL << REG_RELATCH_1X_EN_DOMAIN_SEL_SFT);
	regmap_update_bits(map, ETDM_IN4_CON0, REG_BIT_LENGTH_MASK_SFT,
			   get_etdm_lrck_width(format) << REG_BIT_LENGTH_SFT);
	regmap_update_bits(map, ETDM_IN4_CON0, REG_WORD_LENGTH_MASK_SFT,
			   get_etdm_wlen(format) << REG_WORD_LENGTH_SFT);
	regmap_update_bits(map, ETDM_IN4_CON0, REG_CH_NUM_MASK_SFT,
			   (channels - 1) << REG_CH_NUM_SFT);
	regmap_update_bits(map, ETDM_IN4_CON0, REG_SYNC_MODE_MASK_SFT,
			   0x1 << REG_SYNC_MODE_SFT);
	regmap_update_bits(map, ETDM_4_7_COWORK_CON0, ETDM_IN4_SLAVE_SEL_MASK_SFT,
			   ETDM_SLAVE_SEL_ETDMOUT4_MASTER << ETDM_IN4_SLAVE_SEL_SFT);

	/* ETDM_OUT4 is the master */
	regmap_update_bits(map, ETDM_OUT4_CON1, OUT_REG_INITIAL_COUNT_MASK_SFT,
			   0x5 << OUT_REG_INITIAL_COUNT_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON1, OUT_REG_INITIAL_POINT_MASK_SFT,
			   0x6 << OUT_REG_INITIAL_POINT_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON1, OUT_REG_LRCK_RESET_MASK_SFT,
			   0x1 << OUT_REG_LRCK_RESET_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON4, OUT_REG_FS_TIMING_SEL_MASK_SFT,
			   rate_reg << OUT_REG_FS_TIMING_SEL_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON4, OUT_REG_CLOCK_SOURCE_SEL_MASK_SFT,
			   ETDM_CLK_SOURCE_APLL << OUT_REG_CLOCK_SOURCE_SEL_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON4, OUT_REG_RELATCH_EN_SEL_MASK_SFT,
			   conn_rate << OUT_REG_RELATCH_EN_SEL_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON0, OUT_REG_FMT_MASK_SFT,
			   i2s_priv->format << OUT_REG_FMT_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON0, OUT_REG_RELATCH_DOMAIN_SEL_MASK_SFT,
			   ETDM_RELATCH_SEL_APLL << OUT_REG_RELATCH_DOMAIN_SEL_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON0, OUT_REG_BIT_LENGTH_MASK_SFT,
			   get_etdm_lrck_width(format) << OUT_REG_BIT_LENGTH_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON0, OUT_REG_WORD_LENGTH_MASK_SFT,
			   get_etdm_wlen(format) << OUT_REG_WORD_LENGTH_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON0, OUT_REG_CH_NUM_MASK_SFT,
			   (channels - 1) << OUT_REG_CH_NUM_SFT);
	regmap_update_bits(map, ETDM_OUT4_CON0, OUT_REG_SYNC_MODE_MASK_SFT, 0);
	regmap_update_bits(map, ETDM_4_7_COWORK_CON0, ETDM_OUT4_SLAVE_SEL_MASK_SFT,
			   ETDM_SLAVE_SEL_ETDMIN4_MASTER << ETDM_OUT4_SLAVE_SEL_SFT);
}

static int mt6897_i2sout0_hw_params(struct mtk_base_afe *afe,
				   const struct snd_pcm_hw_params *params)
{
	unsigned int rate = params_rate(params);
	snd_pcm_format_t format = params_format(params);
	int ret;

	if (rate != 48000 || params_channels(params) != 2)
		return -EINVAL;

	/* The I2SIN0 pads carry the clocks from the paired output. */
	regmap_update_bits(afe->regmap, ETDM_IN0_CON1,
			   REG_INITIAL_COUNT_MASK_SFT | REG_INITIAL_POINT_MASK_SFT |
			   REG_LRCK_RESET_MASK_SFT,
			   (5 << REG_INITIAL_COUNT_SFT) | (5 << REG_INITIAL_POINT_SFT) |
			   BIT(REG_LRCK_RESET_SFT));
	regmap_update_bits(afe->regmap, ETDM_IN0_CON2,
			   REG_CLOCK_SOURCE_SEL_MASK_SFT | REG_CK_EN_SEL_AUTO_MASK_SFT,
			   (ETDM_CLK_SOURCE_APLL << REG_CLOCK_SOURCE_SEL_SFT) |
			   BIT(REG_CK_EN_SEL_AUTO_SFT));
	regmap_update_bits(afe->regmap, ETDM_IN0_CON3, REG_FS_TIMING_SEL_MASK_SFT,
			   ETDM_RATE_48K << REG_FS_TIMING_SEL_SFT);
	regmap_update_bits(afe->regmap, ETDM_IN0_CON4, REG_RELATCH_1X_EN_SEL_MASK_SFT,
			   ETDM_CONN_48K << REG_RELATCH_1X_EN_SEL_SFT);
	regmap_update_bits(afe->regmap, ETDM_IN0_CON0,
			   REG_FMT_MASK_SFT | REG_RELATCH_1X_EN_DOMAIN_SEL_MASK_SFT |
			   REG_BIT_LENGTH_MASK_SFT | REG_WORD_LENGTH_MASK_SFT |
			   REG_CH_NUM_MASK_SFT | REG_SYNC_MODE_MASK_SFT,
			   (ETDM_RELATCH_SEL_APLL << REG_RELATCH_1X_EN_DOMAIN_SEL_SFT) |
			   (get_etdm_lrck_width(format) << REG_BIT_LENGTH_SFT) |
			   (get_etdm_wlen(format) << REG_WORD_LENGTH_SFT) |
			   BIT(REG_CH_NUM_SFT) | BIT(REG_SYNC_MODE_SFT));

	ret = regmap_update_bits(afe->regmap, ETDM_OUT0_CON1,
				 OUT_REG_INITIAL_COUNT_MASK_SFT |
				 OUT_REG_INITIAL_POINT_MASK_SFT |
				 OUT_REG_LRCK_RESET_MASK_SFT,
				 (5 << OUT_REG_INITIAL_COUNT_SFT) |
				 (6 << OUT_REG_INITIAL_POINT_SFT) |
				 BIT(OUT_REG_LRCK_RESET_SFT));
	if (ret)
		return ret;

	ret = regmap_update_bits(afe->regmap, ETDM_OUT0_CON4,
				 OUT_REG_FS_TIMING_SEL_MASK_SFT |
				 OUT_REG_CLOCK_SOURCE_SEL_MASK_SFT |
				 OUT_REG_RELATCH_EN_SEL_MASK_SFT,
				 (ETDM_RATE_48K << OUT_REG_FS_TIMING_SEL_SFT) |
				 (ETDM_CLK_SOURCE_APLL << OUT_REG_CLOCK_SOURCE_SEL_SFT) |
				 (ETDM_CONN_48K << OUT_REG_RELATCH_EN_SEL_SFT));
	if (ret)
		return ret;

	ret = regmap_update_bits(afe->regmap, ETDM_0_3_COWORK_CON0,
				 ETDM_OUT0_SLAVE_SEL_MASK_SFT | ETDM_IN0_SLAVE_SEL_MASK_SFT,
				 ETDM_SLAVE_SEL_ETDMOUT0_MASTER << ETDM_IN0_SLAVE_SEL_SFT);
	if (ret)
		return ret;

	return regmap_update_bits(afe->regmap, ETDM_OUT0_CON0,
				  OUT_REG_FMT_MASK_SFT | OUT_REG_RELATCH_DOMAIN_SEL_MASK_SFT |
				  OUT_REG_BIT_LENGTH_MASK_SFT | OUT_REG_WORD_LENGTH_MASK_SFT |
				  OUT_REG_CH_NUM_MASK_SFT | OUT_REG_SYNC_MODE_MASK_SFT,
				  (MTK_DAI_ETDM_FORMAT_I2S << OUT_REG_FMT_SFT) |
				  (ETDM_RELATCH_SEL_APLL << OUT_REG_RELATCH_DOMAIN_SEL_SFT) |
				  (get_etdm_lrck_width(format) << OUT_REG_BIT_LENGTH_SFT) |
				  (get_etdm_wlen(format) << OUT_REG_WORD_LENGTH_SFT) |
				  BIT(OUT_REG_CH_NUM_SFT));
}

static int mtk_dai_i2s_hw_params(struct snd_pcm_substream *substream,
				 struct snd_pcm_hw_params *params,
				 struct snd_soc_dai *dai)
{
	struct mtk_base_afe *afe = snd_soc_dai_get_drvdata(dai);
	struct mtk_afe_i2s_priv *i2s_priv = get_i2s_priv(afe, MT6897_DAI_I2S_OUT4);
	unsigned int rate = params_rate(params);
	int rate_reg = get_etdm_rate(rate);
	int conn_rate = get_etdm_conn_rate(rate);

	if (dai->id == MT6897_DAI_I2S_OUT0)
		return mt6897_i2sout0_hw_params(afe, params);

	if (rate_reg < 0 || conn_rate < 0) {
		dev_err(afe->dev, "unsupported rate %u\n", rate);
		return -EINVAL;
	}

	i2s_priv->rate = rate;
	mtk_dai_etdm4_config(afe, i2s_priv, rate_reg, conn_rate,
			     params_format(params), params_channels(params));

	return 0;
}

static int mtk_dai_i2s_set_fmt(struct snd_soc_dai *dai, unsigned int fmt)
{
	struct mtk_base_afe *afe = snd_soc_dai_get_drvdata(dai);
	struct mtk_afe_i2s_priv *i2s_priv = get_i2s_priv(afe, MT6897_DAI_I2S_OUT4);

	if (dai->id == MT6897_DAI_I2S_OUT0)
		return (fmt & SND_SOC_DAIFMT_FORMAT_MASK) == SND_SOC_DAIFMT_I2S ?
			0 : -EINVAL;

	switch (fmt & SND_SOC_DAIFMT_FORMAT_MASK) {
	case SND_SOC_DAIFMT_I2S:
		i2s_priv->format = MTK_DAI_ETDM_FORMAT_I2S;
		break;
	case SND_SOC_DAIFMT_LEFT_J:
		i2s_priv->format = MTK_DAI_ETDM_FORMAT_LJ;
		break;
	case SND_SOC_DAIFMT_RIGHT_J:
		i2s_priv->format = MTK_DAI_ETDM_FORMAT_RJ;
		break;
	case SND_SOC_DAIFMT_DSP_A:
		i2s_priv->format = MTK_DAI_ETDM_FORMAT_DSPA;
		break;
	case SND_SOC_DAIFMT_DSP_B:
		i2s_priv->format = MTK_DAI_ETDM_FORMAT_DSPB;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static const struct snd_soc_dai_ops mtk_dai_i2s_ops = {
	.hw_params = mtk_dai_i2s_hw_params,
	.set_fmt = mtk_dai_i2s_set_fmt,
};

#define MTK_ETDM_RATES SNDRV_PCM_RATE_8000_192000
#define MTK_ETDM_FORMATS (SNDRV_PCM_FMTBIT_S16_LE |\
			  SNDRV_PCM_FMTBIT_S24_LE |\
			  SNDRV_PCM_FMTBIT_S32_LE)

#define MT6897_I2S_DAI(_name, _id, _max_ch, _dir) \
{ \
	.name = #_name, \
	.id = _id, \
	._dir = { \
		.stream_name = #_name, \
		.channels_min = 1, \
		.channels_max = _max_ch, \
		.rates = MTK_ETDM_RATES, \
		.formats = MTK_ETDM_FORMATS, \
	}, \
	.ops = &mtk_dai_i2s_ops, \
}

static struct snd_soc_dai_driver mtk_dai_i2s_driver[] = {
	MT6897_I2S_DAI(I2SOUT0, MT6897_DAI_I2S_OUT0, 2, playback),
	MT6897_I2S_DAI(I2SIN4, MT6897_DAI_I2S_IN4, 8, capture),
	MT6897_I2S_DAI(I2SOUT4, MT6897_DAI_I2S_OUT4, 8, playback),
};

int mt6897_dai_i2s_register(struct mtk_base_afe *afe)
{
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	struct mtk_afe_i2s_priv *i2s_priv;
	struct mtk_base_afe_dai *dai;

	dai = devm_kzalloc(afe->dev, sizeof(*dai), GFP_KERNEL);
	if (!dai)
		return -ENOMEM;

	i2s_priv = devm_kzalloc(afe->dev, sizeof(*i2s_priv), GFP_KERNEL);
	if (!i2s_priv)
		return -ENOMEM;

	i2s_priv->rate = 48000;
	afe_priv->dai_priv[MT6897_DAI_I2S_IN4] = i2s_priv;
	afe_priv->dai_priv[MT6897_DAI_I2S_OUT4] = i2s_priv;

	dai->dai_drivers = mtk_dai_i2s_driver;
	dai->num_dai_drivers = ARRAY_SIZE(mtk_dai_i2s_driver);
	dai->controls = mtk_dai_i2s_controls;
	dai->num_controls = ARRAY_SIZE(mtk_dai_i2s_controls);
	dai->dapm_widgets = mtk_dai_i2s_widgets;
	dai->num_dapm_widgets = ARRAY_SIZE(mtk_dai_i2s_widgets);
	dai->dapm_routes = mtk_dai_i2s_routes;
	dai->num_dapm_routes = ARRAY_SIZE(mtk_dai_i2s_routes);

	list_add(&dai->list, &afe->sub_dais);

	return 0;
}

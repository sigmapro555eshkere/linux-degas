// SPDX-License-Identifier: GPL-2.0-only
#include <linux/bitfield.h>
#include <linux/regmap.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#include "mt6897-afe-common.h"
#include "mt6897-interconnection.h"

#define PCM1_MODE		GENMASK(4, 3)
#define PCM1_CONFIG		0x46
#define PCM1_ENABLE_SHIFT	0
#define PCM1_RATE_SELECT	GENMASK(25, 18)
#define PCM1_RATES		(SNDRV_PCM_RATE_8000 | SNDRV_PCM_RATE_16000 | \
				 SNDRV_PCM_RATE_32000 | SNDRV_PCM_RATE_48000)
#define PCM1_FORMATS		(SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_LE | \
				 SNDRV_PCM_FMTBIT_S32_LE)

static int mt6897_pcm1_hw_params(struct snd_pcm_substream *substream,
				struct snd_pcm_hw_params *params,
				struct snd_soc_dai *dai)
{
	struct mtk_base_afe *afe = snd_soc_dai_get_drvdata(dai);
	unsigned int mode, rate_select, config;
	int ret;

	switch (params_rate(params)) {
	case 8000:
		mode = 0;
		rate_select = 0;
		break;
	case 16000:
		mode = 1;
		rate_select = 4;
		break;
	case 32000:
		mode = 2;
		rate_select = 8;
		break;
	case 48000:
		mode = 3;
		rate_select = 10;
		break;
	default:
		return -EINVAL;
	}

	ret = regmap_read(afe->regmap, AFE_PCM1_INTF_CON0, &config);
	if (ret || config & BIT(PCM1_ENABLE_SHIFT))
		return ret;

	ret = regmap_update_bits(afe->regmap, AFE_PCM1_INTF_CON0, GENMASK(31, 1),
				 PCM1_CONFIG | FIELD_PREP(PCM1_MODE, mode));
	if (ret)
		return ret;

	return regmap_update_bits(afe->regmap, AFE_PCM1_INTF_CON1, PCM1_RATE_SELECT,
				  FIELD_PREP(PCM1_RATE_SELECT, rate_select));
}

static int mt6897_hostless_startup(struct snd_pcm_substream *substream,
				  struct snd_soc_dai *dai)
{
	struct mtk_base_afe *afe = snd_soc_dai_get_drvdata(dai);

	snd_soc_set_runtime_hwparams(substream, afe->mtk_afe_hardware);
	return 0;
}

static const struct snd_soc_dai_ops mt6897_pcm1_ops = {
	.hw_params = mt6897_pcm1_hw_params,
};

static const struct snd_soc_dai_ops mt6897_hostless_ops = {
	.startup = mt6897_hostless_startup,
};

static struct snd_soc_dai_driver mt6897_pcm_dais[] = {
	{
		.name = "PCM 1",
		.id = MT6897_DAI_PCM1,
		.playback = {
			.stream_name = "PCM 1 Playback",
			.channels_min = 1,
			.channels_max = 2,
			.rates = PCM1_RATES,
			.formats = PCM1_FORMATS,
		},
		.capture = {
			.stream_name = "PCM 1 Capture",
			.channels_min = 1,
			.channels_max = 2,
			.rates = PCM1_RATES,
			.formats = PCM1_FORMATS,
		},
		.symmetric_rate = 1,
		.symmetric_sample_bits = 1,
		.ops = &mt6897_pcm1_ops,
	},
	{
		.name = "Hostless Speech DAI",
		.id = MT6897_DAI_HOSTLESS_SPEECH,
		.playback = {
			.stream_name = "Hostless Speech DL",
			.channels_min = 1,
			.channels_max = 2,
			.rates = PCM1_RATES,
			.formats = PCM1_FORMATS,
		},
		.capture = {
			.stream_name = "Hostless Speech UL",
			.channels_min = 1,
			.channels_max = 2,
			.rates = PCM1_RATES,
			.formats = PCM1_FORMATS,
		},
		.ops = &mt6897_hostless_ops,
	},
};

static const struct snd_kcontrol_new pcm1_pb_ch1_mix[] = {
	SOC_DAPM_SINGLE_AUTODISABLE("ADDA_UL_CH1", AFE_CONN106_0, I_ADDA_UL_CH1, 1, 0),
};

static const struct snd_kcontrol_new pcm1_pb_ch2_mix[] = {
	SOC_DAPM_SINGLE_AUTODISABLE("ADDA_UL_CH1", AFE_CONN107_0, I_ADDA_UL_CH1, 1, 0),
};

static const struct snd_soc_dapm_widget mt6897_pcm_widgets[] = {
	SND_SOC_DAPM_MIXER("PCM_1_PB_CH1", SND_SOC_NOPM, 0, 0,
			   pcm1_pb_ch1_mix, ARRAY_SIZE(pcm1_pb_ch1_mix)),
	SND_SOC_DAPM_MIXER("PCM_1_PB_CH2", SND_SOC_NOPM, 0, 0,
			   pcm1_pb_ch2_mix, ARRAY_SIZE(pcm1_pb_ch2_mix)),
	SND_SOC_DAPM_SUPPLY("PCM_1_EN", AFE_PCM1_INTF_CON0, PCM1_ENABLE_SHIFT, 0, NULL, 0),
	SND_SOC_DAPM_INPUT("MD1_TO_AFE"),
	SND_SOC_DAPM_OUTPUT("AFE_TO_MD1"),
};

/* The hostless FE powers the hardware links without supplying PCM samples. */
static const struct snd_soc_dapm_route mt6897_pcm_routes[] = {
	{"PCM 1 Playback", NULL, "PCM_1_PB_CH1"},
	{"PCM 1 Playback", NULL, "PCM_1_PB_CH2"},
	{"PCM 1 Playback", NULL, "PCM_1_EN"},
	{"PCM 1 Capture", NULL, "PCM_1_EN"},
	{"AFE_TO_MD1", NULL, "PCM 1 Playback"},
	{"PCM 1 Capture", NULL, "MD1_TO_AFE"},
	{"PCM_1_PB_CH1", "ADDA_UL_CH1", "Hostless Speech DL"},
	{"PCM_1_PB_CH2", "ADDA_UL_CH1", "Hostless Speech DL"},
	{"Hostless Speech UL", NULL, "PCM 1 Capture"},
	{"Hostless Speech UL", NULL, "ADDA Capture"},
};

int mt6897_dai_pcm_register(struct mtk_base_afe *afe)
{
	struct mtk_base_afe_dai *dai;

	dai = devm_kzalloc(afe->dev, sizeof(*dai), GFP_KERNEL);
	if (!dai)
		return -ENOMEM;

	dai->dai_drivers = mt6897_pcm_dais;
	dai->num_dai_drivers = ARRAY_SIZE(mt6897_pcm_dais);
	dai->dapm_widgets = mt6897_pcm_widgets;
	dai->num_dapm_widgets = ARRAY_SIZE(mt6897_pcm_widgets);
	dai->dapm_routes = mt6897_pcm_routes;
	dai->num_dapm_routes = ARRAY_SIZE(mt6897_pcm_routes);
	list_add(&dai->list, &afe->sub_dais);

	return 0;
}

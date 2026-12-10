// SPDX-License-Identifier: GPL-2.0
/*
 * MediaTek ALSA SoC machine driver for MT6897 boards with the MT6368 PMIC codec
 * and smart amplifiers on a TDM link
 */

#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#include "mt6897-afe-common.h"
#include "../common/mtk-afe-platform-driver.h"
#include "../common/mtk-soundcard-driver.h"
#include "../../codecs/mt6368.h"

#include "mt6897-mtkaif.h"

/*
 * The amplifiers' register files fix their TDM link to 48 kHz, four slots of
 * 32 bits, and the AFE has no rate converter between the memifs and the link.
 */
#define MT6897_TDM_RATE		48000
#define MT6897_TDM_SLOTS	4

static int mt6897_adda_init(struct snd_soc_pcm_runtime *rtd)
{
	struct snd_soc_component *cmpnt_afe = snd_soc_rtdcom_lookup(rtd, AFE_PCM_NAME);
	struct snd_soc_component *cmpnt_codec = snd_soc_rtd_to_codec(rtd, 0)->component;
	struct mtk_base_afe *afe;
	struct mt6897_afe_private *afe_priv;

	if (!cmpnt_afe)
		return -EINVAL;

	/* The card without a codec on this link tries the AFE alone */
	if (strcmp(cmpnt_codec->name, "snd-soc-dummy") == 0)
		return 0;

	afe = snd_soc_component_get_drvdata(cmpnt_afe);
	afe_priv = afe->platform_priv;

	mt6368_set_mtkaif_protocol(cmpnt_codec, afe_priv->mtkaif_protocol);

	return mt6897_mtkaif_calibrate(rtd);
}

static int mt6897_fe_startup(struct snd_pcm_substream *substream)
{
	return snd_pcm_hw_constraint_single(substream->runtime,
					    SNDRV_PCM_HW_PARAM_RATE,
					    MT6897_TDM_RATE);
}

static const struct snd_soc_ops mt6897_fe_ops = {
	.startup = mt6897_fe_startup,
};

static int mt6897_tdm_hw_params_fixup(struct snd_soc_pcm_runtime *rtd,
				      struct snd_pcm_hw_params *params)
{
	hw_param_interval(params, SNDRV_PCM_HW_PARAM_RATE)->min = MT6897_TDM_RATE;
	hw_param_interval(params, SNDRV_PCM_HW_PARAM_RATE)->max = MT6897_TDM_RATE;
	hw_param_interval(params, SNDRV_PCM_HW_PARAM_CHANNELS)->min = MT6897_TDM_SLOTS;
	hw_param_interval(params, SNDRV_PCM_HW_PARAM_CHANNELS)->max = MT6897_TDM_SLOTS;

	snd_mask_reset_range(hw_param_mask(params, SNDRV_PCM_HW_PARAM_FORMAT),
			     0, (__force unsigned int)SNDRV_PCM_FORMAT_LAST);
	params_set_format(params, SNDRV_PCM_FORMAT_S32_LE);

	return 0;
}

SND_SOC_DAILINK_DEFS(playback0,
		     DAILINK_COMP_ARRAY(COMP_CPU("DL0")),
		     DAILINK_COMP_ARRAY(COMP_DUMMY()),
		     DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(playback1,
		     DAILINK_COMP_ARRAY(COMP_CPU("DL1")),
		     DAILINK_COMP_ARRAY(COMP_DUMMY()),
		     DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(capture0,
		     DAILINK_COMP_ARRAY(COMP_CPU("UL0")),
		     DAILINK_COMP_ARRAY(COMP_DUMMY()),
		     DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(capture1,
		     DAILINK_COMP_ARRAY(COMP_CPU("UL1")),
		     DAILINK_COMP_ARRAY(COMP_DUMMY()),
		     DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(i2sout4,
		     DAILINK_COMP_ARRAY(COMP_CPU("I2SOUT4")),
		     DAILINK_COMP_ARRAY(COMP_DUMMY()),
		     DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(i2sin4,
		     DAILINK_COMP_ARRAY(COMP_CPU("I2SIN4")),
		     DAILINK_COMP_ARRAY(COMP_DUMMY()),
		     DAILINK_COMP_ARRAY(COMP_EMPTY()));
SND_SOC_DAILINK_DEFS(adda,
		     DAILINK_COMP_ARRAY(COMP_CPU("ADDA")),
		     DAILINK_COMP_ARRAY(COMP_DUMMY()),
		     DAILINK_COMP_ARRAY(COMP_EMPTY()));

#define MT6897_FE(_name, _dailink, _dir) \
	{ \
		.name = _name "_FE", \
		.stream_name = _name, \
		.trigger = { SND_SOC_DPCM_TRIGGER_PRE, SND_SOC_DPCM_TRIGGER_PRE }, \
		.dynamic = 1, \
		._dir = 1, \
		.ops = &mt6897_fe_ops, \
		SND_SOC_DAILINK_REG(_dailink), \
	}

static struct snd_soc_dai_link mt6897_dai_links[] = {
	/* Front ends, the PCM devices */
	MT6897_FE("DL0", playback0, playback_only),
	MT6897_FE("DL1", playback1, playback_only),
	MT6897_FE("UL0", capture0, capture_only),
	MT6897_FE("UL1", capture1, capture_only),

	/* Back ends */
	{
		.name = "I2SOUT4_BE",
		.no_pcm = 1,
		.playback_only = 1,
		.ignore_suspend = 1,
		.ignore_pmdown_time = 1,
		.be_hw_params_fixup = mt6897_tdm_hw_params_fixup,
		SND_SOC_DAILINK_REG(i2sout4),
	},
	{
		.name = "I2SIN4_BE",
		.no_pcm = 1,
		.capture_only = 1,
		.ignore_suspend = 1,
		.be_hw_params_fixup = mt6897_tdm_hw_params_fixup,
		SND_SOC_DAILINK_REG(i2sin4),
	},
	{
		.name = "ADDA_BE",
		.no_pcm = 1,
		.capture_only = 1,
		.ignore_suspend = 1,
		.init = mt6897_adda_init,
		SND_SOC_DAILINK_REG(adda),
	},
};

static const struct snd_soc_dapm_widget mt6897_widgets[] = {
	SND_SOC_DAPM_SPK("Speakers", NULL),
};

static const struct snd_kcontrol_new mt6897_controls[] = {
	SOC_DAPM_PIN_SWITCH("Speakers"),
};

static struct snd_soc_card mt6897_soc_card = {
	.owner = THIS_MODULE,
	.dai_link = mt6897_dai_links,
	.num_links = ARRAY_SIZE(mt6897_dai_links),
	.dapm_widgets = mt6897_widgets,
	.num_dapm_widgets = ARRAY_SIZE(mt6897_widgets),
	.controls = mt6897_controls,
	.num_controls = ARRAY_SIZE(mt6897_controls),
};

static const struct mtk_soundcard_pdata mt6897_mt6368_card = {
	.card_name = "mt6897_mt6368",
	.card_data = &(struct mtk_platform_card_data) {
		.card = &mt6897_soc_card,
	},
};

static const struct of_device_id mt6897_mt6368_dt_match[] = {
	{ .compatible = "mediatek,mt6897-mt6368-sound", .data = &mt6897_mt6368_card },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, mt6897_mt6368_dt_match);

static struct platform_driver mt6897_mt6368_driver = {
	.driver = {
		.name = "mt6897-mt6368",
		.of_match_table = mt6897_mt6368_dt_match,
		.pm = &snd_soc_pm_ops,
	},
	.probe = mtk_soundcard_common_probe,
};
module_platform_driver(mt6897_mt6368_driver);

MODULE_DESCRIPTION("MediaTek ALSA SoC machine driver for MT6897 with MT6368");
MODULE_LICENSE("GPL");

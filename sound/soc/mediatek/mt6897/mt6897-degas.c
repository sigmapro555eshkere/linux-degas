// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#include "mt6897-mtkaif.h"

enum {
	DEGAS_PLAYBACK,
	DEGAS_I2S,
	DEGAS_CAPTURE,
	DEGAS_ADDA,
	DEGAS_SPEECH,
	DEGAS_MODEM,
	DEGAS_NUM_LINKS,
};

struct degas_card {
	struct snd_soc_card card;
	struct snd_soc_dai_link links[DEGAS_NUM_LINKS];
	struct snd_soc_dai_link_component cpus[DEGAS_NUM_LINKS];
	struct snd_soc_dai_link_component platforms[DEGAS_NUM_LINKS];
	struct snd_soc_dai_link_component dummy;
};

static int degas_speaker_params(struct snd_soc_pcm_runtime *rtd,
				struct snd_pcm_hw_params *params)
{
	struct snd_interval *rate = hw_param_interval(params, SNDRV_PCM_HW_PARAM_RATE);
	struct snd_interval *channels = hw_param_interval(params, SNDRV_PCM_HW_PARAM_CHANNELS);

	rate->min = rate->max = 48000;
	channels->min = channels->max = 2;
	snd_mask_none(hw_param_mask(params, SNDRV_PCM_HW_PARAM_FORMAT));
	params_set_format(params, SNDRV_PCM_FORMAT_S32_LE);
	return 0;
}

static int degas_playback_startup(struct snd_pcm_substream *substream)
{
	int ret;

	ret = snd_pcm_hw_constraint_single(substream->runtime,
					   SNDRV_PCM_HW_PARAM_RATE, 48000);
	if (ret)
		return ret;

	return snd_pcm_hw_constraint_mask64(substream->runtime,
					    SNDRV_PCM_HW_PARAM_FORMAT,
					    SNDRV_PCM_FMTBIT_S32_LE);
}

static const struct snd_soc_ops degas_playback_ops = {
	.startup = degas_playback_startup,
};

static int degas_capture_startup(struct snd_pcm_substream *substream)
{
	int ret;

	ret = snd_pcm_hw_constraint_single(substream->runtime,
					   SNDRV_PCM_HW_PARAM_RATE, 48000);
	if (ret)
		return ret;

	return snd_pcm_hw_constraint_single(substream->runtime,
					    SNDRV_PCM_HW_PARAM_CHANNELS, 1);
}

static const struct snd_soc_ops degas_capture_ops = {
	.startup = degas_capture_startup,
};

static int degas_adda_init(struct snd_soc_pcm_runtime *rtd)
{
	struct snd_soc_component *afe_component = snd_soc_rtdcom_lookup(rtd, AFE_PCM_NAME);
	struct snd_soc_component *codec = snd_soc_rtd_to_codec(rtd, 0)->component;
	struct mt6897_afe_private *priv;
	struct mtk_base_afe *afe;

	if (!afe_component)
		return -EINVAL;

	afe = snd_soc_component_get_drvdata(afe_component);
	priv = afe->platform_priv;
	mt6368_set_mtkaif_protocol(codec, priv->mtkaif_protocol);

	return mt6897_mtkaif_calibrate(rtd);
}

static const struct snd_soc_dapm_widget degas_widgets[] = {
	SND_SOC_DAPM_SPK("Speaker", NULL),
	SND_SOC_DAPM_MIC("Internal Mic", NULL),
};

static void degas_put_codecs(void *data)
{
	snd_soc_of_put_dai_link_codecs(data);
}

static void degas_put_node(void *data)
{
	of_node_put(data);
}

static int degas_sound_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *afe, *codec __free(device_node) = NULL;
	struct snd_soc_dai_link *fe, *be;
	struct degas_card *priv;
	int ret;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	afe = of_parse_phandle(dev->of_node, "mediatek,platform", 0);
	if (!afe)
		return -EINVAL;
	ret = devm_add_action_or_reset(dev, degas_put_node, afe);
	if (ret)
		return ret;

	priv->cpus[DEGAS_PLAYBACK].dai_name = "DL0";
	priv->cpus[DEGAS_I2S].dai_name = "I2SOUT0";
	for (int i = 0; i < DEGAS_NUM_LINKS; i++) {
		priv->cpus[i].of_node = afe;
		priv->platforms[i].of_node = afe;
	}

	fe = &priv->links[DEGAS_PLAYBACK];
	*fe = (struct snd_soc_dai_link) {
		.name = "Speaker Playback",
		.stream_name = "Speaker Playback",
		.cpus = &priv->cpus[DEGAS_PLAYBACK],
		.num_cpus = 1,
		.codecs = &priv->dummy,
		.platforms = &priv->platforms[DEGAS_PLAYBACK],
		.num_platforms = 1,
		.trigger = { SND_SOC_DPCM_TRIGGER_PRE, SND_SOC_DPCM_TRIGGER_PRE },
		.dynamic = 1,
		.playback_only = 1,
		.ops = &degas_playback_ops,
	};

	be = &priv->links[DEGAS_I2S];
	*be = (struct snd_soc_dai_link) {
		.name = "I2SOUT0",
		.cpus = &priv->cpus[DEGAS_I2S],
		.num_cpus = 1,
		.platforms = &priv->platforms[DEGAS_I2S],
		.num_platforms = 1,
		.no_pcm = 1,
		.playback_only = 1,
		.dai_fmt = SND_SOC_DAIFMT_I2S | SND_SOC_DAIFMT_NB_NF |
			   SND_SOC_DAIFMT_CBC_CFC,
		.be_hw_params_fixup = degas_speaker_params,
	};

	codec = of_get_child_by_name(dev->of_node, "codec");
	if (!codec)
		return -EINVAL;
	ret = snd_soc_of_get_dai_link_codecs(dev, codec, be);
	if (ret)
		return dev_err_probe(dev, ret, "Cannot find speaker codec\n");
	ret = devm_add_action_or_reset(dev, degas_put_codecs, be);
	if (ret)
		return ret;

	priv->card.num_links = DEGAS_CAPTURE;
	of_node_put(codec);
	codec = of_get_child_by_name(dev->of_node, "mic-codec");
	if (codec) {
		priv->cpus[DEGAS_CAPTURE].dai_name = "UL0";
		priv->cpus[DEGAS_ADDA].dai_name = "ADDA";
		fe = &priv->links[DEGAS_CAPTURE];
		*fe = (struct snd_soc_dai_link) {
			.name = "Microphone Capture",
			.stream_name = "Microphone Capture",
			.cpus = &priv->cpus[DEGAS_CAPTURE],
			.num_cpus = 1,
			.codecs = &priv->dummy,
			.platforms = &priv->platforms[DEGAS_CAPTURE],
			.num_platforms = 1,
			.trigger = { SND_SOC_DPCM_TRIGGER_PRE, SND_SOC_DPCM_TRIGGER_PRE },
			.dynamic = 1,
			.capture_only = 1,
			.ops = &degas_capture_ops,
		};

		be = &priv->links[DEGAS_ADDA];
		*be = (struct snd_soc_dai_link) {
			.name = "ADDA",
			.cpus = &priv->cpus[DEGAS_ADDA],
			.num_cpus = 1,
			.platforms = &priv->platforms[DEGAS_ADDA],
			.num_platforms = 1,
			.no_pcm = 1,
			.capture_only = 1,
			.init = degas_adda_init,
		};

		ret = snd_soc_of_get_dai_link_codecs(dev, codec, be);
		if (ret)
			return dev_err_probe(dev, ret, "Cannot find microphone codec\n");
		ret = devm_add_action_or_reset(dev, degas_put_codecs, be);
		if (ret)
			return ret;

		priv->cpus[DEGAS_SPEECH].dai_name = "Hostless Speech DAI";
		priv->cpus[DEGAS_MODEM].dai_name = "PCM 1";
		fe = &priv->links[DEGAS_SPEECH];
		*fe = (struct snd_soc_dai_link) {
			.name = "Modem Speech",
			.stream_name = "Modem Speech",
			.cpus = &priv->cpus[DEGAS_SPEECH],
			.num_cpus = 1,
			.codecs = &priv->dummy,
			.platforms = &priv->platforms[DEGAS_SPEECH],
			.num_platforms = 1,
			.trigger = { SND_SOC_DPCM_TRIGGER_PRE, SND_SOC_DPCM_TRIGGER_PRE },
			.dynamic = 1,
			/* Speech shares the existing 48 kHz speaker backend. */
			.ops = &degas_playback_ops,
		};

		be = &priv->links[DEGAS_MODEM];
		*be = (struct snd_soc_dai_link) {
			.name = "PCM 1",
			.cpus = &priv->cpus[DEGAS_MODEM],
			.num_cpus = 1,
			.codecs = &priv->dummy,
			.platforms = &priv->platforms[DEGAS_MODEM],
			.num_platforms = 1,
			.no_pcm = 1,
		};
		priv->card.num_links = DEGAS_NUM_LINKS;
	}

	priv->card.name = "Xiaomi 14T";
	priv->card.owner = THIS_MODULE;
	priv->card.dev = dev;
	priv->card.dai_link = priv->links;
	priv->card.dapm_widgets = degas_widgets;
	priv->card.num_dapm_widgets = codec ? ARRAY_SIZE(degas_widgets) : 1;

	ret = snd_soc_of_parse_audio_routing(&priv->card, "audio-routing");
	if (ret)
		return ret;

	return devm_snd_soc_register_card(dev, &priv->card);
}

static const struct of_device_id degas_sound_match[] = {
	{ .compatible = "xiaomi,degas-sound" },
	{ }
};
MODULE_DEVICE_TABLE(of, degas_sound_match);

static struct platform_driver degas_sound_driver = {
	.probe = degas_sound_probe,
	.driver = {
		.name = "degas-sound",
		.of_match_table = degas_sound_match,
		.pm = &snd_soc_pm_ops,
	},
};
module_platform_driver(degas_sound_driver);

MODULE_DESCRIPTION("Xiaomi 14T speaker sound card");
MODULE_LICENSE("GPL");

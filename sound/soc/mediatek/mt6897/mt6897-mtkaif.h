// SPDX-License-Identifier: GPL-2.0
#ifndef _MT6897_MTKAIF_H_
#define _MT6897_MTKAIF_H_

#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <sound/soc.h>

#include "mt6897-afe-common.h"
#include "../common/mtk-afe-platform-driver.h"
#include "../../codecs/mt6368.h"

#define CKSYS_AUD_TOP_CFG	0x032c
#define CKSYS_AUD_TOP_MON	0x0330

/* The phases of the link to the MT6368 that the codec can choose from */
#define MT6897_MTKAIF_PHASES	42

/*
 * Find, for each data pin of the link, the phase of the codec at which the delay
 * of the returning test pulse changes, and use the one before it.
 */
static int mt6897_mtkaif_calibrate(struct snd_soc_pcm_runtime *rtd)
{
	struct snd_soc_component *cmpnt_afe = snd_soc_rtdcom_lookup(rtd, AFE_PCM_NAME);
	struct snd_soc_component *cmpnt_codec = snd_soc_rtd_to_codec(rtd, 0)->component;
	struct mtk_base_afe *afe = snd_soc_component_get_drvdata(cmpnt_afe);
	struct mt6897_afe_private *afe_priv = afe->platform_priv;
	int prev_cycle[MT6897_MTKAIF_MISO_NUM] = { };
	bool ok = true;
	int phase, i, ret;

	ret = pm_runtime_resume_and_get(afe->dev);
	if (ret)
		return ret;

	ret = mt6368_mtkaif_calibration_enable(cmpnt_codec);
	if (ret)
		goto out_pm;

	/* Protocol 2 with the second clock phase */
	regmap_update_bits(afe->regmap, AFE_AUD_PAD_TOP_CFG0, 0xff, 0xb8);
	regmap_update_bits(afe->regmap, AFE_AUD_PAD_TOP_CFG0, 0xff, 0xb9);

	/* The test: a synchronizer pulse */
	regmap_update_bits(afe_priv->topckgen, CKSYS_AUD_TOP_CFG, 0xffff, 0x4);

	for (i = 0; i < MT6897_MTKAIF_MISO_NUM; i++)
		afe_priv->mtkaif_chosen_phase[i] = -1;

	for (phase = 0; phase <= MT6897_MTKAIF_PHASES && ok; phase++) {
		int cycle[MT6897_MTKAIF_MISO_NUM] = { -1, -1, -1 };
		bool done[MT6897_MTKAIF_MISO_NUM] = { };
		unsigned int monitor;
		int counter = 0;

		mt6368_set_mtkaif_calibration_phase(cmpnt_codec, phase, phase, phase);

		regmap_update_bits(afe_priv->topckgen, CKSYS_AUD_TOP_CFG, 0x1, 0x1);

		while (!done[0] || !done[1] || !done[2]) {
			regmap_read(afe_priv->topckgen, CKSYS_AUD_TOP_MON, &monitor);

			for (i = 0; i < MT6897_MTKAIF_MISO_NUM; i++) {
				if (!done[i] && (monitor >> (28 + i)) & 0x1) {
					done[i] = true;
					cycle[i] = (monitor >> (4 * i)) & 0xf;
				}
			}

			if (++counter > 10000) {
				dev_err(afe->dev, "MTKAIF test timed out at phase %d: %#x\n",
					phase, monitor);
				ok = false;
				break;
			}
		}

		if (phase == 0)
			memcpy(prev_cycle, cycle, sizeof(prev_cycle));

		for (i = 0; i < MT6897_MTKAIF_MISO_NUM; i++) {
			if (cycle[i] != prev_cycle[i] &&
			    afe_priv->mtkaif_chosen_phase[i] < 0) {
				afe_priv->mtkaif_chosen_phase[i] = phase - 1;
				afe_priv->mtkaif_phase_cycle[i] = prev_cycle[i];
			}
		}

		regmap_update_bits(afe_priv->topckgen, CKSYS_AUD_TOP_CFG, 0x1, 0x0);

		if (afe_priv->mtkaif_chosen_phase[0] >= 0 &&
		    afe_priv->mtkaif_chosen_phase[1] >= 0 &&
		    afe_priv->mtkaif_chosen_phase[2] >= 0)
			break;
	}

	mt6368_set_mtkaif_calibration_phase(cmpnt_codec,
					    max(afe_priv->mtkaif_chosen_phase[0], 0),
					    max(afe_priv->mtkaif_chosen_phase[1], 0),
					    max(afe_priv->mtkaif_chosen_phase[2], 0));

	regmap_update_bits(afe->regmap, AFE_AUD_PAD_TOP_CFG0, 0xff, 0xb8);

	mt6368_mtkaif_calibration_disable(cmpnt_codec);

	dev_info(afe->dev, "MTKAIF phases %d/%d/%d, cycles %d/%d/%d\n",
		 afe_priv->mtkaif_chosen_phase[0], afe_priv->mtkaif_chosen_phase[1],
		 afe_priv->mtkaif_chosen_phase[2], afe_priv->mtkaif_phase_cycle[0],
		 afe_priv->mtkaif_phase_cycle[1], afe_priv->mtkaif_phase_cycle[2]);

out_pm:
	pm_runtime_put(afe->dev);

	return ret;
}

#endif

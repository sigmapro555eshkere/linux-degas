// SPDX-License-Identifier: GPL-2.0
/*
 * MediaTek ALSA SoC AFE platform driver for MT6897
 *
 * Copyright (c) 2021 MediaTek Inc.
 * Author: Tina Tsai <tina.tsai@mediatek.com>
 */

#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <sound/pcm.h>
#include <sound/soc.h>

#include "mt6897-afe-clk.h"
#include "mt6897-afe-common.h"
#include "mt6897-interconnection.h"
#include "../common/mtk-afe-fe-dai.h"
#include "../common/mtk-afe-platform-driver.h"

static const struct snd_pcm_hardware mt6897_afe_hardware = {
	.info = (SNDRV_PCM_INFO_MMAP |
		 SNDRV_PCM_INFO_NO_PERIOD_WAKEUP |
		 SNDRV_PCM_INFO_INTERLEAVED |
		 SNDRV_PCM_INFO_MMAP_VALID),
	.formats = (SNDRV_PCM_FMTBIT_S16_LE |
		    SNDRV_PCM_FMTBIT_S24_LE |
		    SNDRV_PCM_FMTBIT_S32_LE),
	.period_bytes_min = 96,
	.period_bytes_max = 4 * 48 * 1024,
	.periods_min = 2,
	.periods_max = 256,
	.buffer_bytes_max = 256 * 1024,
	.fifo_size = 0,
};

static int mt6897_rate_transform(struct device *dev, unsigned int rate)
{
	switch (rate) {
	case 8000:
		return MTK_AFE_IPM2P0_RATE_8K;
	case 11025:
		return MTK_AFE_IPM2P0_RATE_11K;
	case 12000:
		return MTK_AFE_IPM2P0_RATE_12K;
	case 16000:
		return MTK_AFE_IPM2P0_RATE_16K;
	case 22050:
		return MTK_AFE_IPM2P0_RATE_22K;
	case 24000:
		return MTK_AFE_IPM2P0_RATE_24K;
	case 32000:
		return MTK_AFE_IPM2P0_RATE_32K;
	case 44100:
		return MTK_AFE_IPM2P0_RATE_44K;
	case 48000:
		return MTK_AFE_IPM2P0_RATE_48K;
	case 88200:
		return MTK_AFE_IPM2P0_RATE_88K;
	case 96000:
		return MTK_AFE_IPM2P0_RATE_96K;
	case 176400:
		return MTK_AFE_IPM2P0_RATE_176K;
	case 192000:
		return MTK_AFE_IPM2P0_RATE_192K;
	default:
		dev_err(dev, "unsupported rate %u\n", rate);
		return -EINVAL;
	}
}

static int mt6897_fe_startup(struct snd_pcm_substream *substream,
			     struct snd_soc_dai *dai)
{
	struct snd_soc_pcm_runtime *rtd = snd_soc_substream_to_rtd(substream);
	struct mtk_base_afe *afe = snd_soc_dai_get_drvdata(dai);
	struct snd_pcm_runtime *runtime = substream->runtime;
	struct mtk_base_afe_memif *memif = &afe->memif[snd_soc_rtd_to_cpu(rtd, 0)->id];
	int ret;

	memif->substream = substream;

	ret = snd_pcm_hw_constraint_step(runtime, 0,
					 SNDRV_PCM_HW_PARAM_BUFFER_BYTES, 16);
	if (ret < 0)
		return ret;

	snd_soc_set_runtime_hwparams(substream, afe->mtk_afe_hardware);

	ret = snd_pcm_hw_constraint_integer(runtime, SNDRV_PCM_HW_PARAM_PERIODS);
	if (ret < 0)
		return ret;

	mt6897_afe_dram_request(afe);

	return 0;
}

static void mt6897_fe_shutdown(struct snd_pcm_substream *substream,
			       struct snd_soc_dai *dai)
{
	struct snd_soc_pcm_runtime *rtd = snd_soc_substream_to_rtd(substream);
	struct mtk_base_afe *afe = snd_soc_dai_get_drvdata(dai);
	struct mtk_base_afe_memif *memif = &afe->memif[snd_soc_rtd_to_cpu(rtd, 0)->id];

	mt6897_afe_dram_release(afe);
	memif->substream = NULL;
}

static int mt6897_fe_trigger(struct snd_pcm_substream *substream, int cmd,
			     struct snd_soc_dai *dai)
{
	struct snd_soc_pcm_runtime *rtd = snd_soc_substream_to_rtd(substream);
	struct snd_pcm_runtime *const runtime = substream->runtime;
	struct mtk_base_afe *afe = snd_soc_dai_get_drvdata(dai);
	int id = snd_soc_rtd_to_cpu(rtd, 0)->id;
	struct mtk_base_afe_memif *memif = &afe->memif[id];
	const struct mtk_base_irq_data *irq_data = afe->irqs[memif->irq_usage].irq_data;
	int fs, ret;

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
	case SNDRV_PCM_TRIGGER_RESUME:
		ret = mtk_memif_set_enable(afe, id);
		if (ret) {
			dev_err(afe->dev, "memif %d enable failed: %d\n", id, ret);
			return ret;
		}

		/* An uplink memif needs some data before its first interrupt */
		if (substream->stream == SNDRV_PCM_STREAM_CAPTURE &&
		    (runtime->period_size * 1000) / runtime->rate <= 10)
			udelay(300);

		regmap_update_bits(afe->regmap, irq_data->irq_cnt_reg,
				   irq_data->irq_cnt_maskbit << irq_data->irq_cnt_shift,
				   runtime->period_size << irq_data->irq_cnt_shift);

		fs = afe->irq_fs(substream, runtime->rate);
		if (fs < 0)
			return fs;

		regmap_update_bits(afe->regmap, irq_data->irq_fs_reg,
				   irq_data->irq_fs_maskbit << irq_data->irq_fs_shift,
				   fs << irq_data->irq_fs_shift);

		regmap_update_bits(afe->regmap, irq_data->irq_en_reg,
				   BIT(irq_data->irq_en_shift),
				   BIT(irq_data->irq_en_shift));
		return 0;
	case SNDRV_PCM_TRIGGER_STOP:
	case SNDRV_PCM_TRIGGER_SUSPEND:
		ret = mtk_memif_set_disable(afe, id);
		if (ret)
			dev_warn(afe->dev, "memif %d disable failed: %d\n", id, ret);

		regmap_update_bits(afe->regmap, irq_data->irq_en_reg,
				   BIT(irq_data->irq_en_shift), 0);

		/* A pending interrupt must not fire on the next start */
		regmap_write(afe->regmap, irq_data->irq_clr_reg,
			     BIT(irq_data->irq_clr_shift));
		return ret;
	default:
		return -EINVAL;
	}
}

static int mt6897_memif_fs(struct snd_pcm_substream *substream, unsigned int rate)
{
	struct snd_soc_pcm_runtime *rtd = snd_soc_substream_to_rtd(substream);
	struct snd_soc_component *component = snd_soc_rtdcom_lookup(rtd, AFE_PCM_NAME);

	if (!component)
		return -EINVAL;

	return mt6897_rate_transform(component->dev, rate);
}

static int mt6897_get_dai_fs(struct mtk_base_afe *afe, int dai_id,
			     unsigned int rate)
{
	return mt6897_rate_transform(afe->dev, rate);
}

static int mt6897_get_memif_pbuf_size(struct snd_pcm_substream *substream)
{
	struct snd_pcm_runtime *runtime = substream->runtime;

	if ((runtime->period_size * 1000) / runtime->rate > 10)
		return MT6897_MEMIF_PBUF_SIZE_256_BYTES;

	return MT6897_MEMIF_PBUF_SIZE_32_BYTES;
}

/* FE DAIs */
static const struct snd_soc_dai_ops mt6897_memif_dai_ops = {
	.startup = mt6897_fe_startup,
	.shutdown = mt6897_fe_shutdown,
	.hw_params = mtk_afe_fe_hw_params,
	.hw_free = mtk_afe_fe_hw_free,
	.prepare = mtk_afe_fe_prepare,
	.trigger = mt6897_fe_trigger,
};

#define MTK_PCM_RATES (SNDRV_PCM_RATE_8000_48000 |\
		       SNDRV_PCM_RATE_88200 |\
		       SNDRV_PCM_RATE_96000 |\
		       SNDRV_PCM_RATE_176400 |\
		       SNDRV_PCM_RATE_192000)

#define MTK_PCM_FORMATS (SNDRV_PCM_FMTBIT_S16_LE |\
			 SNDRV_PCM_FMTBIT_S24_LE |\
			 SNDRV_PCM_FMTBIT_S32_LE)

#define MT6897_FE_DAI(_name, _id, _max_ch, _dir) \
{ \
	.name = #_name, \
	.id = _id, \
	._dir = { \
		.stream_name = #_name, \
		.channels_min = 1, \
		.channels_max = _max_ch, \
		.rates = MTK_PCM_RATES, \
		.formats = MTK_PCM_FORMATS, \
	}, \
	.ops = &mt6897_memif_dai_ops, \
}

static struct snd_soc_dai_driver mt6897_memif_dai_driver[] = {
	MT6897_FE_DAI(DL0, MT6897_MEMIF_DL0, 2, playback),
	MT6897_FE_DAI(DL1, MT6897_MEMIF_DL1, 2, playback),
	MT6897_FE_DAI(DL2, MT6897_MEMIF_DL2, 2, playback),
	MT6897_FE_DAI(UL0, MT6897_MEMIF_VUL0, 2, capture),
	MT6897_FE_DAI(UL1, MT6897_MEMIF_VUL1, 2, capture),
	MT6897_FE_DAI(UL2, MT6897_MEMIF_VUL2, 2, capture),
	MT6897_FE_DAI(UL3, MT6897_MEMIF_VUL3, 2, capture),
};

/* The four TDM slots of ETDM_IN4 come in pairs, on UL0 and UL1 */
static const struct snd_kcontrol_new memif_ul0_ch1_mix[] = {
	SOC_DAPM_SINGLE_AUTODISABLE("ADDA_UL_CH1", AFE_CONN018_0, I_ADDA_UL_CH1, 1, 0),
	SOC_DAPM_SINGLE_AUTODISABLE("I2SIN4_CH1", AFE_CONN018_4, I_I2SIN4_CH1, 1, 0),
};

static const struct snd_kcontrol_new memif_ul0_ch2_mix[] = {
	SOC_DAPM_SINGLE_AUTODISABLE("ADDA_UL_CH2", AFE_CONN019_0, I_ADDA_UL_CH2, 1, 0),
	SOC_DAPM_SINGLE_AUTODISABLE("I2SIN4_CH2", AFE_CONN019_4, I_I2SIN4_CH2, 1, 0),
};

static const struct snd_kcontrol_new memif_ul1_ch1_mix[] = {
	SOC_DAPM_SINGLE_AUTODISABLE("I2SIN4_CH3", AFE_CONN020_4, I_I2SIN4_CH3, 1, 0),
};

static const struct snd_kcontrol_new memif_ul1_ch2_mix[] = {
	SOC_DAPM_SINGLE_AUTODISABLE("I2SIN4_CH4", AFE_CONN021_4, I_I2SIN4_CH4, 1, 0),
};

static const struct snd_soc_dapm_widget mt6897_memif_widgets[] = {
	SND_SOC_DAPM_MIXER("UL0_CH1", SND_SOC_NOPM, 0, 0,
			   memif_ul0_ch1_mix, ARRAY_SIZE(memif_ul0_ch1_mix)),
	SND_SOC_DAPM_MIXER("UL0_CH2", SND_SOC_NOPM, 0, 0,
			   memif_ul0_ch2_mix, ARRAY_SIZE(memif_ul0_ch2_mix)),
	SND_SOC_DAPM_MIXER("UL1_CH1", SND_SOC_NOPM, 0, 0,
			   memif_ul1_ch1_mix, ARRAY_SIZE(memif_ul1_ch1_mix)),
	SND_SOC_DAPM_MIXER("UL1_CH2", SND_SOC_NOPM, 0, 0,
			   memif_ul1_ch2_mix, ARRAY_SIZE(memif_ul1_ch2_mix)),
};

static const struct snd_soc_dapm_route mt6897_memif_routes[] = {
	{"UL0", NULL, "UL0_CH1"},
	{"UL0", NULL, "UL0_CH2"},
	{"UL0_CH1", "ADDA_UL_CH1", "ADDA Capture"},
	{"UL0_CH2", "ADDA_UL_CH2", "ADDA Capture"},
	{"UL0_CH1", "I2SIN4_CH1", "I2SIN4"},
	{"UL0_CH2", "I2SIN4_CH2", "I2SIN4"},

	{"UL1", NULL, "UL1_CH1"},
	{"UL1", NULL, "UL1_CH2"},
	{"UL1_CH1", "I2SIN4_CH3", "I2SIN4"},
	{"UL1_CH2", "I2SIN4_CH4", "I2SIN4"},
};

#define MT6897_DL_MEMIF(_id) \
	[MT6897_MEMIF_##_id] = { \
		.name = #_id, \
		.id = MT6897_MEMIF_##_id, \
		.reg_ofs_base = AFE_##_id##_BASE, \
		.reg_ofs_cur = AFE_##_id##_CUR, \
		.reg_ofs_end = AFE_##_id##_END, \
		.reg_ofs_base_msb = AFE_##_id##_BASE_MSB, \
		.reg_ofs_cur_msb = AFE_##_id##_CUR_MSB, \
		.reg_ofs_end_msb = AFE_##_id##_END_MSB, \
		.fs_reg = AFE_##_id##_CON0, \
		.fs_shift = _id##_SEL_FS_SFT, \
		.fs_maskbit = _id##_SEL_FS_MASK, \
		.mono_reg = AFE_##_id##_CON0, \
		.mono_shift = _id##_MONO_SFT, \
		.enable_reg = AFE_##_id##_CON0, \
		.enable_shift = _id##_ON_SFT, \
		.hd_reg = AFE_##_id##_CON0, \
		.hd_shift = _id##_HD_MODE_SFT, \
		.hd_align_reg = AFE_##_id##_CON0, \
		.hd_align_mshift = _id##_HALIGN_SFT, \
		.agent_disable_reg = -1, \
		.agent_disable_shift = -1, \
		.msb_reg = -1, \
		.msb_shift = -1, \
		.ch_num_shift = -1, \
		.pbuf_reg = AFE_##_id##_CON0, \
		.pbuf_mask = _id##_PBUF_SIZE_MASK, \
		.pbuf_shift = _id##_PBUF_SIZE_SFT, \
		.minlen_reg = AFE_##_id##_CON0, \
		.minlen_mask = _id##_MINLEN_MASK, \
		.minlen_shift = _id##_MINLEN_SFT, \
	}

#define MT6897_UL_MEMIF(_id) \
	[MT6897_MEMIF_##_id] = { \
		.name = #_id, \
		.id = MT6897_MEMIF_##_id, \
		.reg_ofs_base = AFE_##_id##_BASE, \
		.reg_ofs_cur = AFE_##_id##_CUR, \
		.reg_ofs_end = AFE_##_id##_END, \
		.reg_ofs_base_msb = AFE_##_id##_BASE_MSB, \
		.reg_ofs_cur_msb = AFE_##_id##_CUR_MSB, \
		.reg_ofs_end_msb = AFE_##_id##_END_MSB, \
		.fs_reg = AFE_##_id##_CON0, \
		.fs_shift = _id##_SEL_FS_SFT, \
		.fs_maskbit = _id##_SEL_FS_MASK, \
		.mono_reg = AFE_##_id##_CON0, \
		.mono_shift = _id##_MONO_SFT, \
		.enable_reg = AFE_##_id##_CON0, \
		.enable_shift = _id##_ON_SFT, \
		.hd_reg = AFE_##_id##_CON0, \
		.hd_shift = _id##_HD_MODE_SFT, \
		.hd_align_reg = AFE_##_id##_CON0, \
		.hd_align_mshift = _id##_HALIGN_SFT, \
		.agent_disable_reg = -1, \
		.agent_disable_shift = -1, \
		.msb_reg = -1, \
		.msb_shift = -1, \
		.ch_num_shift = -1, \
	}

static const struct mtk_base_memif_data memif_data[MT6897_MEMIF_NUM] = {
	MT6897_DL_MEMIF(DL0),
	MT6897_DL_MEMIF(DL1),
	MT6897_DL_MEMIF(DL2),
	MT6897_UL_MEMIF(VUL0),
	MT6897_UL_MEMIF(VUL1),
	MT6897_UL_MEMIF(VUL2),
	MT6897_UL_MEMIF(VUL3),
};

#define MT6897_AFE_IRQ(_id) \
	[MT6897_IRQ_##_id] = { \
		.id = MT6897_IRQ_##_id, \
		.irq_cnt_reg = AFE_IRQ##_id##_MCU_CFG1, \
		.irq_cnt_shift = AFE_IRQ_CNT_SHIFT, \
		.irq_cnt_maskbit = AFE_IRQ_CNT_MASK, \
		.irq_fs_reg = AFE_IRQ##_id##_MCU_CFG0, \
		.irq_fs_shift = AFE_IRQ##_id##_MCU_FS_SFT, \
		.irq_fs_maskbit = AFE_IRQ##_id##_MCU_FS_MASK, \
		.irq_en_reg = AFE_IRQ##_id##_MCU_CFG0, \
		.irq_en_shift = AFE_IRQ##_id##_MCU_ON_SFT, \
		.irq_clr_reg = AFE_IRQ_MCU_CLR, \
		.irq_clr_shift = IRQ##_id##_MCU_CLR_SFT, \
	}

static const struct mtk_base_irq_data irq_data[MT6897_IRQ_NUM] = {
	MT6897_AFE_IRQ(0),
	MT6897_AFE_IRQ(1),
	MT6897_AFE_IRQ(2),
	MT6897_AFE_IRQ(13),
	MT6897_AFE_IRQ(14),
	MT6897_AFE_IRQ(15),
	MT6897_AFE_IRQ(16),
};

static const int memif_irq_usage[MT6897_MEMIF_NUM] = {
	[MT6897_MEMIF_DL0] = MT6897_IRQ_0,
	[MT6897_MEMIF_DL1] = MT6897_IRQ_1,
	[MT6897_MEMIF_DL2] = MT6897_IRQ_2,
	[MT6897_MEMIF_VUL0] = MT6897_IRQ_13,
	[MT6897_MEMIF_VUL1] = MT6897_IRQ_14,
	[MT6897_MEMIF_VUL2] = MT6897_IRQ_15,
	[MT6897_MEMIF_VUL3] = MT6897_IRQ_16,
};

static bool mt6897_is_volatile_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case AUDIO_TOP_CON0 ... AUDIO_TOP_CON4:
	case AFE_APLL1_TUNER_MON0:
	case AFE_APLL2_TUNER_MON0:
	case AFE_SPM_CONTROL_ACK:
	case AUDIO_ENGEN_CON0_MON:
	case AFE_IRQ_MCU_EN:
	case AFE_IRQ_MCU_STATUS:
	case AFE_IRQ_MCU_CLR:
	case AFE_CUSTOM_IRQ_MCU_EN:
	case AFE_CUSTOM_IRQ_MCU_STATUS:
	case AFE_CUSTOM_IRQ_MCU_CLR:
	case AFE_IRQ_MCU_MON0:
	case AFE_IRQ_MCU_MON1:
	case AFE_IRQ_MCU_MON2:
	case AFE_IRQ0_MCU_CFG0:
	case AFE_IRQ1_MCU_CFG0:
	case AFE_IRQ2_MCU_CFG0:
	case AFE_IRQ13_MCU_CFG0:
	case AFE_IRQ14_MCU_CFG0:
	case AFE_IRQ15_MCU_CFG0:
	case AFE_IRQ16_MCU_CFG0:
	case AFE_IRQ0_MCU_CFG1:
	case AFE_IRQ1_MCU_CFG1:
	case AFE_IRQ2_MCU_CFG1:
	case AFE_IRQ13_MCU_CFG1:
	case AFE_IRQ14_MCU_CFG1:
	case AFE_IRQ15_MCU_CFG1:
	case AFE_IRQ16_MCU_CFG1:
	case ETDM_IN4_MON:
	case ETDM_OUT4_MON:
	case AFE_DL0_CUR_MSB:
	case AFE_DL0_CUR:
	case AFE_DL0_RCH_MON:
	case AFE_DL0_LCH_MON:
	case AFE_DL1_CUR_MSB:
	case AFE_DL1_CUR:
	case AFE_DL1_RCH_MON:
	case AFE_DL1_LCH_MON:
	case AFE_DL2_CUR_MSB:
	case AFE_DL2_CUR:
	case AFE_DL2_RCH_MON:
	case AFE_DL2_LCH_MON:
	case AFE_VUL0_CUR_MSB:
	case AFE_VUL0_CUR:
	case AFE_VUL1_CUR_MSB:
	case AFE_VUL1_CUR:
	case AFE_VUL2_CUR_MSB:
	case AFE_VUL2_CUR:
	case AFE_VUL3_CUR_MSB:
	case AFE_VUL3_CUR:
		return true;
	default:
		return false;
	}
}

static const struct regmap_config mt6897_afe_regmap_config = {
	.reg_bits = 32,
	.reg_stride = 4,
	.val_bits = 32,
	.volatile_reg = mt6897_is_volatile_reg,
	.max_register = AFE_MAX_REGISTER,
	.num_reg_defaults_raw = AFE_MAX_REGISTER,
	.cache_type = REGCACHE_FLAT,
};

static irqreturn_t mt6897_afe_irq_handler(int irq_id, void *dev)
{
	struct mtk_base_afe *afe = dev;
	unsigned int status, status_mcu, mcu_en;
	int i;

	regmap_read(afe->regmap, AFE_IRQ_MCU_EN, &mcu_en);
	regmap_read(afe->regmap, AFE_IRQ_MCU_STATUS, &status);

	status_mcu = status & mcu_en & AFE_IRQ_STATUS_BITS;
	if (!status_mcu)
		return IRQ_NONE;

	for (i = 0; i < MT6897_MEMIF_NUM; i++) {
		struct mtk_base_afe_memif *memif = &afe->memif[i];

		if (memif->substream &&
		    (status_mcu & BIT(afe->irqs[memif->irq_usage].irq_data->id)))
			snd_pcm_period_elapsed(memif->substream);
	}

	regmap_write(afe->regmap, AFE_IRQ_MCU_CLR, status_mcu);

	return IRQ_HANDLED;
}

static void mt6897_afe_init_hw(struct mtk_base_afe *afe)
{
	/* The module gates stay open while the domain is on */
	regmap_write(afe->regmap, AUDIO_TOP_CON0, 0);
	regmap_write(afe->regmap, AUDIO_TOP_CON1, 0);
	regmap_write(afe->regmap, AUDIO_TOP_CON2, 0);
	regmap_write(afe->regmap, AUDIO_TOP_CON3, 0);

	regmap_write(afe->regmap, AFE_IRQ_MCU_EN, 0xffffffff);

	regmap_update_bits(afe->regmap, AFE_CBIP_CFG0, 0x1, 0x1);

	/* The CPU writes 32-bit data in the 8.24 format */
	regmap_update_bits(afe->regmap, AFE_MEMIF_CON0, CPU_HD_ALIGN_MASK_SFT, 0);

	regmap_update_bits(afe->regmap, AUDIO_ENGEN_CON0,
			   AUDIO_26M_EN_ON_MASK_SFT, AUDIO_26M_EN_ON_MASK_SFT);
}

static int mt6897_afe_runtime_suspend(struct device *dev)
{
	struct mtk_base_afe *afe = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	if (!afe->regmap)
		goto skip_regmap;

	regmap_update_bits(afe->regmap, AUDIO_ENGEN_CON0,
			   AUDIO_26M_EN_ON_MASK_SFT, 0);

	ret = regmap_read_poll_timeout(afe->regmap, AUDIO_ENGEN_CON0_MON, value,
				       (value & AUDIO_ENGEN_MON_SFT) == 0,
				       20, 1000 * 1000);
	if (ret)
		dev_warn(afe->dev, "the engine did not stop: %d\n", ret);

	regmap_write(afe->regmap, AFE_IRQ_MCU_CLR, 0xffffffff);
	regmap_write(afe->regmap, AFE_CUSTOM_IRQ_MCU_CLR, 0xffffffff);

	regcache_cache_only(afe->regmap, true);
	regcache_mark_dirty(afe->regmap);

skip_regmap:
	mt6897_afe_disable_clock(afe);

	return 0;
}

static int mt6897_afe_runtime_resume(struct device *dev)
{
	struct mtk_base_afe *afe = dev_get_drvdata(dev);
	int ret;

	ret = mt6897_afe_enable_clock(afe);
	if (ret)
		return ret;

	/*
	 * The hopping and 26 MHz gates feed the registers themselves, so they
	 * open before anything else touches the block, the regmap included.
	 */
	writel(0, afe->base_addr + AUDIO_TOP_CON4);

	if (!afe->regmap)
		return 0;

	regcache_cache_only(afe->regmap, false);
	ret = regcache_sync(afe->regmap);
	if (ret)
		dev_warn(afe->dev, "regcache sync failed: %d\n", ret);

	mt6897_afe_init_hw(afe);

	return 0;
}

static int mt6897_afe_component_probe(struct snd_soc_component *component)
{
	return mtk_afe_add_sub_dai_control(component);
}

static int mt6897_afe_pcm_open(struct snd_soc_component *component,
			       struct snd_pcm_substream *substream)
{
	substream->wait_time = msecs_to_jiffies(2 * 1000);

	return 0;
}

static void mt6897_afe_pcm_free(struct snd_soc_component *component,
				struct snd_pcm *pcm)
{
	snd_pcm_lib_preallocate_free_for_all(pcm);
}

static snd_pcm_uframes_t mt6897_afe_pcm_pointer(struct snd_soc_component *component,
					       struct snd_pcm_substream *substream)
{
	struct snd_soc_pcm_runtime *rtd = snd_soc_substream_to_rtd(substream);

	if (snd_soc_rtd_to_cpu(rtd, 0)->id == MT6897_DAI_HOSTLESS_SPEECH)
		return 0;

	return mtk_afe_pcm_pointer(component, substream);
}

static const struct snd_soc_component_driver mt6897_afe_component = {
	.name = AFE_PCM_NAME,
	.probe = mt6897_afe_component_probe,
	.pcm_new = mtk_afe_pcm_new,
	.pcm_free = mt6897_afe_pcm_free,
	.open = mt6897_afe_pcm_open,
	.pointer = mt6897_afe_pcm_pointer,
};

static int mt6897_dai_memif_register(struct mtk_base_afe *afe)
{
	struct mtk_base_afe_dai *dai;

	dai = devm_kzalloc(afe->dev, sizeof(*dai), GFP_KERNEL);
	if (!dai)
		return -ENOMEM;

	dai->dai_drivers = mt6897_memif_dai_driver;
	dai->num_dai_drivers = ARRAY_SIZE(mt6897_memif_dai_driver);
	dai->dapm_widgets = mt6897_memif_widgets;
	dai->num_dapm_widgets = ARRAY_SIZE(mt6897_memif_widgets);
	dai->dapm_routes = mt6897_memif_routes;
	dai->num_dapm_routes = ARRAY_SIZE(mt6897_memif_routes);

	list_add(&dai->list, &afe->sub_dais);

	return 0;
}

typedef int (*dai_register_cb)(struct mtk_base_afe *);
static const dai_register_cb dai_register_cbs[] = {
	mt6897_dai_adda_register,
	mt6897_dai_i2s_register,
	mt6897_dai_pcm_register,
	mt6897_dai_memif_register,
};

static int mt6897_afe_pcm_dev_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mt6897_afe_private *afe_priv;
	struct mtk_base_afe *afe;
	int i, irq_id, ret;

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(34));
	if (ret)
		return ret;

	afe = devm_kzalloc(dev, sizeof(*afe), GFP_KERNEL);
	if (!afe)
		return -ENOMEM;

	platform_set_drvdata(pdev, afe);
	afe->dev = dev;

	afe->platform_priv = devm_kzalloc(dev, sizeof(*afe_priv), GFP_KERNEL);
	if (!afe->platform_priv)
		return -ENOMEM;

	afe_priv = afe->platform_priv;
	ret = devm_mutex_init(dev, &afe_priv->dram_lock);
	if (ret)
		return ret;

	afe_priv->topckgen = syscon_regmap_lookup_by_phandle(dev->of_node,
							     "mediatek,topckgen");
	if (IS_ERR(afe_priv->topckgen))
		return dev_err_probe(dev, PTR_ERR(afe_priv->topckgen),
				     "failed to get topckgen\n");

	afe_priv->mtkaif_protocol = MTKAIF_PROTOCOL_2_CLK_P2;
	for (i = 0; i < MT6897_MTKAIF_MISO_NUM; i++)
		afe_priv->mtkaif_chosen_phase[i] = -1;

	afe->base_addr = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(afe->base_addr))
		return dev_err_probe(dev, PTR_ERR(afe->base_addr),
				     "AFE base_addr not found\n");

	ret = mt6897_init_clock(afe);
	if (ret)
		return ret;

	afe->memif_32bit_supported = 1;
	afe->memif_size = MT6897_MEMIF_NUM;
	afe->memif = devm_kcalloc(dev, afe->memif_size, sizeof(*afe->memif),
				  GFP_KERNEL);
	if (!afe->memif)
		return -ENOMEM;

	for (i = 0; i < afe->memif_size; i++) {
		afe->memif[i].data = &memif_data[i];
		afe->memif[i].irq_usage = memif_irq_usage[i];
		afe->memif[i].const_irq = 1;
	}

	mutex_init(&afe->irq_alloc_lock);

	afe->irqs_size = MT6897_IRQ_NUM;
	afe->irqs = devm_kcalloc(dev, afe->irqs_size, sizeof(*afe->irqs),
				 GFP_KERNEL);
	if (!afe->irqs)
		return -ENOMEM;

	for (i = 0; i < afe->irqs_size; i++)
		afe->irqs[i].irq_data = &irq_data[i];

	INIT_LIST_HEAD(&afe->sub_dais);

	for (i = 0; i < ARRAY_SIZE(dai_register_cbs); i++) {
		ret = dai_register_cbs[i](afe);
		if (ret)
			return dev_err_probe(dev, ret, "dai register %d failed\n", i);
	}

	ret = mtk_afe_combine_sub_dai(afe);
	if (ret)
		return dev_err_probe(dev, ret, "mtk_afe_combine_sub_dai failed\n");

	afe->mtk_afe_hardware = &mt6897_afe_hardware;
	afe->memif_fs = mt6897_memif_fs;
	afe->irq_fs = mt6897_memif_fs;
	afe->get_dai_fs = mt6897_get_dai_fs;
	afe->get_memif_pbuf_size = mt6897_get_memif_pbuf_size;
	afe->runtime_resume = mt6897_afe_runtime_resume;
	afe->runtime_suspend = mt6897_afe_runtime_suspend;

	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;

	/*
	 * The audio device is part of a genpd domain. As a syscore device the
	 * domain is not turned off behind it across suspend.
	 */
	dev_pm_syscore_device(dev, true);

	/* The regmap reads its defaults from the hardware */
	ret = pm_runtime_resume_and_get(dev);
	if (ret)
		return dev_err_probe(dev, ret, "failed to resume the AFE\n");

	afe->regmap = devm_regmap_init_mmio(dev, afe->base_addr,
					    &mt6897_afe_regmap_config);
	if (IS_ERR(afe->regmap)) {
		ret = PTR_ERR(afe->regmap);
		goto err_pm_put;
	}

	/* The first resume above had no regmap yet */
	mt6897_afe_init_hw(afe);

	irq_id = platform_get_irq(pdev, 0);
	if (irq_id < 0) {
		ret = irq_id;
		goto err_pm_put;
	}

	ret = devm_request_irq(dev, irq_id, mt6897_afe_irq_handler,
			       IRQF_TRIGGER_NONE, "mt6897-afe", afe);
	if (ret) {
		dev_err(dev, "failed to request the interrupt: %d\n", ret);
		goto err_pm_put;
	}

	pm_runtime_put_sync(dev);

	ret = devm_snd_soc_register_component(dev, &mt6897_afe_component,
					      afe->dai_drivers,
					      afe->num_dai_drivers);
	if (ret)
		return dev_err_probe(dev, ret, "failed to register the component\n");

	return 0;

err_pm_put:
	pm_runtime_put_sync(dev);
	return ret;
}

static const struct of_device_id mt6897_afe_pcm_dt_match[] = {
	{ .compatible = "mediatek,mt6897-afe" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, mt6897_afe_pcm_dt_match);

static const struct dev_pm_ops mt6897_afe_pm_ops = {
	RUNTIME_PM_OPS(mt6897_afe_runtime_suspend, mt6897_afe_runtime_resume, NULL)
};

static struct platform_driver mt6897_afe_pcm_driver = {
	.driver = {
		.name = "mt6897-afe",
		.of_match_table = mt6897_afe_pcm_dt_match,
		.pm = pm_ptr(&mt6897_afe_pm_ops),
	},
	.probe = mt6897_afe_pcm_dev_probe,
};
module_platform_driver(mt6897_afe_pcm_driver);

MODULE_DESCRIPTION("MediaTek ALSA SoC AFE platform driver for MT6897");
MODULE_LICENSE("GPL");

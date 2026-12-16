/* SPDX-License-Identifier: GPL-2.0 */
/*
 * MediaTek MT6897 audio driver definitions
 *
 * Copyright (c) 2021 MediaTek Inc.
 * Author: Tina Tsai <tina.tsai@mediatek.com>
 */

#ifndef _MT6897_AFE_COMMON_H_
#define _MT6897_AFE_COMMON_H_

#include <sound/pcm.h>
#include <sound/soc.h>

#include "mt6897-reg.h"
#include "../common/mtk-base-afe.h"

/* HW IPM 2.0 */
enum {
	MTK_AFE_IPM2P0_RATE_8K = 0x0,
	MTK_AFE_IPM2P0_RATE_11K = 0x1,
	MTK_AFE_IPM2P0_RATE_12K = 0x2,
	MTK_AFE_IPM2P0_RATE_16K = 0x4,
	MTK_AFE_IPM2P0_RATE_22K = 0x5,
	MTK_AFE_IPM2P0_RATE_24K = 0x6,
	MTK_AFE_IPM2P0_RATE_32K = 0x8,
	MTK_AFE_IPM2P0_RATE_44K = 0x9,
	MTK_AFE_IPM2P0_RATE_48K = 0xa,
	MTK_AFE_IPM2P0_RATE_88K = 0xd,
	MTK_AFE_IPM2P0_RATE_96K = 0xe,
	MTK_AFE_IPM2P0_RATE_176K = 0x11,
	MTK_AFE_IPM2P0_RATE_192K = 0x12,
};

enum {
	MT6897_MEMIF_DL0,
	MT6897_MEMIF_DL1,
	MT6897_MEMIF_DL2,
	MT6897_MEMIF_VUL0,
	MT6897_MEMIF_VUL1,
	MT6897_MEMIF_VUL2,
	MT6897_MEMIF_VUL3,
	MT6897_MEMIF_NUM,
	MT6897_DAI_I2S_IN4 = MT6897_MEMIF_NUM,
	MT6897_DAI_I2S_OUT4,
	MT6897_DAI_ADDA,
	MT6897_DAI_I2S_OUT0,
	MT6897_DAI_PCM1,
	MT6897_DAI_HOSTLESS_SPEECH,
	MT6897_DAI_NUM,
};

/* irq ID (= enum) from AFE_IRQ_MCU_STATUS */
enum {
	MT6897_IRQ_0,
	MT6897_IRQ_1,
	MT6897_IRQ_2,
	MT6897_IRQ_13 = 13,
	MT6897_IRQ_14,
	MT6897_IRQ_15,
	MT6897_IRQ_16,
	MT6897_IRQ_NUM,
};

enum {
	MTKAIF_PROTOCOL_1 = 0,
	MTKAIF_PROTOCOL_2,
	MTKAIF_PROTOCOL_2_CLK_P2,
};

/* The data pins of the link to the MT6368, the third is for channels 3 and 4 */
#define MT6897_MTKAIF_MISO_NUM 3

struct clk;
struct mtk_base_afe;
struct regmap;

struct mt6897_afe_private {
	struct clk **clk;
	struct regmap *topckgen;
	/* serializes the DRAM request, which several memifs can hold */
	struct mutex dram_lock;
	int dram_users;
	/* MTKAIF, the calibration runs in the machine driver */
	int mtkaif_protocol;
	int mtkaif_chosen_phase[MT6897_MTKAIF_MISO_NUM];
	int mtkaif_phase_cycle[MT6897_MTKAIF_MISO_NUM];
	/* dai */
	void *dai_priv[MT6897_DAI_NUM];
};

int mt6897_dai_adda_register(struct mtk_base_afe *afe);
int mt6897_dai_i2s_register(struct mtk_base_afe *afe);
int mt6897_dai_pcm_register(struct mtk_base_afe *afe);

#endif

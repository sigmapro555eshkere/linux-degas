/* SPDX-License-Identifier: GPL-2.0 */
/*
 * MediaTek MT6897 AFE clock control definitions
 *
 * Copyright (c) 2021 MediaTek Inc.
 * Author: Tina Tsai <tina.tsai@mediatek.com>
 */

#ifndef _MT6897_AFE_CLK_H_
#define _MT6897_AFE_CLK_H_

/* APLL */
#define APLL1_W_NAME "APLL1"
#define APLL2_W_NAME "APLL2"

enum {
	MT6897_APLL1,
	MT6897_APLL2,
};

enum {
	MT6897_CLK_AUD_INTBUS,
	MT6897_CLK_AUD_H,
	MT6897_CLK_AUD_1,
	MT6897_CLK_AUD_2,
	MT6897_CLK_AUD_ENG1,
	MT6897_CLK_AUD_ENG2,
	MT6897_CLK_APLL1,
	MT6897_CLK_APLL2,
	MT6897_CLK_APLL1_D2,
	MT6897_CLK_APLL2_D2,
	MT6897_CLK_APLL1_D4,
	MT6897_CLK_APLL2_D4,
	MT6897_CLK_26M,
	MT6897_CLK_NUM,
};

struct mtk_base_afe;

int mt6897_init_clock(struct mtk_base_afe *afe);
int mt6897_afe_enable_clock(struct mtk_base_afe *afe);
void mt6897_afe_disable_clock(struct mtk_base_afe *afe);
void mt6897_afe_dram_request(struct mtk_base_afe *afe);
void mt6897_afe_dram_release(struct mtk_base_afe *afe);
int mt6897_apll_enable(struct mtk_base_afe *afe, int apll);
void mt6897_apll_disable(struct mtk_base_afe *afe, int apll);
int mt6897_get_apll_by_rate(unsigned int rate);
int mt6897_get_apll_by_name(const char *name);

#endif

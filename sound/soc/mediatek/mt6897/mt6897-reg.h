/* SPDX-License-Identifier: GPL-2.0 */
/*
 * MediaTek MT6897 audio driver register definitions
 *
 * Copyright (c) 2021 MediaTek Inc.
 * Author: Tina Tsai <tina.tsai@mediatek.com>
 */

#ifndef _MT6897_REG_H_
#define _MT6897_REG_H_

enum {
	MT6897_MEMIF_PBUF_SIZE_32_BYTES,
	MT6897_MEMIF_PBUF_SIZE_64_BYTES,
	MT6897_MEMIF_PBUF_SIZE_128_BYTES,
	MT6897_MEMIF_PBUF_SIZE_256_BYTES,
	MT6897_MEMIF_PBUF_SIZE_NUM,
};

/* registers */
#define AUDIO_TOP_CON0                           0x0
#define AUDIO_TOP_CON1                           0x4
#define AUDIO_TOP_CON2                           0x8
#define AUDIO_TOP_CON3                           0xc
#define AUDIO_TOP_CON4                           0x10
#define AUDIO_ENGEN_CON0                         0x14
#define AFE_APLL1_TUNER_CFG                      0x30
#define AFE_APLL1_TUNER_MON0                     0x34
#define AFE_APLL2_TUNER_CFG                      0x38
#define AFE_APLL2_TUNER_MON0                     0x3c
#define AFE_SPM_CONTROL_ACK                      0x64
#define AUDIO_ENGEN_CON0_MON                     0x7c
#define AFE_PCM1_INTF_CON0                       0xd0
#define AFE_PCM1_INTF_CON1                       0xd4
#define AFE_IRQ_MCU_EN                           0x100
#define AFE_CUSTOM_IRQ_MCU_EN                    0x110
#define AFE_IRQ_MCU_STATUS                       0x120
#define AFE_CUSTOM_IRQ_MCU_STATUS                0x124
#define AFE_IRQ_MCU_CLR                          0x128
#define AFE_CUSTOM_IRQ_MCU_CLR                   0x130
#define AFE_IRQ0_MCU_CFG0                        0x140
#define AFE_IRQ0_MCU_CFG1                        0x144
#define AFE_IRQ1_MCU_CFG0                        0x148
#define AFE_IRQ1_MCU_CFG1                        0x14c
#define AFE_IRQ2_MCU_CFG0                        0x150
#define AFE_IRQ2_MCU_CFG1                        0x154
#define AFE_IRQ13_MCU_CFG0                       0x1a8
#define AFE_IRQ13_MCU_CFG1                       0x1ac
#define AFE_IRQ14_MCU_CFG0                       0x1b0
#define AFE_IRQ14_MCU_CFG1                       0x1b4
#define AFE_IRQ15_MCU_CFG0                       0x1b8
#define AFE_IRQ15_MCU_CFG1                       0x1bc
#define AFE_IRQ16_MCU_CFG0                       0x1c0
#define AFE_IRQ16_MCU_CFG1                       0x1c4
#define AFE_IRQ_MCU_MON0                         0x300
#define AFE_IRQ_MCU_MON1                         0x304
#define AFE_IRQ_MCU_MON2                         0x308
#define AFE_ADDA_UL0_SRC_CON0                    0xbd0
#define AFE_ADDA_UL0_IIR_COEF_02_01              0xbec
#define AFE_ADDA_UL0_IIR_COEF_04_03              0xbf0
#define AFE_ADDA_UL0_IIR_COEF_06_05              0xbf4
#define AFE_ADDA_UL0_IIR_COEF_08_07              0xbf8
#define AFE_ADDA_UL0_IIR_COEF_10_09              0xbfc
#define AFE_MTKAIF0_CFG0                         0x1190
#define AFE_MTKAIF0_RX_CFG0                      0x1198
#define AFE_MTKAIF0_RX_CFG2                      0x11a0
#define AFE_MTKAIF1_CFG0                         0x11f0
#define AFE_AUD_PAD_TOP_CFG0                     0x1204
#define ETDM_IN0_CON0                            0x1300
#define ETDM_IN0_CON1                            0x1304
#define ETDM_IN0_CON2                            0x1308
#define ETDM_IN0_CON3                            0x130c
#define ETDM_IN0_CON4                            0x1310
#define ETDM_IN4_CON0                            0x13c0
#define ETDM_IN4_CON1                            0x13c4
#define ETDM_IN4_CON2                            0x13c8
#define ETDM_IN4_CON3                            0x13cc
#define ETDM_IN4_CON4                            0x13d0
#define ETDM_IN4_CON8                            0x13e0
#define ETDM_IN4_CON9                            0x13e4
#define ETDM_IN4_MON                             0x13e8
#define ETDM_OUT4_MON                            0x1460
#define ETDM_OUT0_CON0                           0x1480
#define ETDM_OUT0_CON1                           0x1484
#define ETDM_OUT0_CON4                           0x1490
#define ETDM_OUT4_CON0                           0x1540
#define ETDM_OUT4_CON1                           0x1544
#define ETDM_OUT4_CON4                           0x1550
#define ETDM_0_3_COWORK_CON0                     0x15d0
#define ETDM_4_7_COWORK_CON0                     0x15e0
#define ETDM_4_7_COWORK_CON1                     0x15e4
#define AFE_CONN018_0                            0x22c0
#define AFE_CONN018_1                            0x22c4
#define AFE_CONN018_2                            0x22c8
#define AFE_CONN018_4                            0x22d0
#define AFE_CONN018_5                            0x22d4
#define AFE_CONN018_6                            0x22d8
#define AFE_CONN019_0                            0x22e0
#define AFE_CONN019_1                            0x22e4
#define AFE_CONN019_2                            0x22e8
#define AFE_CONN019_4                            0x22f0
#define AFE_CONN019_5                            0x22f4
#define AFE_CONN019_6                            0x22f8
#define AFE_CONN020_0                            0x2300
#define AFE_CONN020_1                            0x2304
#define AFE_CONN020_2                            0x2308
#define AFE_CONN020_4                            0x2310
#define AFE_CONN020_5                            0x2314
#define AFE_CONN020_6                            0x2318
#define AFE_CONN021_0                            0x2320
#define AFE_CONN021_1                            0x2324
#define AFE_CONN021_2                            0x2328
#define AFE_CONN021_4                            0x2330
#define AFE_CONN021_5                            0x2334
#define AFE_CONN021_6                            0x2338
#define AFE_CONN022_0                            0x2340
#define AFE_CONN022_1                            0x2344
#define AFE_CONN022_2                            0x2348
#define AFE_CONN022_4                            0x2350
#define AFE_CONN022_5                            0x2354
#define AFE_CONN022_6                            0x2358
#define AFE_CONN023_0                            0x2360
#define AFE_CONN023_1                            0x2364
#define AFE_CONN023_2                            0x2368
#define AFE_CONN023_4                            0x2370
#define AFE_CONN023_5                            0x2374
#define AFE_CONN023_6                            0x2378
#define AFE_CONN024_0                            0x2380
#define AFE_CONN024_1                            0x2384
#define AFE_CONN024_2                            0x2388
#define AFE_CONN024_4                            0x2390
#define AFE_CONN024_5                            0x2394
#define AFE_CONN024_6                            0x2398
#define AFE_CONN025_0                            0x23a0
#define AFE_CONN025_1                            0x23a4
#define AFE_CONN025_2                            0x23a8
#define AFE_CONN025_4                            0x23b0
#define AFE_CONN025_5                            0x23b4
#define AFE_CONN025_6                            0x23b8
#define AFE_CONN106_0                            0x2d40
#define AFE_CONN107_0                            0x2d60
#define AFE_CONN108_1                            0x2e04
#define AFE_CONN108_4                            0x2e10
#define AFE_CONN109_1                            0x2e24
#define AFE_CONN109_4                            0x2e30
#define AFE_CONN116_0                            0x2f00
#define AFE_CONN116_1                            0x2f04
#define AFE_CONN116_2                            0x2f08
#define AFE_CONN116_4                            0x2f10
#define AFE_CONN116_5                            0x2f14
#define AFE_CONN116_6                            0x2f18
#define AFE_CONN117_0                            0x2f20
#define AFE_CONN117_1                            0x2f24
#define AFE_CONN117_2                            0x2f28
#define AFE_CONN117_4                            0x2f30
#define AFE_CONN117_5                            0x2f34
#define AFE_CONN117_6                            0x2f38
#define AFE_CONN118_0                            0x2f40
#define AFE_CONN118_1                            0x2f44
#define AFE_CONN118_2                            0x2f48
#define AFE_CONN118_4                            0x2f50
#define AFE_CONN118_5                            0x2f54
#define AFE_CONN118_6                            0x2f58
#define AFE_CONN119_0                            0x2f60
#define AFE_CONN119_1                            0x2f64
#define AFE_CONN119_2                            0x2f68
#define AFE_CONN119_4                            0x2f70
#define AFE_CONN119_5                            0x2f74
#define AFE_CONN119_6                            0x2f78
#define AFE_CBIP_CFG0                            0x4380
#define AFE_MEMIF_CON0                           0x4400
#define AFE_DL0_BASE_MSB                         0x4440
#define AFE_DL0_BASE                             0x4444
#define AFE_DL0_CUR_MSB                          0x4448
#define AFE_DL0_CUR                              0x444c
#define AFE_DL0_END_MSB                          0x4450
#define AFE_DL0_END                              0x4454
#define AFE_DL0_RCH_MON                          0x4458
#define AFE_DL0_LCH_MON                          0x445c
#define AFE_DL0_CON0                             0x4460
#define AFE_DL1_BASE_MSB                         0x4470
#define AFE_DL1_BASE                             0x4474
#define AFE_DL1_CUR_MSB                          0x4478
#define AFE_DL1_CUR                              0x447c
#define AFE_DL1_END_MSB                          0x4480
#define AFE_DL1_END                              0x4484
#define AFE_DL1_RCH_MON                          0x4488
#define AFE_DL1_LCH_MON                          0x448c
#define AFE_DL1_CON0                             0x4490
#define AFE_DL2_BASE_MSB                         0x44a0
#define AFE_DL2_BASE                             0x44a4
#define AFE_DL2_CUR_MSB                          0x44a8
#define AFE_DL2_CUR                              0x44ac
#define AFE_DL2_END_MSB                          0x44b0
#define AFE_DL2_END                              0x44b4
#define AFE_DL2_RCH_MON                          0x44b8
#define AFE_DL2_LCH_MON                          0x44bc
#define AFE_DL2_CON0                             0x44c0
#define AFE_VUL0_BASE_MSB                        0x4d60
#define AFE_VUL0_BASE                            0x4d64
#define AFE_VUL0_CUR_MSB                         0x4d68
#define AFE_VUL0_CUR                             0x4d6c
#define AFE_VUL0_END_MSB                         0x4d70
#define AFE_VUL0_END                             0x4d74
#define AFE_VUL0_CON0                            0x4d80
#define AFE_VUL1_BASE_MSB                        0x4d90
#define AFE_VUL1_BASE                            0x4d94
#define AFE_VUL1_CUR_MSB                         0x4d98
#define AFE_VUL1_CUR                             0x4d9c
#define AFE_VUL1_END_MSB                         0x4da0
#define AFE_VUL1_END                             0x4da4
#define AFE_VUL1_CON0                            0x4db0
#define AFE_VUL2_BASE_MSB                        0x4dc0
#define AFE_VUL2_BASE                            0x4dc4
#define AFE_VUL2_CUR_MSB                         0x4dc8
#define AFE_VUL2_CUR                             0x4dcc
#define AFE_VUL2_END_MSB                         0x4dd0
#define AFE_VUL2_END                             0x4dd4
#define AFE_VUL2_CON0                            0x4de0
#define AFE_VUL3_BASE_MSB                        0x4df0
#define AFE_VUL3_BASE                            0x4df4
#define AFE_VUL3_CUR_MSB                         0x4df8
#define AFE_VUL3_CUR                             0x4dfc
#define AFE_VUL3_END_MSB                         0x4e00
#define AFE_VUL3_END                             0x4e04
#define AFE_VUL3_CON0                            0x4e10
#define AFE_GASRC3_NEW_IP_VERSION                0x793c

#define AFE_MAX_REGISTER AFE_GASRC3_NEW_IP_VERSION
#define AFE_IRQ_STATUS_BITS 0x87FFFFFF
#define AFE_IRQ_CNT_SHIFT 0
#define AFE_IRQ_CNT_MASK 0xffffff

/* register fields */
#define AUDIO_APLL2_EN_ON_SFT                    3
#define AUDIO_APLL2_EN_ON_MASK_SFT               (0x1 << 3)
#define AUDIO_APLL1_EN_ON_SFT                    2
#define AUDIO_APLL1_EN_ON_MASK_SFT               (0x1 << 2)
#define AUDIO_F3P25M_EN_ON_SFT                   1
#define AUDIO_26M_EN_ON_MASK_SFT                 (0x1 << 0)
#define AUDIO_ENGEN_MON_SFT                      0
#define IRQ16_MCU_CLR_SFT                        16
#define IRQ15_MCU_CLR_SFT                        15
#define IRQ14_MCU_CLR_SFT                        14
#define IRQ13_MCU_CLR_SFT                        13
#define IRQ2_MCU_CLR_SFT                         2
#define IRQ1_MCU_CLR_SFT                         1
#define IRQ0_MCU_CLR_SFT                         0
#define AFE_IRQ0_MCU_FS_SFT                      4
#define AFE_IRQ0_MCU_FS_MASK                     0x1f
#define AFE_IRQ0_MCU_ON_SFT                      0
#define AFE_IRQ1_MCU_FS_SFT                      4
#define AFE_IRQ1_MCU_FS_MASK                     0x1f
#define AFE_IRQ1_MCU_ON_SFT                      0
#define AFE_IRQ2_MCU_FS_SFT                      4
#define AFE_IRQ2_MCU_FS_MASK                     0x1f
#define AFE_IRQ2_MCU_ON_SFT                      0
#define AFE_IRQ13_MCU_FS_SFT                     4
#define AFE_IRQ13_MCU_FS_MASK                    0x1f
#define AFE_IRQ13_MCU_ON_SFT                     0
#define AFE_IRQ14_MCU_FS_SFT                     4
#define AFE_IRQ14_MCU_FS_MASK                    0x1f
#define AFE_IRQ14_MCU_ON_SFT                     0
#define AFE_IRQ15_MCU_FS_SFT                     4
#define AFE_IRQ15_MCU_FS_MASK                    0x1f
#define AFE_IRQ15_MCU_ON_SFT                     0
#define AFE_IRQ16_MCU_FS_SFT                     4
#define AFE_IRQ16_MCU_FS_MASK                    0x1f
#define AFE_IRQ16_MCU_ON_SFT                     0
#define UL_IIR_ON_TMP_CTL_SFT                    10
#define UL_IIRMODE_CTL_SFT                       7
#define UL_IIRMODE_CTL_MASK_SFT                  (0x7 << 7)
#define UL_SRC_ON_TMP_CTL_SFT                    0
#define RG_MTKAIF0_RXIF_CLKINV_SFT               31
#define RG_MTKAIF0_RXIF_CLKINV_MASK_SFT          (0x1 << 31)
#define RG_MTKAIF0_RXIF_DELAY_CYCLE_SFT          12
#define RG_MTKAIF0_RXIF_DELAY_CYCLE_MASK_SFT     (0xf << 12)
#define RG_MTKAIF0_RXIF_DELAY_DATA_SFT           8
#define RG_MTKAIF0_RXIF_DELAY_DATA_MASK_SFT      (0x1 << 8)
#define RG_MTKAIF1_RXIF_CLKINV_ADC_SFT           31
#define RG_MTKAIF1_RXIF_CLKINV_ADC_MASK_SFT      (0x1 << 31)
#define RG_RX_FIFO_ON_SFT                        0
#define REG_ETDM_IN_EN_SFT                       0
#define REG_SYNC_MODE_SFT                        1
#define REG_SYNC_MODE_MASK_SFT                   (0x1 << 1)
#define REG_FMT_SFT                              6
#define REG_FMT_MASK_SFT                         (0x7 << 6)
#define REG_BIT_LENGTH_SFT                       11
#define REG_BIT_LENGTH_MASK_SFT                  (0x1f << 11)
#define REG_WORD_LENGTH_SFT                      16
#define REG_WORD_LENGTH_MASK_SFT                 (0x1f << 16)
#define REG_CH_NUM_SFT                           23
#define REG_CH_NUM_MASK_SFT                      (0x1f << 23)
#define REG_RELATCH_1X_EN_DOMAIN_SEL_SFT         28
#define REG_RELATCH_1X_EN_DOMAIN_SEL_MASK_SFT    (0x7 << 28)
#define REG_INITIAL_COUNT_SFT                    0
#define REG_INITIAL_COUNT_MASK_SFT               (0x1f << 0)
#define REG_INITIAL_POINT_SFT                    5
#define REG_INITIAL_POINT_MASK_SFT               (0x1f << 5)
#define REG_LRCK_RESET_SFT                       15
#define REG_LRCK_RESET_MASK_SFT                  (0x1 << 15)
#define REG_CLOCK_SOURCE_SEL_SFT                 10
#define REG_CLOCK_SOURCE_SEL_MASK_SFT            (0x7 << 10)
#define REG_CK_EN_SEL_AUTO_SFT                   14
#define REG_CK_EN_SEL_AUTO_MASK_SFT              (0x1 << 14)
#define REG_MULTI_IP_MODE_MASK_SFT               (0x1 << 31)
#define REG_FS_TIMING_SEL_SFT                    26
#define REG_FS_TIMING_SEL_MASK_SFT               (0x1f << 26)
#define REG_RELATCH_1X_EN_SEL_SFT                20
#define REG_RELATCH_1X_EN_SEL_MASK_SFT           (0x1f << 20)
#define REG_ETDM_USE_AFIFO_MASK_SFT              (0x1 << 8)
#define REG_AFIFO_MODE_MASK_SFT                  (0x1f << 0)
#define REG_OUT2LATCH_TIME_SFT                   10
#define REG_OUT2LATCH_TIME_MASK_SFT              (0x1f << 10)
#define REG_ALMOST_END_BIT_COUNT_MASK_SFT        (0x1f << 5)
#define REG_ALMOST_END_CH_COUNT_MASK_SFT         (0x1f << 0)
#define OUT_REG_ETDM_OUT_EN_SFT                  0
#define OUT_REG_SYNC_MODE_MASK_SFT               (0x1 << 1)
#define OUT_REG_FMT_SFT                          6
#define OUT_REG_FMT_MASK_SFT                     (0x7 << 6)
#define OUT_REG_BIT_LENGTH_SFT                   11
#define OUT_REG_BIT_LENGTH_MASK_SFT              (0x1f << 11)
#define OUT_REG_WORD_LENGTH_SFT                  16
#define OUT_REG_WORD_LENGTH_MASK_SFT             (0x1f << 16)
#define OUT_REG_CH_NUM_SFT                       23
#define OUT_REG_CH_NUM_MASK_SFT                  (0x1f << 23)
#define OUT_REG_RELATCH_DOMAIN_SEL_SFT           28
#define OUT_REG_RELATCH_DOMAIN_SEL_MASK_SFT      (0x7 << 28)
#define OUT_REG_INITIAL_COUNT_SFT                0
#define OUT_REG_INITIAL_COUNT_MASK_SFT           (0x1f << 0)
#define OUT_REG_INITIAL_POINT_SFT                5
#define OUT_REG_INITIAL_POINT_MASK_SFT           (0x1f << 5)
#define OUT_REG_LRCK_RESET_SFT                   15
#define OUT_REG_LRCK_RESET_MASK_SFT              (0x1 << 15)
#define OUT_REG_FS_TIMING_SEL_SFT                0
#define OUT_REG_FS_TIMING_SEL_MASK_SFT           (0x1f << 0)
#define OUT_REG_CLOCK_SOURCE_SEL_SFT             6
#define OUT_REG_CLOCK_SOURCE_SEL_MASK_SFT        (0x7 << 6)
#define OUT_REG_RELATCH_EN_SEL_SFT               24
#define OUT_REG_RELATCH_EN_SEL_MASK_SFT          (0x1f << 24)
#define ETDM_OUT0_SLAVE_SEL_MASK_SFT             (0xf << 8)
#define ETDM_IN0_SLAVE_SEL_SFT                   24
#define ETDM_IN0_SLAVE_SEL_MASK_SFT              (0xf << 24)
#define ETDM_OUT4_SLAVE_SEL_SFT                  8
#define ETDM_OUT4_SLAVE_SEL_MASK_SFT             (0xf << 8)
#define ETDM_IN4_SLAVE_SEL_SFT                   24
#define ETDM_IN4_SLAVE_SEL_MASK_SFT              (0xf << 24)
#define ETDM_IN4_SDATA0_SEL_SFT                  0
#define ETDM_IN4_SDATA0_SEL_MASK                 0xf
#define CPU_HD_ALIGN_MASK_SFT                    (0x1 << 1)
#define DL0_ON_SFT                               28
#define DL0_MINLEN_SFT                           20
#define DL0_MINLEN_MASK                          0xf
#define DL0_SEL_FS_SFT                           8
#define DL0_SEL_FS_MASK                          0x1f
#define DL0_PBUF_SIZE_SFT                        5
#define DL0_PBUF_SIZE_MASK                       0x3
#define DL0_MONO_SFT                             4
#define DL0_HALIGN_SFT                           2
#define DL0_HD_MODE_SFT                          0
#define DL1_ON_SFT                               28
#define DL1_MINLEN_SFT                           20
#define DL1_MINLEN_MASK                          0xf
#define DL1_SEL_FS_SFT                           8
#define DL1_SEL_FS_MASK                          0x1f
#define DL1_PBUF_SIZE_SFT                        5
#define DL1_PBUF_SIZE_MASK                       0x3
#define DL1_MONO_SFT                             4
#define DL1_HALIGN_SFT                           2
#define DL1_HD_MODE_SFT                          0
#define DL2_ON_SFT                               28
#define DL2_MINLEN_SFT                           20
#define DL2_MINLEN_MASK                          0xf
#define DL2_SEL_FS_SFT                           8
#define DL2_SEL_FS_MASK                          0x1f
#define DL2_PBUF_SIZE_SFT                        5
#define DL2_PBUF_SIZE_MASK                       0x3
#define DL2_MONO_SFT                             4
#define DL2_HALIGN_SFT                           2
#define DL2_HD_MODE_SFT                          0
#define VUL0_ON_SFT                              28
#define VUL0_SEL_FS_SFT                          8
#define VUL0_SEL_FS_MASK                         0x1f
#define VUL0_MONO_SFT                            4
#define VUL0_HALIGN_SFT                          2
#define VUL0_HD_MODE_SFT                         0
#define VUL1_ON_SFT                              28
#define VUL1_SEL_FS_SFT                          8
#define VUL1_SEL_FS_MASK                         0x1f
#define VUL1_MONO_SFT                            4
#define VUL1_HALIGN_SFT                          2
#define VUL1_HD_MODE_SFT                         0
#define VUL2_ON_SFT                              28
#define VUL2_SEL_FS_SFT                          8
#define VUL2_SEL_FS_MASK                         0x1f
#define VUL2_MONO_SFT                            4
#define VUL2_HALIGN_SFT                          2
#define VUL2_HD_MODE_SFT                         0
#define VUL3_ON_SFT                              28
#define VUL3_SEL_FS_SFT                          8
#define VUL3_SEL_FS_MASK                         0x1f
#define VUL3_MONO_SFT                            4
#define VUL3_HALIGN_SFT                          2
#define VUL3_HD_MODE_SFT                         0
#define AFE_IRQ_CNT_MASK                         0xffffff

#endif

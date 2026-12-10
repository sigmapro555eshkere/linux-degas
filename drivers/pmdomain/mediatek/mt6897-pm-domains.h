/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef __SOC_MEDIATEK_MT6897_PM_DOMAINS_H
#define __SOC_MEDIATEK_MT6897_PM_DOMAINS_H

#include "mtk-pm-domains.h"

/* Domain indices and bus protection from the MT6897 LK binding. */
#define MT6897_POWER_DOMAIN_MD		0
#define MT6897_POWER_DOMAIN_CONN	1
#define MT6897_POWER_DOMAIN_AUDIO	4
#define MT6897_MD_PWR_CON		0xe00
#define MT6897_CONN_PWR_CON		0xe04
#define MT6897_AUDIO_PWR_CON		0xe2c

static const struct scpsys_domain_data mt6897_md_domain = {
	.name = "md",
	.sta_mask = BIT(30),
	.pwr_sta_offs = MT6897_MD_PWR_CON,
	.pwr_sta2nd_offs = MT6897_MD_PWR_CON,
	.ctl_offs = MT6897_MD_PWR_CON,
	.ext_buck_iso_offs = 0xfa0,
	.ext_buck_iso_mask = GENMASK(1, 0),
	.bp_cfg = {
		BUS_PROT_WR_IGN(INFRA, BIT(12), 0x024, 0x028, 0x02c),
		BUS_PROT_WR_IGN(INFRA, BIT(11), 0x004, 0x008, 0x00c),
		BUS_PROT_WR_IGN(INFRA, GENMASK(18, 17), 0x124, 0x128, 0x12c),
		BUS_PROT_WR_IGN(INFRA, GENMASK(18, 17), 0x104, 0x108, 0x10c),
	},
	.caps = MTK_SCPD_MODEM_PWRSEQ | MTK_SCPD_EXT_BUCK_ISO,
};

static const struct scpsys_domain_data mt6897_conn_domain = {
	.name = "conn",
	.sta_mask = BIT(30),
	.sta2nd_mask = BIT(31),
	.ctl_offs = MT6897_CONN_PWR_CON,
	.pwr_sta_offs = MT6897_CONN_PWR_CON,
	.pwr_sta2nd_offs = MT6897_CONN_PWR_CON,
	.bp_cfg = {
		BUS_PROT_WR_IGN(INFRA, BIT(25), 0x004, 0x008, 0x00c),
		BUS_PROT_WR_IGN(INFRA, BIT(1), 0x1c4, 0x1c8, 0x1cc),
		BUS_PROT_WR_IGN(INFRA, BIT(26), 0x004, 0x008, 0x00c),
		BUS_PROT_WR_IGN(INFRA, BIT(0), 0x1c4, 0x1c8, 0x1cc),
	},
	.caps = MTK_SCPD_STAGED_PWR_ACK,
};

static const struct scpsys_domain_data mt6897_audio_domain = {
	.name = "audio",
	.sta_mask = BIT(30),
	.sta2nd_mask = BIT(31),
	.ctl_offs = MT6897_AUDIO_PWR_CON,
	.pwr_sta_offs = MT6897_AUDIO_PWR_CON,
	.pwr_sta2nd_offs = MT6897_AUDIO_PWR_CON,
	.sram_pdn_bits = BIT(8),
	.sram_pdn_ack_bits = BIT(12),
	.bp_cfg = {
		BUS_PROT_WR_IGN(INFRA, BIT(6), 0x0e4, 0x0e8, 0x0ec),
	},
};

#endif /* __SOC_MEDIATEK_MT6897_PM_DOMAINS_H */

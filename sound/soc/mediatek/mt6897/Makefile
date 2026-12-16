# SPDX-License-Identifier: GPL-2.0

# platform driver
snd-soc-mt6897-afe-y := \
	mt6897-afe-pcm.o \
	mt6897-afe-clk.o \
	mt6897-dai-adda.o \
	mt6897-dai-i2s.o \
	mt6897-dai-pcm.o

obj-$(CONFIG_SND_SOC_MT6897) += snd-soc-mt6897-afe.o

# machine driver
obj-$(CONFIG_SND_SOC_MT6897_MT6368) += mt6897-mt6368.o
obj-$(CONFIG_SND_SOC_MT6897_DEGAS) += mt6897-degas.o
obj-$(CONFIG_SND_SOC_MT6897_DEGAS) += degas-speaker-enable.o

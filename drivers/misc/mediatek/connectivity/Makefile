# SPDX-License-Identifier: GPL-2.0
#
# MediaTek CONNAC2X2 SOC7_0 connectivity stack.

obj-y += connadp/
obj-y += conninfra/
obj-y += connfem/
obj-$(CONFIG_MTK_COMBO_WIFI) += wlan_adaptor/
obj-$(CONFIG_MTK_COMBO_WIFI) += wlan_drv_gen4m/

export CONFIG_MTK_COMBO_WIFI_HIF := axi
export CONNAC_VER := 2_0
export MTK_COMBO_CHIP := CONNAC2X2_SOC7_0
ifeq ($(CONFIG_MTK_COMBO_CHIP_CONSYS_6897),y)
export WLAN_CHIP_ID := 6897
else
export WLAN_CHIP_ID := 6895
endif
export MTK_ANDROID_WMT := y
export MTK_ANDROID_EMI := y
export WIFI_IP_SET := 1
export MTK_WLAN_SERVICE := yes
# Match the stock Android user build; mode 0 is invalid for the downstream
# conninfra firmware interface and was being written into CONN SYSRAM.
# 2026-09-20: it used to be pinned to user, so wlan_drv_gen4m/Makefile took the
#   `ccflags-y += -DBUILD_QA_DBG=0` => `kalPrint` in gl_kal.h is an empty macro
#   => **all DBGLOG compile to empty statements**, the driver probe path is completely silent.
#   With eng, DBGLOG reaches dmesg (log volume is controlled by aucDebugModule[]).
export TARGET_BUILD_VARIANT := eng
ifeq ($(CONFIG_MTK_COMBO_CHIP_CONSYS_6897),y)
export MODULE_NAME := wlan_drv_gen4m_6897
else
export MODULE_NAME := wlan_drv_gen4m_6895
endif
export CONFIG_MTK_CONNSYS_DEDICATED_LOG_PATH := y
# Tell the downstream wlan Makefile this is a built-in driver so it does not
# define symbols that mainline cfg80211 already provides (e.g. is_world_regdom).
export KBUILD_SUBDIR_CCFLAGS += MTK_WCN_REMOVE_KERNEL_MODULE

/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_DEGAS_DISP_H
#define _LINUX_DEGAS_DISP_H

#include <linux/kconfig.h>
#include <linux/types.h>

#if IS_ENABLED(CONFIG_DEGAS_DISP)
bool degas_disp_matches(phys_addr_t base, int width, int height, int pitch);
void *degas_disp_scanout(void);
bool degas_disp_has_refresh_modes(void);
int degas_disp_flush(unsigned int hz);
#else
static inline bool degas_disp_matches(phys_addr_t base, int width, int height,
				      int pitch)
{
	return false;
}

static inline void *degas_disp_scanout(void)
{
	return NULL;
}

static inline bool degas_disp_has_refresh_modes(void)
{
	return false;
}

static inline int degas_disp_flush(unsigned int hz)
{
	return 0;
}
#endif

#endif

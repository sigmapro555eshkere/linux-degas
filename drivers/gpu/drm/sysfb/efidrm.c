// SPDX-License-Identifier: GPL-2.0-only

#include <linux/aperture.h>
#include <linux/degas-disp.h>
#include <linux/efi.h>
#include <linux/limits.h>
#include <linux/platform_device.h>
#include <linux/sysfb.h>
#include <linux/pm.h>

#include <drm/clients/drm_client_setup.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_state_helper.h>
#include <drm/drm_connector.h>
#include <drm/drm_damage_helper.h>
#include <drm/drm_device.h>
#include <drm/drm_drv.h>
#include <drm/drm_edid.h>
#include <drm/drm_fbdev_shmem.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem_atomic_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_gem_shmem_helper.h>
#include <drm/drm_managed.h>
#include <drm/drm_modeset_helper.h>
#include <drm/drm_modeset_helper_vtables.h>
#include <drm/drm_print.h>
#include <drm/drm_probe_helper.h>

#include <video/pixel_format.h>

#include "drm_sysfb_helper.h"

#define DRIVER_NAME	"efidrm"
#define DRIVER_DESC	"DRM driver for EFI platform devices"
#define DRIVER_MAJOR	1
#define DRIVER_MINOR	0

static const struct drm_format_info *efidrm_get_format_si(struct drm_device *dev,
							  const struct screen_info *si)
{
	static const struct drm_sysfb_format formats[] = {
		{ PIXEL_FORMAT_XRGB1555, DRM_FORMAT_XRGB1555, },
		{ PIXEL_FORMAT_RGB565, DRM_FORMAT_RGB565, },
		{ PIXEL_FORMAT_RGB888, DRM_FORMAT_RGB888, },
		{ PIXEL_FORMAT_XRGB8888, DRM_FORMAT_XRGB8888, },
		{ PIXEL_FORMAT_XBGR8888, DRM_FORMAT_XBGR8888, },
		{ PIXEL_FORMAT_XRGB2101010, DRM_FORMAT_XRGB2101010, },
	};
	struct pixel_format pixel;
	int ret;

	ret = screen_info_pixel_format(si, &pixel);
	if (ret)
		return NULL;

	return drm_sysfb_get_format(dev, formats, ARRAY_SIZE(formats), &pixel);
}

static u64 efidrm_get_mem_flags(struct drm_device *dev, resource_size_t start,
				resource_size_t len)
{
	u64 attribute = EFI_MEMORY_UC | EFI_MEMORY_WC |
			EFI_MEMORY_WT | EFI_MEMORY_WB;
	u64 mem_flags = EFI_MEMORY_WC | EFI_MEMORY_UC;
	resource_size_t end = start + len;
	efi_memory_desc_t md;
	u64 md_end;

	if (!efi_enabled(EFI_MEMMAP) || efi_mem_desc_lookup(start, &md))
		goto out;

	md_end = md.phys_addr + (md.num_pages << EFI_PAGE_SHIFT);
	if (end > md_end)
		goto out;

	attribute &= md.attribute;
	if (attribute) {
		mem_flags |= EFI_MEMORY_WT | EFI_MEMORY_WB;
		mem_flags &= attribute;
	}

out:
	return mem_flags;
}

/*
 * EFI device
 */

struct efidrm_device {
	struct drm_sysfb_device sysfb;
	bool degas_scanout;
	unsigned int degas_preferred_hz;

	/* modesetting */
	u32 formats[DRM_SYSFB_PLANE_NFORMATS(1)];
	struct drm_plane primary_plane;
	struct drm_crtc crtc;
	struct drm_encoder encoder;
	struct drm_connector connector;
};

/*
 * Modesetting
 */

static const u64 efidrm_primary_plane_format_modifiers[] = {
	DRM_SYSFB_PLANE_FORMAT_MODIFIERS,
};

/* Stock n12a_modes[] from panel-xiaomi-n12a-data.h in nyx. */
static const struct drm_display_mode efidrm_degas_modes[] = {
	{ DRM_MODE("1220x2712", DRM_MODE_TYPE_DRIVER,
		   273139, 1220, 1628, 1630, 1634, 0, 2712, 2766, 2776, 2786, 0, 0) },
	{ DRM_MODE("1220x2712", DRM_MODE_TYPE_DRIVER,
		   347526, 1220, 1380, 1382, 1386, 0, 2712, 2766, 2776, 2786, 0, 0) },
	{ DRM_MODE("1220x2712", DRM_MODE_TYPE_DRIVER,
		   463368, 1220, 1380, 1382, 1386, 0, 2712, 2766, 2776, 2786, 0, 0) },
	{ DRM_MODE("1220x2712", DRM_MODE_TYPE_DRIVER,
		   556041, 1220, 1380, 1382, 1386, 0, 2712, 2766, 2776, 2786, 0, 0) },
};

static void efidrm_flush_degas(struct drm_device *dev, unsigned int hz)
{
	struct efidrm_device *efi = container_of(dev, struct efidrm_device, sysfb.dev);
	int ret;

	if (!efi->degas_scanout)
		return;

	ret = degas_disp_flush(hz);
	if (ret)
		dev_warn_ratelimited(dev->dev, "Degas panel update (%u Hz): %d\n", hz, ret);
}

/* HACK(degas): the P2 pipeline needs a complete, unscaled primary plane. */
static void efidrm_copy_rows(void *data, unsigned int first, unsigned int end)
{
	struct drm_plane_state *ps = data;
	struct drm_sysfb_plane_state *sp = to_drm_sysfb_plane_state(ps);
	struct drm_sysfb_device *sysfb = to_drm_sysfb_device(ps->plane->dev);
	struct iosys_map dst = sysfb->fb_addr;
	struct drm_rect clip = ps->dst;

	clip.y1 = first;
	clip.y2 = end;
	iosys_map_incr(&dst, first * sysfb->fb_pitch);
	sp->blit_to_crtc(&dst, &sysfb->fb_pitch, sp->base.data, ps->fb, &clip,
			 &sp->base.fmtcnv_state);
}

static int efidrm_pipeline(struct drm_plane_state *ps, unsigned int hz)
{
	struct drm_device *dev = ps->plane->dev;
	struct drm_sysfb_device *sysfb = to_drm_sysfb_device(dev);
	struct drm_rect screen = DRM_RECT_INIT(0, 0, sysfb->fb_mode.hdisplay,
					       sysfb->fb_mode.vdisplay);
	int ret, idx;

	if (hz != 120 || !ps->visible || ps->src.x1 || ps->src.y1 ||
	    !drm_rect_equals(&ps->dst, &screen))
		return degas_disp_pipeline(0, NULL, NULL);

	ret = drm_gem_fb_begin_cpu_access(ps->fb, DMA_FROM_DEVICE);
	if (ret)
		return -EIO;
	if (drm_dev_enter(dev, &idx)) {
		ret = degas_disp_pipeline(hz, efidrm_copy_rows, ps);
		drm_dev_exit(idx);
	} else {
		ret = -ENODEV;
	}
	drm_gem_fb_end_cpu_access(ps->fb, DMA_FROM_DEVICE);
	return ret;
}

static void efidrm_plane_update(struct drm_plane *plane, struct drm_atomic_commit *state)
{
	struct drm_plane_state *plane_state = drm_atomic_get_new_plane_state(state, plane);
	struct drm_crtc_state *crtc_state = drm_atomic_get_new_crtc_state(state, plane_state->crtc);
	struct efidrm_device *efi = container_of(plane->dev, struct efidrm_device, sysfb.dev);
	unsigned int hz = drm_mode_vrefresh(&crtc_state->mode);
	int ret;

	if (efi->degas_scanout) {
		ret = efidrm_pipeline(plane_state, hz);
		if (ret != -EOPNOTSUPP) {
			if (ret)
				drm_err_ratelimited(plane->dev, "Degas pipeline failed: %d\n", ret);
			return;
		}
	}
	drm_sysfb_plane_helper_atomic_update(plane, state);
	efidrm_flush_degas(plane->dev, hz);
}

static void efidrm_plane_disable(struct drm_plane *plane, struct drm_atomic_commit *state)
{
	struct efidrm_device *efi = container_of(plane->dev, struct efidrm_device, sysfb.dev);

	if (efi->degas_scanout && degas_disp_pipeline(0, NULL, NULL) != -EOPNOTSUPP)
		return;
	drm_sysfb_plane_helper_atomic_disable(plane, state);
	efidrm_flush_degas(plane->dev, 0);
}

static const struct drm_plane_helper_funcs efidrm_primary_plane_helper_funcs = {
	.begin_fb_access = drm_sysfb_plane_helper_begin_fb_access,
	.end_fb_access = drm_gem_end_shadow_fb_access,
	.atomic_check = drm_sysfb_plane_helper_atomic_check,
	.atomic_update = efidrm_plane_update,
	.atomic_disable = efidrm_plane_disable,
	.get_scanout_buffer = drm_sysfb_plane_helper_get_scanout_buffer,
};

static const struct drm_plane_funcs efidrm_primary_plane_funcs = {
	DRM_SYSFB_PLANE_FUNCS,
	.destroy = drm_plane_cleanup,
};

static enum drm_mode_status efidrm_mode_valid(struct drm_crtc *crtc,
					      const struct drm_display_mode *mode)
{
	struct efidrm_device *efi = container_of(crtc, struct efidrm_device, crtc);
	unsigned int i;

	if (!efi->degas_preferred_hz)
		return drm_sysfb_crtc_helper_mode_valid(crtc, mode);

	for (i = 0; i < ARRAY_SIZE(efidrm_degas_modes); i++)
		if (drm_mode_equal(mode, &efidrm_degas_modes[i]))
			return MODE_OK;

	return MODE_BAD;
}

static const struct drm_crtc_helper_funcs efidrm_crtc_helper_funcs = {
	.mode_valid = efidrm_mode_valid,
	.atomic_check = drm_sysfb_crtc_helper_atomic_check,
};

static const struct drm_crtc_funcs efidrm_crtc_funcs = {
	DRM_SYSFB_CRTC_FUNCS,
	.destroy = drm_crtc_cleanup,
};

static const struct drm_encoder_funcs efidrm_encoder_funcs = {
	.destroy = drm_encoder_cleanup,
};

static int efidrm_get_modes(struct drm_connector *connector)
{
	struct efidrm_device *efi = container_of(connector, struct efidrm_device, connector);
	unsigned int i;

	if (!efi->degas_preferred_hz)
		return drm_sysfb_connector_helper_get_modes(connector);

	connector->display_info.width_mm = 71;
	connector->display_info.height_mm = 153;
	for (i = 0; i < ARRAY_SIZE(efidrm_degas_modes); i++) {
		struct drm_display_mode *mode;

		mode = drm_mode_duplicate(connector->dev, &efidrm_degas_modes[i]);
		if (!mode)
			break;
		if (drm_mode_vrefresh(mode) == efi->degas_preferred_hz)
			mode->type |= DRM_MODE_TYPE_PREFERRED;
		drm_mode_probed_add(connector, mode);
	}
	return i;
}

static const struct drm_connector_helper_funcs efidrm_connector_helper_funcs = {
	.get_modes = efidrm_get_modes,
};

static const struct drm_connector_funcs efidrm_connector_funcs = {
	DRM_SYSFB_CONNECTOR_FUNCS,
	.destroy = drm_connector_cleanup,
};

static const struct drm_mode_config_funcs efidrm_mode_config_funcs = {
	DRM_SYSFB_MODE_CONFIG_FUNCS,
};

/*
 * Init / Cleanup
 */

static struct efidrm_device *efidrm_device_create(struct drm_driver *drv,
						  struct platform_device *pdev)
{
	const struct sysfb_display_info *dpy;
	const struct screen_info *si;
	const struct drm_format_info *format;
	int width, height, stride;
	s64 vsize;
	u64 mem_flags;
	struct resource resbuf;
	struct resource *res;
	struct efidrm_device *efi;
	struct drm_sysfb_device *sysfb;
	struct drm_device *dev;
	struct resource *mem = NULL;
	struct drm_plane *primary_plane;
	struct drm_crtc *crtc;
	struct drm_encoder *encoder;
	struct drm_connector *connector;
	unsigned long max_width, max_height;
	int connector_type = DRM_MODE_CONNECTOR_Unknown;
	size_t nformats;
	int ret;

	dpy = dev_get_platdata(&pdev->dev);
	if (!dpy)
		return ERR_PTR(-ENODEV);
	si = &dpy->screen;

	if (screen_info_video_type(si) != VIDEO_TYPE_EFI)
		return ERR_PTR(-ENODEV);

	/*
	 * EFI DRM driver
	 */

	efi = devm_drm_dev_alloc(&pdev->dev, drv, struct efidrm_device, sysfb.dev);
	if (IS_ERR(efi))
		return ERR_CAST(efi);
	sysfb = &efi->sysfb;
	dev = &sysfb->dev;
	platform_set_drvdata(pdev, dev);

	/*
	 * Hardware settings
	 */

	format = efidrm_get_format_si(dev, si);
	if (!format)
		return ERR_PTR(-EINVAL);
	width = drm_sysfb_get_width_si(dev, si);
	if (width < 0)
		return ERR_PTR(width);
	height = drm_sysfb_get_height_si(dev, si);
	if (height < 0)
		return ERR_PTR(height);
	res = drm_sysfb_get_memory_si(dev, si, &resbuf);
	if (!res)
		return ERR_PTR(-EINVAL);
	stride = drm_sysfb_get_stride_si(dev, si, format, width, height, resource_size(res));
	if (stride < 0)
		return ERR_PTR(stride);
	vsize = drm_sysfb_get_visible_size_si(dev, si, height, stride, resource_size(res));
	if (vsize < 0)
		return ERR_PTR(vsize);

	drm_dbg(dev, "framebuffer format=%p4cc, size=%dx%d, stride=%d bytes\n",
		&format->format, width, height, stride);

#if defined(CONFIG_FIRMWARE_EDID)
	if (drm_edid_header_is_valid(dpy->edid.dummy) == 8)
		sysfb->edid = dpy->edid.dummy;
#endif
	sysfb->fb_mode = drm_sysfb_mode(width, height, 0, 0);
	sysfb->fb_format = format;
	sysfb->fb_pitch = stride;

	/* HACK(degas): borrow the firmware scanout and reuse the DSI refresh. */
	efi->degas_scanout = degas_disp_matches(res->start, width, height, stride);
	if (efi->degas_scanout) {
		void *screen_base = degas_disp_scanout();

		if (!screen_base)
			return ERR_PTR(-EPROBE_DEFER);

		iosys_map_set_vaddr(&sysfb->fb_addr, screen_base);
		switch (degas_disp_panel()) {
		case DEGAS_PANEL_36_P2:
			efi->degas_preferred_hz = 144;
			break;
		case DEGAS_PANEL_42:
			efi->degas_preferred_hz = 60;
			break;
		case DEGAS_PANEL_42_FIXED:
			sysfb->fb_mode = drm_sysfb_mode(width, height, 71, 153);
			break;
		default:
			break;
		}
	}

	/*
	 * Memory management
	 */

	ret = devm_aperture_acquire_for_platform_device(pdev, res->start, vsize);
	if (ret) {
		drm_err(dev, "could not acquire memory range %pr: %d\n", res, ret);
		return ERR_PTR(ret);
	}

	drm_dbg(dev, "using I/O memory framebuffer at %pr\n", res);

	mem = devm_request_mem_region(&pdev->dev, res->start, vsize, drv->name);
	if (!mem) {
		/*
		 * We cannot make this fatal. Sometimes this comes from magic
		 * spaces our resource handlers simply don't know about. Use
		 * the I/O-memory resource as-is and try to map that instead.
		 */
		drm_warn(dev, "could not acquire memory region %pr\n", res);
		mem = res;
	}

	if (efi->degas_scanout)
		goto modeset;

	mem_flags = efidrm_get_mem_flags(dev, res->start, vsize);
	if (mem_flags & EFI_MEMORY_WC) {
		void __iomem *screen_base = devm_ioremap_wc(&pdev->dev, mem->start,
							    resource_size(mem));

		if (!screen_base)
			return ERR_PTR(-ENXIO);
		iosys_map_set_vaddr_iomem(&sysfb->fb_addr, screen_base);
	} else if (mem_flags & EFI_MEMORY_UC) {
		void __iomem *screen_base = devm_ioremap(&pdev->dev, mem->start,
							 resource_size(mem));

		if (!screen_base)
			return ERR_PTR(-ENXIO);
		iosys_map_set_vaddr_iomem(&sysfb->fb_addr, screen_base);
	} else if (mem_flags & EFI_MEMORY_WT) {
		void *screen_base = devm_memremap(&pdev->dev, mem->start,
						  resource_size(mem), MEMREMAP_WT);

		if (IS_ERR(screen_base))
			return ERR_CAST(screen_base);
		iosys_map_set_vaddr(&sysfb->fb_addr, screen_base);
	} else if (mem_flags & EFI_MEMORY_WB) {
		void *screen_base = devm_memremap(&pdev->dev, mem->start,
						  resource_size(mem), MEMREMAP_WB);

		if (IS_ERR(screen_base))
			return ERR_CAST(screen_base);
		iosys_map_set_vaddr(&sysfb->fb_addr, screen_base);
	} else {
		drm_err(dev, "invalid mem_flags: 0x%llx\n", mem_flags);
		return ERR_PTR(-EINVAL);
	}

modeset:
	/*
	 * Modesetting
	 */

	ret = drmm_mode_config_init(dev);
	if (ret)
		return ERR_PTR(ret);

	max_width = max_t(unsigned long, width, DRM_SHADOW_PLANE_MAX_WIDTH);
	max_height = max_t(unsigned long, height, DRM_SHADOW_PLANE_MAX_HEIGHT);

	dev->mode_config.min_width = width;
	dev->mode_config.max_width = max_width;
	dev->mode_config.min_height = height;
	dev->mode_config.max_height = max_height;
	dev->mode_config.preferred_depth = format->depth;
	dev->mode_config.funcs = &efidrm_mode_config_funcs;

	/* Primary plane */

	nformats = drm_sysfb_build_fourcc_list(dev, &format->format, 1,
					       efi->formats, ARRAY_SIZE(efi->formats));

	primary_plane = &efi->primary_plane;
	ret = drm_universal_plane_init(dev, primary_plane, 0, &efidrm_primary_plane_funcs,
				       efi->formats, nformats,
				       efidrm_primary_plane_format_modifiers,
				       DRM_PLANE_TYPE_PRIMARY, NULL);
	if (ret)
		return ERR_PTR(ret);
	drm_plane_helper_add(primary_plane, &efidrm_primary_plane_helper_funcs);
	drm_plane_enable_fb_damage_clips(primary_plane);

	/* CRTC */

	crtc = &efi->crtc;
	ret = drm_crtc_init_with_planes(dev, crtc, primary_plane, NULL,
					&efidrm_crtc_funcs, NULL);
	if (ret)
		return ERR_PTR(ret);
	drm_crtc_helper_add(crtc, &efidrm_crtc_helper_funcs);

	/* Encoder */

	encoder = &efi->encoder;
	ret = drm_encoder_init(dev, encoder, &efidrm_encoder_funcs,
			       DRM_MODE_ENCODER_NONE, NULL);
	if (ret)
		return ERR_PTR(ret);
	encoder->possible_crtcs = drm_crtc_mask(crtc);

	/* Connector */

	/* HACK(degas): the verified firmware scanout feeds the built-in DSI panel. */
	if (efi->degas_scanout)
		connector_type = DRM_MODE_CONNECTOR_DSI;

	connector = &efi->connector;
	ret = drm_connector_init(dev, connector, &efidrm_connector_funcs,
				 connector_type);
	if (ret)
		return ERR_PTR(ret);
	drm_connector_helper_add(connector, &efidrm_connector_helper_funcs);
	drm_connector_set_panel_orientation_with_quirk(connector,
						       DRM_MODE_PANEL_ORIENTATION_UNKNOWN,
						       width, height);
	if (sysfb->edid)
		drm_connector_attach_edid_property(connector);

	ret = drm_connector_attach_encoder(connector, encoder);
	if (ret)
		return ERR_PTR(ret);

	drm_mode_config_reset(dev);

	return efi;
}

/*
 * DRM driver
 */

DEFINE_DRM_GEM_FOPS(efidrm_fops);

static struct drm_driver efidrm_driver = {
	DRM_GEM_SHMEM_DRIVER_OPS,
	DRM_FBDEV_SHMEM_DRIVER_OPS,
	.name			= DRIVER_NAME,
	.desc			= DRIVER_DESC,
	.major			= DRIVER_MAJOR,
	.minor			= DRIVER_MINOR,
	.driver_features	= DRIVER_ATOMIC | DRIVER_GEM | DRIVER_MODESET,
	.fops			= &efidrm_fops,
};

/*
 * Platform driver
 */

static int efidrm_pm_suspend(struct device *dev)
{
	struct drm_device *drm = dev_get_drvdata(dev);

	return drm_mode_config_helper_suspend(drm);
}

static int efidrm_pm_resume(struct device *dev)
{
	struct drm_device *drm = dev_get_drvdata(dev);

	return drm_mode_config_helper_resume(drm);
}

static DEFINE_SIMPLE_DEV_PM_OPS(efidrm_pm_ops, efidrm_pm_suspend, efidrm_pm_resume);

static int efidrm_probe(struct platform_device *pdev)
{
	struct efidrm_device *efi;
	struct drm_sysfb_device *sysfb;
	struct drm_device *dev;
	int ret;

	efi = efidrm_device_create(&efidrm_driver, pdev);
	if (IS_ERR(efi))
		return PTR_ERR(efi);
	sysfb = &efi->sysfb;
	dev = &sysfb->dev;

	ret = drm_dev_register(dev, 0);
	if (ret)
		return ret;

	drm_client_setup(dev, sysfb->fb_format);

	return 0;
}

static void efidrm_remove(struct platform_device *pdev)
{
	struct drm_device *dev = platform_get_drvdata(pdev);

	drm_dev_unplug(dev);
}

static struct platform_driver efidrm_platform_driver = {
	.driver = {
		.name = "efi-framebuffer",
		.pm = pm_sleep_ptr(&efidrm_pm_ops),
	},
	.probe = efidrm_probe,
	.remove = efidrm_remove,
};

module_platform_driver(efidrm_platform_driver);

MODULE_DESCRIPTION(DRIVER_DESC);
MODULE_LICENSE("GPL");

// SPDX-License-Identifier: GPL-2.0-only
/* HACK(degas): GPU bring-up on the existing LK -> UEFI boot path. */

#include <linux/libfdt.h>

#include "efistub.h"

/* LK describes the Mali registers and five interrupt routes in this order. */
static const u32 mali_reg[] = { 0, 0x13000000, 0, 0x480000 };
static const u32 mali_irq[] = {
	0, 586, 4, 0, 0, 585, 4, 0, 0, 584, 4, 0, 0, 587, 4, 0, 0, 588, 4, 0,
};
static const u32 gpueb_reg[] = {
	0, 0x13c00000, 0, 0x30000,
	0, 0x13c2fd1c, 0, 0x64,
	0, 0x13c60000, 0, 0x2000,
	0, 0x13c2fd80, 0, 0x280,
	0, 0x13c62004, 0, 4,
	0, 0x13c62074, 0, 4,
	0, 0x13c62000, 0, 4,
	0, 0x13c62078, 0, 4,
};
static const u32 gpueb_irq[] = { 0, 588, 4, 0 };

static int degas_gpu_phandle(void *fdt, int node, u32 *phandle)
{
	int ret;

	*phandle = fdt_get_phandle(fdt, node);
	if (*phandle)
		return 0;

	ret = fdt_generate_phandle(fdt, phandle);
	if (ret)
		return ret;

	return fdt_setprop_u32(fdt, node, "phandle", *phandle);
}

static bool degas_fdt_cells_equal(const void *fdt, int node, const char *name,
				 const u32 *expected, unsigned int count)
{
	const fdt32_t *cells;
	int len;

	cells = fdt_getprop(fdt, node, name, &len);
	if (!cells || len != count * sizeof(*cells))
		return false;

	for (unsigned int i = 0; i < count; i++)
		if (fdt32_to_cpu(cells[i]) != expected[i])
			return false;

	return true;
}

static int degas_fdt_set_cells(void *fdt, int node, const char *name,
			      const u32 *values, unsigned int count)
{
	fdt32_t cells[12];

	if (count > ARRAY_SIZE(cells))
		return -FDT_ERR_BADVALUE;

	for (unsigned int i = 0; i < count; i++)
		cells[i] = cpu_to_fdt32(values[i]);

	return fdt_setprop(fdt, node, name, cells, count * sizeof(*cells));
}

static int degas_gpu_reserved_memory(void *fdt, u32 *phandle)
{
	static const u32 reg[] = { 0, 0x7fe70000, 0, 0x180000 };
	int parent = fdt_path_offset(fdt, "/reserved-memory");
	int found = -FDT_ERR_NOTFOUND;
	int node;

	if (parent < 0)
		return parent;

	fdt_for_each_subnode(node, fdt, parent) {
		if (fdt_node_check_compatible(fdt, node, "mediatek,me_GPUEB_SHARED"))
			continue;

		if (found >= 0 ||
		    !degas_fdt_cells_equal(fdt, node, "reg", reg, ARRAY_SIZE(reg)) ||
		    !fdt_getprop(fdt, node, "no-map", NULL))
			return -FDT_ERR_BADVALUE;

		found = node;
	}

	if (node != -FDT_ERR_NOTFOUND)
		return node;
	if (found < 0)
		return found;

	return degas_gpu_phandle(fdt, found, phandle);
}

static int degas_gpu_add_mailbox(void *fdt, int soc, u32 *phandle)
{
	static const u32 reg[] = { 0, 0x13c2fd80, 0, 0x280, 0, 0x13c62000, 0, 0x7c };
	static const char reg_names[] = "data\0ctl";
	int node, ret;

	node = fdt_add_subnode(fdt, soc, "mailbox@13c2fd80");
	if (node < 0)
		return node;

	ret = fdt_setprop_string(fdt, node, "compatible", "mediatek,mt6897-gpueb-mbox");
	ret = ret ?: degas_fdt_set_cells(fdt, node, "reg", reg, ARRAY_SIZE(reg));
	ret = ret ?: fdt_setprop(fdt, node, "reg-names", reg_names, sizeof(reg_names));
	ret = ret ?: degas_fdt_set_cells(fdt, node, "interrupts", gpueb_irq,
					 ARRAY_SIZE(gpueb_irq));
	ret = ret ?: fdt_setprop_u32(fdt, node, "#mbox-cells", 1);
	return ret ?: degas_gpu_phandle(fdt, node, phandle);
}

static int degas_gpu_add_power(void *fdt, int soc, u32 shared, u32 mailbox,
			       u32 *power, u32 *shader)
{
	static const u32 reg[] = { 0, 0x13c2fd1c, 0, 0x64 };
	u32 mboxes[] = { mailbox, 1 };
	int node, cell, ret;

	node = fdt_add_subnode(fdt, soc, "power-controller@13c2fd1c");
	if (node < 0)
		return node;

	ret = fdt_setprop_string(fdt, node, "compatible", "mediatek,mt6897-gpufreq");
	ret = ret ?: degas_fdt_set_cells(fdt, node, "reg", reg, ARRAY_SIZE(reg));
	ret = ret ?: degas_fdt_set_cells(fdt, node, "mboxes", mboxes, ARRAY_SIZE(mboxes));
	ret = ret ?: fdt_setprop_string(fdt, node, "mbox-names", "gpufreq");
	ret = ret ?: fdt_setprop_u32(fdt, node, "memory-region", shared);
	ret = ret ?: fdt_setprop_u32(fdt, node, "#clock-cells", 1);
	ret = ret ?: fdt_setprop_u32(fdt, node, "#power-domain-cells", 0);
	ret = ret ?: fdt_setprop_u32(fdt, node, "#nvmem-cell-cells", 0);
	ret = ret ?: degas_gpu_phandle(fdt, node, power);
	if (ret)
		return ret;

	cell = fdt_add_subnode(fdt, node, "shader-present");
	if (cell < 0)
		return cell;

	return degas_gpu_phandle(fdt, cell, shader);
}

static int degas_gpu_add_mali(void *fdt, int soc, u32 power, u32 shader)
{
	static const char compatible[] = "mediatek,mt6897-mali\0arm,mali-valhall-csf";
	static const char irq_names[] = "job\0mmu\0gpu";
	u32 clocks[] = { power, 0 };
	int node, ret;

	node = fdt_add_subnode(fdt, soc, "gpu@13000000");
	if (node < 0)
		return node;

	ret = fdt_setprop(fdt, node, "compatible", compatible, sizeof(compatible));
	ret = ret ?: degas_fdt_set_cells(fdt, node, "reg", mali_reg, ARRAY_SIZE(mali_reg));
	ret = ret ?: degas_fdt_set_cells(fdt, node, "interrupts", mali_irq, 12);
	ret = ret ?: fdt_setprop(fdt, node, "interrupt-names", irq_names, sizeof(irq_names));
	ret = ret ?: degas_fdt_set_cells(fdt, node, "clocks", clocks, ARRAY_SIZE(clocks));
	ret = ret ?: fdt_setprop_string(fdt, node, "clock-names", "core");
	ret = ret ?: fdt_setprop_u32(fdt, node, "power-domains", power);
	ret = ret ?: fdt_setprop_u32(fdt, node, "nvmem-cells", shader);
	return ret ?: fdt_setprop_string(fdt, node, "nvmem-cell-names", "shader-present");
}

int efi_degas_gpu_fdt(void *fdt)
{
	static const u32 two[] = { 2 };
	u32 shared, mailbox, power, shader;
	int soc, mali, gpueb, ret;

	if (fdt_node_check_compatible(fdt, 0, "mediatek,MT6897"))
		return -FDT_ERR_BADVALUE;

	mali = fdt_path_offset(fdt, "/soc/mali@13000000");
	gpueb = fdt_path_offset(fdt, "/soc/gpueb@13c00000");
	if (mali < 0 || gpueb < 0 ||
	    fdt_node_check_compatible(fdt, mali, "mediatek,mali") ||
	    fdt_node_check_compatible(fdt, gpueb, "mediatek,gpueb"))
		return -FDT_ERR_NOTFOUND;

	if (!degas_fdt_cells_equal(fdt, mali, "reg", mali_reg, ARRAY_SIZE(mali_reg)) ||
	    !degas_fdt_cells_equal(fdt, mali, "interrupts", mali_irq,
				   ARRAY_SIZE(mali_irq)) ||
	    !degas_fdt_cells_equal(fdt, gpueb, "reg", gpueb_reg,
				   ARRAY_SIZE(gpueb_reg)) ||
	    !degas_fdt_cells_equal(fdt, gpueb, "interrupts", gpueb_irq,
				   ARRAY_SIZE(gpueb_irq)))
		return -FDT_ERR_BADVALUE;

	ret = degas_gpu_reserved_memory(fdt, &shared);
	if (ret)
		return ret;

	soc = fdt_path_offset(fdt, "/soc");
	if (soc < 0)
		return soc;
	if (!degas_fdt_cells_equal(fdt, soc, "#address-cells", two, 1) ||
	    !degas_fdt_cells_equal(fdt, soc, "#size-cells", two, 1))
		return -FDT_ERR_BADNCELLS;

	ret = degas_gpu_add_mailbox(fdt, soc, &mailbox);
	ret = ret ?: degas_gpu_add_power(fdt, soc, shared, mailbox, &power, &shader);
	ret = ret ?: degas_gpu_add_mali(fdt, soc, power, shader);
	if (ret)
		return ret;

	mali = fdt_path_offset(fdt, "/soc/mali@13000000");
	if (mali < 0)
		return mali;

	return fdt_setprop_string(fdt, mali, "status", "disabled");
}

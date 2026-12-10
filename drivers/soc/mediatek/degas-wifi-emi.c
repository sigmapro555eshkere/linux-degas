// SPDX-License-Identifier: GPL-2.0-only
/* HACK(degas): one-shot diagnostic for the stock LK Wi-Fi firmware handoff. */
#define pr_fmt(fmt) "degas-wifi-emi: " fmt

#include <linux/init.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/printk.h>
#include <linux/string.h>

#include <asm/pgtable.h>

#define CONNSYS_EMI_BASE		0x87e00000
#define CONNSYS_EMI_RESERVED_SIZE	0xd00000
#define CONNSYS_EMI_SIZE		0xc00000

/* kalGetFwVerOffset() in the stock degas WLAN module. */
#define FW_MANIFEST_POINTER		0xb00024
#define FW_MANIFEST_POINTER_MASK	0xffffff

/* LK loads the partition payload after RO BT and GNSS in CONN_RO. */
#define FW_LK_MANIFEST_OFFSET		(0x2e0000 + 0xa0000 + 0x2d9c4)

static const char stock_manifest[] __initconst =
	"t-neptune-sp-soc7_0-2410-tc8sp-PONSOT_SOC7_0_E1_ASIC-20240618160842";

static void __init check_manifest(phys_addr_t base, u32 offset,
				  const char *source)
{
	char manifest[sizeof(stock_manifest)];
	void __iomem *addr;

	if (!offset || offset > CONNSYS_EMI_SIZE - sizeof(manifest)) {
		pr_info("%s manifest offset %#x outside readable range\n",
			source, offset);
		return;
	}

	addr = __ioremap_prot(base + offset, sizeof(manifest),
			     pgprot_writecombine(PAGE_KERNEL_RO));
	if (!addr) {
		pr_warn("could not map %s manifest at %#x\n", source, offset);
		return;
	}

	memcpy_fromio(manifest, addr, sizeof(manifest));
	iounmap(addr);

	if (!memcmp(manifest, stock_manifest, sizeof(manifest) - 1))
		pr_info("%s manifest at %#x matches %s\n", source, offset,
			stock_manifest);
	else
		pr_info("%s manifest at %#x does not match stock version\n",
			source, offset);
}

static int __init degas_wifi_emi_init(void)
{
	struct device_node *node __free(device_node) = NULL;
	struct reserved_mem *memory;
	void __iomem *addr;
	u32 pointer, offset;

	if (!of_machine_is_compatible("mediatek,MT6897"))
		return 0;

	node = of_find_compatible_node(NULL, NULL,
				       "mediatek,consys_emi_reserved");
	memory = node ? of_reserved_mem_lookup(node) : NULL;
	if (!memory || memory->base != CONNSYS_EMI_BASE ||
	    memory->size != CONNSYS_EMI_RESERVED_SIZE ||
	    !of_property_present(node, "no-map") ||
	    of_property_present(node, "reusable")) {
		pr_warn("expected CONNSYS EMI reservation missing\n");
		return 0;
	}

	pr_info("checking stock WLAN handoff in reserved DRAM\n");
	addr = __ioremap_prot(memory->base + FW_MANIFEST_POINTER, sizeof(pointer),
			     pgprot_writecombine(PAGE_KERNEL_RO));
	if (!addr) {
		pr_warn("could not map manifest pointer\n");
		return 0;
	}

	pointer = readl(addr);
	iounmap(addr);
	offset = pointer & FW_MANIFEST_POINTER_MASK;
	pr_info("manifest pointer %#010x\n", pointer);

	check_manifest(memory->base, FW_LK_MANIFEST_OFFSET, "LK payload");
	if (offset != FW_LK_MANIFEST_OFFSET)
		check_manifest(memory->base, offset, "published");

	return 0;
}
late_initcall(degas_wifi_emi_init);

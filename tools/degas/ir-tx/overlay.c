// SPDX-License-Identifier: GPL-2.0-only
#include <dt-bindings/pinctrl/mt65xx.h>
#include <linux/module.h>
#include <linux/of.h>

extern const u8 __dtbo_ir_led_begin[], __dtbo_ir_led_end[];
static int overlay_id;

static int __init degas_ir_tx_init(void)
{
	struct device_node *vendor_ir __free(device_node) =
		of_find_node_by_path("/soc/irtx-pwm");
	struct device_node *idle __free(device_node) =
		of_parse_phandle(vendor_ir, "pinctrl-0", 0);
	struct device_node *pins __free(device_node) =
		of_get_child_by_name(idle, "pins_cmd_dat");
	struct device_node *pio __free(device_node) = of_get_parent(idle);
	u32 mux;
	int ret;

	/* Match the stock degas IR wiring before assigning GPIO119. */
	if (!of_device_is_compatible(vendor_ir, "mediatek,irtx-pwm") ||
	    !of_device_is_available(vendor_ir) ||
	    !of_device_is_compatible(pio, "mediatek,mt6897-pinctrl") ||
	    of_property_read_u32(pins, "pinmux", &mux) ||
	    mux != MTK_PIN_NO(119) || !of_property_read_bool(pins, "output-low"))
		return -ENODEV;

	ret = of_overlay_fdt_apply(__dtbo_ir_led_begin,
				   __dtbo_ir_led_end - __dtbo_ir_led_begin,
				   &overlay_id, NULL);
	if (ret && overlay_id)
		of_overlay_remove(&overlay_id);

	return ret;
}

static void __exit degas_ir_tx_exit(void)
{
	of_overlay_remove(&overlay_id);
}

module_init(degas_ir_tx_init);
module_exit(degas_ir_tx_exit);
MODULE_SOFTDEP("pre: gpio-ir-tx");
MODULE_DESCRIPTION("Xiaomi 14T infrared transmitter on the LK device tree");
MODULE_LICENSE("GPL");

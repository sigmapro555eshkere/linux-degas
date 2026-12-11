// SPDX-License-Identifier: GPL-2.0-only
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>

extern const u8 __dtbo_nfc_begin[], __dtbo_nfc_end[];
static int overlay_id;

static bool lk_gpio_matches(struct device_node *node, const char *prop,
			    const struct device_node *pio, u32 pin)
{
	struct of_phandle_args gpio;
	bool matches;

	if (of_parse_phandle_with_fixed_args(node, prop, 2, 0, &gpio))
		return false;

	matches = gpio.np == pio && gpio.args[0] == pin && !gpio.args[1];
	of_node_put(gpio.np);
	return matches;
}

static int __init degas_nfc_init(void)
{
	struct device_node *bus __free(device_node) =
		of_find_node_by_path("/i2c@11f00000");
	struct device_node *nfc __free(device_node) =
		of_find_node_by_path("/i2c@11f00000/nxp@28");
	struct device_node *pio __free(device_node) =
		of_find_node_by_path("/soc/pinctrl@10005000");
	struct i2c_adapter *adapter;
	u32 addr, scl, sda;
	int ret;

	if (!of_device_is_compatible(bus, "mediatek,mt6897-i2c") ||
	    !of_device_is_compatible(pio, "mediatek,mt6897-pinctrl") ||
	    !of_device_is_compatible(nfc, "qcom,nq-nci") ||
	    !of_device_is_available(bus) || !of_device_is_available(nfc) ||
	    of_property_read_u32(bus, "scl-gpio-id", &scl) || scl != 143 ||
	    of_property_read_u32(bus, "sda-gpio-id", &sda) || sda != 144 ||
	    of_property_read_u32(nfc, "reg", &addr) || addr != 0x28 ||
	    !lk_gpio_matches(nfc, "qcom,nq-irq", pio, 37) ||
	    !lk_gpio_matches(nfc, "qcom,nq-ven", pio, 38) ||
	    !lk_gpio_matches(nfc, "qcom,nq-clkreq", pio, 84)) {
		pr_err("degas-nfc: LK NFC wiring did not match\n");
		return -ENODEV;
	}

	adapter = of_find_i2c_adapter_by_node(bus);
	if (adapter) {
		put_device(&adapter->dev);
		pr_err("degas-nfc: native I2C3 already owns the bus\n");
		return -EBUSY;
	}

	ret = of_overlay_fdt_apply(__dtbo_nfc_begin,
				   __dtbo_nfc_end - __dtbo_nfc_begin,
				   &overlay_id, NULL);
	if (ret && overlay_id)
		of_overlay_remove(&overlay_id);

	return ret;
}

static void __exit degas_nfc_exit(void)
{
	of_overlay_remove(&overlay_id);
}

module_init(degas_nfc_init);
module_exit(degas_nfc_exit);
MODULE_SOFTDEP("pre: nxp-nci_i2c");
MODULE_DESCRIPTION("Xiaomi 14T NFC on the LK device tree");
MODULE_LICENSE("GPL");

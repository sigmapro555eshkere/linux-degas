// SPDX-License-Identifier: GPL-2.0-only
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

static struct platform_device *speaker;

static int __init degas_speaker_enable(void)
{
	struct device_node *stock __free(device_node) =
		of_find_node_by_path("/i2c@11280000/aw882xx_smartpa@34");
	struct gpio_desc *reset;
	int ret;

	if (!stock || !of_device_is_compatible(stock, "awinic,aw882xx_smartpa"))
		return -ENODEV;

	speaker = platform_device_register_simple("degas-speaker-enable", PLATFORM_DEVID_NONE,
						  NULL, 0);
	if (IS_ERR(speaker))
		return PTR_ERR(speaker);

	/* HACK(degas): vote through the LK node's GPIO64 proxy and keep the panel's direction. */
	reset = devm_fwnode_gpiod_get_index(&speaker->dev, of_fwnode_handle(stock),
					   "reset", 0, GPIOD_ASIS, "speaker-reset-release");
	if (IS_ERR(reset)) {
		ret = PTR_ERR(reset);
		goto fail;
	}
	ret = gpiod_get_direction(reset);
	if (ret) {
		ret = ret < 0 ? ret : -EINVAL;
		goto fail;
	}
	ret = gpiod_set_raw_value_cansleep(reset, 1);
	if (ret)
		goto fail;
	usleep_range(2000, 2500);
	ret = gpiod_get_raw_value_cansleep(reset);
	if (ret != 1) {
		ret = ret < 0 ? ret : -EIO;
		goto fail;
	}

	return 0;

fail:
	platform_device_unregister(speaker);
	return ret;
}

static void __exit degas_speaker_disable(void)
{
	platform_device_unregister(speaker);
}

module_init(degas_speaker_enable);
module_exit(degas_speaker_disable);
MODULE_DESCRIPTION("Xiaomi 14T shared speaker reset release");
MODULE_LICENSE("GPL");

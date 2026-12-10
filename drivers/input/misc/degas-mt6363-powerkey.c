// SPDX-License-Identifier: GPL-2.0-only
#include <linux/input.h>
#include <linux/mfd/mt6363/registers.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

/* MT6363 TOPSTATUS contains the active-low debounce states. */
#define MT6363_PWRKEY_RELEASED	BIT(1)
#define MT6363_HOMEKEY_RELEASED	BIT(3)
#define DEGAS_POWERKEY_POLL_MS	25

static void degas_powerkey_poll(struct input_dev *input)
{
	struct regmap *map = input_get_drvdata(input);
	unsigned int status;
	int ret;

	ret = regmap_read(map, MT6363_TOPSTATUS, &status);
	if (ret) {
		dev_warn_ratelimited(input->dev.parent, "PMIC key read failed: %d\n", ret);
		return;
	}

	input_report_key(input, KEY_POWER, !(status & MT6363_PWRKEY_RELEASED));
	/* The Degas LK tree maps the MT6363 home input to Volume Down. */
	input_report_key(input, KEY_VOLUMEDOWN, !(status & MT6363_HOMEKEY_RELEASED));
	input_sync(input);
}

static int degas_powerkey_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct regmap *map = dev_get_regmap(dev->parent, NULL);
	struct input_dev *input;
	int ret;

	if (!map)
		return -ENODEV;

	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;

	input->name = "Xiaomi 14T power button";
	input->id.bustype = BUS_HOST;
	input_set_drvdata(input, map);
	input_set_capability(input, EV_KEY, KEY_POWER);
	input_set_capability(input, EV_KEY, KEY_VOLUMEDOWN);

	ret = input_setup_polling(input, degas_powerkey_poll);
	if (ret)
		return ret;

	input_set_poll_interval(input, DEGAS_POWERKEY_POLL_MS);
	return input_register_device(input);
}

static struct platform_driver degas_powerkey_driver = {
	.probe = degas_powerkey_probe,
	.driver.name = "degas-mt6363-powerkey",
};
module_platform_driver(degas_powerkey_driver);

MODULE_ALIAS("platform:degas-mt6363-powerkey");
MODULE_DESCRIPTION("Xiaomi 14T MT6363 polled power and volume-down buttons");
MODULE_LICENSE("GPL");

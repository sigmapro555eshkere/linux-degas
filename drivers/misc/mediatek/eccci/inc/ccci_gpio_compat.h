/* SPDX-License-Identifier: GPL-2.0 */
/*
 * of_get_named_gpio() is gone from mainline; the modem still wants the
 * legacy global GPIO number (it is sent to the MD and used for debounce).
 */
#ifndef __CCCI_GPIO_COMPAT_H__
#define __CCCI_GPIO_COMPAT_H__

#include <linux/gpio/driver.h>
#include <linux/of.h>

static inline int ccci_of_get_named_gpio(const struct device_node *np,
					 const char *propname, int index)
{
	struct of_phandle_args args;
	struct gpio_device *gdev;
	int ret;

	ret = of_parse_phandle_with_args(np, propname, "#gpio-cells", index,
					 &args);
	if (ret)
		return ret;
	gdev = gpio_device_find_by_fwnode(of_fwnode_handle(args.np));
	of_node_put(args.np);
	if (!gdev)
		return -EPROBE_DEFER;
	ret = gpio_device_get_base(gdev) + args.args[0];
	gpio_device_put(gdev);
	return ret;
}

#endif

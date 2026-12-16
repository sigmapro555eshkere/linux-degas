// SPDX-License-Identifier: GPL-2.0-only
#include <linux/input.h>
#include <linux/mfd/mt6363/registers.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/suspend.h>
#include <linux/workqueue.h>

/* MT6363 TOPSTATUS contains the active-low debounce states. */
#define MT6363_PWRKEY_RELEASED	BIT(1)
#define MT6363_HOMEKEY_RELEASED	BIT(3)
#define DEGAS_POWERKEY_POLL_MS	25
#define DEGAS_WAKE_POLL_MS	75

struct degas_powerkey {
	struct device *dev;
	struct regmap *map;
	struct delayed_work wake;
	unsigned long deadline;
	bool wait_release;
};

#ifdef CONFIG_SUSPEND
/* HACK(degas): no PMIC IRQ in the LK firmware-owned PMIF configuration.
 * The ordinary input poller is frozen. The degas suspend hook keeps
 * CPU0 in WFI. Pin both the timer and the worker to that CPU, as the
 * other CPUs stop their local tick during PSCI suspend-to-idle.
 */
static unsigned int test_wake_ms;
module_param(test_wake_ms, uint, 0600);
MODULE_PARM_DESC(test_wake_ms, "Optional s2idle wake timeout for testing (0 disables)");

static void degas_powerkey_wake(struct work_struct *work)
{
	struct degas_powerkey *key = container_of(to_delayed_work(work),
						  struct degas_powerkey, wake);
	unsigned int status;
	int ret;

	ret = regmap_read(key->map, MT6363_TOPSTATUS, &status);
	if (ret) {
		dev_warn(key->dev, "PMIC wake read failed: %d\n", ret);
	} else if (!(status & MT6363_PWRKEY_RELEASED) && !key->wait_release) {
		key->wait_release = true;
		dev_info(key->dev, "power key wake\n");
	} else if (key->deadline && time_after_eq(jiffies, key->deadline)) {
		dev_info(key->dev, "s2idle test timeout\n");
	} else {
		if (status & MT6363_PWRKEY_RELEASED)
			key->wait_release = false;
		schedule_delayed_work_on(0, &key->wake, msecs_to_jiffies(DEGAS_WAKE_POLL_MS));
		return;
	}
	pm_wakeup_hard_event(key->dev);
}

static int degas_powerkey_suspend(struct device *dev)
{
	struct degas_powerkey *key = dev_get_drvdata(dev);
	unsigned int timeout = READ_ONCE(test_wake_ms);
	unsigned int status;
	int ret;

	if (pm_suspend_target_state != PM_SUSPEND_TO_IDLE || !device_may_wakeup(dev))
		return 0;
	if (!cpu_online(0))
		return -EBUSY;

	ret = regmap_read(key->map, MT6363_TOPSTATUS, &status);
	if (ret)
		return ret;
	key->wait_release = !(status & MT6363_PWRKEY_RELEASED);
	key->deadline = timeout ? jiffies + msecs_to_jiffies(timeout) : 0;
	schedule_delayed_work_on(0, &key->wake, msecs_to_jiffies(DEGAS_WAKE_POLL_MS));
	return 0;
}

static int degas_powerkey_resume(struct device *dev)
{
	struct degas_powerkey *key = dev_get_drvdata(dev);

	cancel_delayed_work_sync(&key->wake);
	return 0;
}

static const struct dev_pm_ops degas_powerkey_pm = {
	.suspend_late = degas_powerkey_suspend,
	.resume_early = degas_powerkey_resume,
};
#endif

static void degas_powerkey_poll(struct input_dev *input)
{
	struct degas_powerkey *key = input_get_drvdata(input);
	unsigned int status;
	int ret;

	ret = regmap_read(key->map, MT6363_TOPSTATUS, &status);
	if (ret) {
		dev_warn_ratelimited(input->dev.parent, "PMIC key read failed: %d\n", ret);
		return;
	}

	/* Consume a held wake press until released to avoid re-suspending. */
	if (status & MT6363_PWRKEY_RELEASED)
		key->wait_release = false;
	input_report_key(input, KEY_POWER, !key->wait_release &&
			 !(status & MT6363_PWRKEY_RELEASED));
	/* The Degas LK tree maps the MT6363 home input to Volume Down. */
	input_report_key(input, KEY_VOLUMEDOWN, !(status & MT6363_HOMEKEY_RELEASED));
	input_sync(input);
}

static int degas_powerkey_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct regmap *map = dev_get_regmap(dev->parent, NULL);
	struct degas_powerkey *key;
	struct input_dev *input;
	int ret;

	if (!map)
		return -ENODEV;

	key = devm_kzalloc(dev, sizeof(*key), GFP_KERNEL);
	if (!key)
		return -ENOMEM;
	key->dev = dev;
	key->map = map;
	platform_set_drvdata(pdev, key);
#ifdef CONFIG_SUSPEND
	INIT_DELAYED_WORK(&key->wake, degas_powerkey_wake);
	ret = devm_device_init_wakeup(dev);
	if (ret)
		return ret;
#endif

	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;

	input->name = "Xiaomi 14T power button";
	input->id.bustype = BUS_HOST;
	input_set_drvdata(input, key);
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
#ifdef CONFIG_SUSPEND
	.driver.pm = &degas_powerkey_pm,
#endif
};
module_platform_driver(degas_powerkey_driver);

MODULE_ALIAS("platform:degas-mt6363-powerkey");
MODULE_DESCRIPTION("Xiaomi 14T MT6363 polled power and volume-down buttons");
MODULE_LICENSE("GPL");

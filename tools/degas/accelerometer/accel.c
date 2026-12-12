// SPDX-License-Identifier: GPL-2.0-only
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/iio/iio.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_address.h>
#include <linux/of_platform.h>
#include <linux/pinctrl/consumer.h>
#include <linux/platform_device.h>
#include <linux/sizes.h>
#include <linux/unaligned.h>

#define LSM6DSV_WHOAMI		0x0f
#define LSM6DSV_ID		0x70
#define LSM6DSV_CTRL1		0x10
#define LSM6DSV_CTRL3		0x12
#define LSM6DSV_CTRL8		0x17
#define LSM6DSV_OUTX_L_A	0x28
#define LSM6DSV_ODR		GENMASK(3, 0)
#define LSM6DSV_ODR_30HZ	0x04
#define LSM6DSV_IF_INC		BIT(2)
#define LSM6DSV_BDU		BIT(6)
#define LSM6DSV_FS		GENMASK(1, 0)
#define LSM6DSV_SPI_READ		BIT(7)

struct degas_accel {
	struct device *dev;
	struct gpio_desc *cs;
	struct gpio_desc *sck;
	struct gpio_desc *miso;
	struct gpio_desc *mosi;
	struct pinctrl *pinctrl;
	struct pinctrl_state *scp;
	struct mutex lock;
	struct iio_mount_matrix orientation;
	u8 ctrl1;
	u8 ctrl3;
	u8 ctrl8;
};

static int degas_accel_shift(struct degas_accel *accel, u8 tx)
{
	int rx = 0;
	int ret;
	int bit;

	for (bit = 7; bit >= 0; bit--) {
		ret = gpiod_set_value_cansleep(accel->mosi, !!(tx & BIT(bit)));
		if (ret)
			return ret;
		udelay(1);
		ret = gpiod_set_value_cansleep(accel->sck, 1);
		if (ret)
			return ret;
		udelay(1);
		ret = gpiod_get_value_cansleep(accel->miso);
		if (ret < 0)
			return ret;
		rx = (rx << 1) | ret;
		ret = gpiod_set_value_cansleep(accel->sck, 0);
		if (ret)
			return ret;
	}

	return rx;
}

static int degas_accel_transfer(struct degas_accel *accel, u8 reg,
			       u8 *buf, size_t count, bool read)
{
	int ret, idle;
	size_t i;

	ret = gpiod_set_value_cansleep(accel->cs, 1);
	if (ret)
		return ret;
	ret = degas_accel_shift(accel, reg | (read ? LSM6DSV_SPI_READ : 0));
	for (i = 0; ret >= 0 && i < count; i++) {
		ret = degas_accel_shift(accel, read ? 0 : buf[i]);
		if (read && ret >= 0)
			buf[i] = ret;
	}
	idle = gpiod_set_value_cansleep(accel->cs, 0);
	gpiod_set_value_cansleep(accel->sck, 0);

	return ret < 0 ? ret : idle;
}

static int degas_accel_write(struct degas_accel *accel, u8 reg, u8 val)
{
	return degas_accel_transfer(accel, reg, &val, 1, false);
}

static void degas_accel_restore(void *data)
{
	struct degas_accel *accel = data;
	int ret;

	ret = degas_accel_write(accel, LSM6DSV_CTRL1, accel->ctrl1 & ~LSM6DSV_ODR);
	ret |= degas_accel_write(accel, LSM6DSV_CTRL8, accel->ctrl8);
	ret |= degas_accel_write(accel, LSM6DSV_CTRL3, accel->ctrl3);
	ret |= degas_accel_write(accel, LSM6DSV_CTRL1, accel->ctrl1);
	if (ret)
		dev_warn(accel->dev, "failed to restore accelerometer registers\n");
}

static void degas_accel_restore_pins(void *data)
{
	struct degas_accel *accel = data;

	if (pinctrl_select_state(accel->pinctrl, accel->scp))
		dev_warn(accel->dev, "failed to restore SCP SPI1 mux\n");
}

static int degas_accel_read_raw(struct iio_dev *indio_dev,
			       const struct iio_chan_spec *chan, int *val,
			       int *val2, long mask)
{
	struct degas_accel *accel = iio_priv(indio_dev);
	u8 data[6];
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		/* LSM6DSV ±2 g sensitivity: 61 µg/LSB. */
		*val = 0;
		*val2 = 598206;
		return IIO_VAL_INT_PLUS_NANO;
	case IIO_CHAN_INFO_SAMP_FREQ:
		*val = 30;
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_RAW: {
		guard(mutex)(&accel->lock);
		ret = degas_accel_transfer(accel, LSM6DSV_OUTX_L_A, data,
					   sizeof(data), true);
		if (ret)
			return ret;
		*val = (s16)get_unaligned_le16(&data[chan->address]);
		return IIO_VAL_INT;
	}
	default:
		return -EINVAL;
	}
}

static const struct iio_mount_matrix *
degas_accel_get_mount_matrix(const struct iio_dev *indio_dev,
			    const struct iio_chan_spec *chan)
{
	const struct degas_accel *accel = iio_priv(indio_dev);

	return &accel->orientation;
}

static const struct iio_chan_spec_ext_info degas_accel_ext_info[] = {
	IIO_MOUNT_MATRIX(IIO_SHARED_BY_TYPE, degas_accel_get_mount_matrix),
	{ }
};

#define DEGAS_ACCEL_CHANNEL(axis, offset) {				\
	.type = IIO_ACCEL, .modified = 1, .channel2 = IIO_MOD_##axis,	\
	.address = (offset),						\
	.ext_info = degas_accel_ext_info,					\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),			\
	.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE) |		\
				    BIT(IIO_CHAN_INFO_SAMP_FREQ),	\
}

static const struct iio_chan_spec degas_accel_channels[] = {
	DEGAS_ACCEL_CHANNEL(X, 0),
	DEGAS_ACCEL_CHANNEL(Y, 2),
	DEGAS_ACCEL_CHANNEL(Z, 4),
};

static const struct iio_info degas_accel_info = {
	.read_raw = degas_accel_read_raw,
};

static int __init degas_accel_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct degas_accel *accel;
	struct iio_dev *indio_dev;
	u8 id;
	int ret;

	indio_dev = devm_iio_device_alloc(dev, sizeof(*accel));
	if (!indio_dev)
		return -ENOMEM;

	accel = iio_priv(indio_dev);
	accel->dev = dev;
	mutex_init(&accel->lock);
	ret = iio_read_mount_matrix(dev, &accel->orientation);
	if (ret)
		return dev_err_probe(dev, ret, "invalid mount matrix\n");

	accel->pinctrl = devm_pinctrl_get(dev);
	if (IS_ERR(accel->pinctrl))
		return PTR_ERR(accel->pinctrl);
	accel->scp = pinctrl_lookup_state(accel->pinctrl, "scp");
	if (IS_ERR(accel->scp))
		return PTR_ERR(accel->scp);
	ret = devm_add_action_or_reset(dev, degas_accel_restore_pins, accel);
	if (ret)
		return ret;

	accel->cs = devm_gpiod_get(dev, "cs", GPIOD_OUT_LOW);
	if (IS_ERR(accel->cs))
		return dev_err_probe(dev, PTR_ERR(accel->cs), "CS GPIO\n");
	accel->sck = devm_gpiod_get(dev, "sck", GPIOD_OUT_LOW);
	if (IS_ERR(accel->sck))
		return dev_err_probe(dev, PTR_ERR(accel->sck), "SCK GPIO\n");
	accel->miso = devm_gpiod_get(dev, "miso", GPIOD_IN);
	if (IS_ERR(accel->miso))
		return dev_err_probe(dev, PTR_ERR(accel->miso), "MISO GPIO\n");
	accel->mosi = devm_gpiod_get(dev, "mosi", GPIOD_OUT_LOW);
	if (IS_ERR(accel->mosi))
		return dev_err_probe(dev, PTR_ERR(accel->mosi), "MOSI GPIO\n");

	ret = degas_accel_transfer(accel, LSM6DSV_WHOAMI, &id, 1, true);
	if (ret)
		return ret;
	if (id != LSM6DSV_ID)
		return dev_err_probe(dev, -ENODEV, "WHO_AM_I %#x\n", id);

	ret = degas_accel_transfer(accel, LSM6DSV_CTRL1, &accel->ctrl1, 1, true);
	if (!ret)
		ret = degas_accel_transfer(accel, LSM6DSV_CTRL3, &accel->ctrl3, 1, true);
	if (!ret)
		ret = degas_accel_transfer(accel, LSM6DSV_CTRL8, &accel->ctrl8, 1, true);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, degas_accel_restore, accel);
	if (ret)
		return ret;

	ret = degas_accel_write(accel, LSM6DSV_CTRL1, accel->ctrl1 & ~LSM6DSV_ODR);
	if (!ret)
		ret = degas_accel_write(accel, LSM6DSV_CTRL3,
					accel->ctrl3 | LSM6DSV_BDU | LSM6DSV_IF_INC);
	if (!ret)
		ret = degas_accel_write(accel, LSM6DSV_CTRL8, accel->ctrl8 & ~LSM6DSV_FS);
	if (!ret)
		ret = degas_accel_write(accel, LSM6DSV_CTRL1,
					(accel->ctrl1 & ~LSM6DSV_ODR) | LSM6DSV_ODR_30HZ);
	if (ret)
		return ret;

	fsleep(40000);
	indio_dev->name = "lsm6dsv_accel";
	indio_dev->info = &degas_accel_info;
	indio_dev->modes = INDIO_DIRECT_MODE;
	indio_dev->channels = degas_accel_channels;
	indio_dev->num_channels = ARRAY_SIZE(degas_accel_channels);

	return devm_iio_device_register(dev, indio_dev);
}

static const struct of_device_id degas_accel_match[] = {
	{ .compatible = "xiaomi,degas-accelerometer" },
	{ }
};

static struct platform_driver degas_accel_driver = {
	.driver = {
		.name = "degas-accelerometer",
		.of_match_table = degas_accel_match,
	},
};

extern const u8 __dtbo_accelerometer_begin[], __dtbo_accelerometer_end[];
static int overlay_id;

static int __init degas_accel_init(void)
{
	struct device_node *scp __free(device_node) =
		of_find_node_by_path("/scp@1c400000");
	struct platform_device *pdev;
	struct resource res;
	void __iomem *regs;
	bool inactive;
	int index, ret;

	if (!of_device_is_compatible(scp, "mediatek,scp") ||
	    !of_device_is_available(scp))
		return -ENODEV;
	pdev = of_find_device_by_node(scp);
	if (!pdev)
		return -ENODEV;
	device_lock(&pdev->dev);
	inactive = !pdev->dev.driver;
	device_unlock(&pdev->dev);
	put_device(&pdev->dev);
	if (!inactive)
		return -EBUSY;

	index = of_property_match_string(scp, "reg-names", "scp_cfgreg_core0");
	if (index < 0 || of_address_to_resource(scp, index, &res) ||
	    res.start != 0x1cb30000 || resource_size(&res) != SZ_4K)
		return -ENODEV;
	regs = ioremap(res.start, resource_size(&res));
	if (!regs)
		return -ENOMEM;
	/* Status and PC for both harts, as read by the stock SCP driver. */
	inactive = !readl(regs + 0x70) && !readl(regs + 0x80) &&
		   !readl(regs + 0x160) && !readl(regs + 0x170);
	iounmap(regs);
	if (!inactive)
		return -EBUSY;

	ret = of_overlay_fdt_apply(__dtbo_accelerometer_begin,
				   __dtbo_accelerometer_end - __dtbo_accelerometer_begin,
				   &overlay_id, NULL);
	if (!ret) {
		ret = platform_driver_probe(&degas_accel_driver, degas_accel_probe);
		if (!ret)
			return 0;
	}
	if (overlay_id)
		of_overlay_remove(&overlay_id);

	return ret;
}

static void __exit degas_accel_exit(void)
{
	platform_driver_unregister(&degas_accel_driver);
	of_overlay_remove(&overlay_id);
}

module_init(degas_accel_init);
module_exit(degas_accel_exit);
MODULE_SOFTDEP("pre: pinctrl-mt6897");
MODULE_DESCRIPTION("Xiaomi 14T LSM6DSV accelerometer on Fedora #3");
MODULE_LICENSE("GPL");

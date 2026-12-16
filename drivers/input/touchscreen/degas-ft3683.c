// SPDX-License-Identifier: GPL-2.0-only
/*
 * HACK(degas): reuse LK pin setup while MT6897 pinctrl and SPI
 * providers are unavailable. The power and FIFO sequences follow
 * CheckpointDxe/TouchPower.h, TouchSpi.h and PmicRead.h. The FT3683 report
 * layout follows diagnostic/degas/touch/fts_contact.h in the UEFI tree.
 */

#include <linux/bitfield.h>
#include <linux/clk-provider.h>
#include <linux/crc-ccitt.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/jiffies.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/sizes.h>
#include <linux/spmi.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>

#include "degas-touch.h"

#define SPI_CFG0		0x00
#define SPI_CFG1		0x04
#define SPI_TX_DATA		0x10
#define SPI_RX_DATA		0x14
#define SPI_CMD			0x18
#define SPI_STATUS0		0x1c
#define SPI_STATUS1		0x20
#define SPI_PAD_SEL		0x24
#define SPI_CFG2		0x28
#define SPI_CFG3		0x40
#define SPI_ACT			BIT(0)
#define SPI_RESUME		BIT(1)
#define SPI_RESET		BIT(2)
#define SPI_CS_POL		BIT(7)
#define SPI_DMA			GENMASK(11, 10)
#define SPI_BASE_CMD		(GENMASK(13, 12) | GENMASK(19, 18) | GENMASK(23, 22))

#define CLK_SPI2_MUX		GENMASK(26, 24)
#define CLK_SPI2_PWR_DOWN	BIT(31)
#define CLK_SPI2_FIELD		(CLK_SPI2_MUX | CLK_SPI2_PWR_DOWN)
#define CLK_SPI2_GATE		BIT(14)
#define CLK_SPI2_UPDATE		BIT(13)
#define DEGAS_GPIO_BASE		0x10005000
#define GPIO_RESET		BIT(28)
#define GPIO_AVDD		BIT(9)
#define GPIO_RESET_DOUT		0x110
#define GPIO_AVDD_DOUT		0x120
#define DEGAS_TOUCH_NODE	"/soc/spi2@11012000/xiaomi_touch@0"

#define MT6363_SID		4
#define MT6368_SID		5
#define MT6685_SID		9
#define MT6363_VCN13_MON	0x1d0b
#define MT6363_VRFIO18_MON	0x1bd1
#define MT6685_DCXO_DIGCLK_ELR	0x07f4
#define MT6368_VUSB_ENABLE	0x1bc1
#define VTP_ENABLE		0x1c87
#define VTP_TRIM		0x1da4
#define VTP_SELECTOR		0x1da5

#define FTS_CHIP_ID_H		0xa3
#define FTS_CHIP_ID_L		0x9f
#define FTS_RAW_MODE		0x9e
#define FTS_RAW_ENABLED		0x41
#define FTS_REPORT		0x01
#define FTS_READ_CRC		0xa0
#define FTS_HEADER_BYTES	7

/* The stock DT lists both controllers on the same chip select. */
static bool goodix __ro_after_init;

static int __init degas_touch_setup(char *value)
{
	if (strcmp(value, "goodix"))
		return 0;

	goodix = true;
	return 1;
}
__setup("degas_touch=", degas_touch_setup);

static const unsigned int saved_offsets[] = {
	SPI_CFG0, SPI_CFG1, SPI_PAD_SEL, SPI_CFG2, SPI_CFG3,
};

struct degas_board {
	struct device *dev;
	void __iomem *topck;
	void __iomem *peri;
	struct mutex vtp_lock;
	struct spmi_device *pmic;
};

struct degas_touch {
	struct device *dev;
	struct degas_board *board;
	void __iomem *spi;
	void __iomem *gpio;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *avdd_gpio;
	struct input_dev *input;
	struct delayed_work work;
	u32 saved_spi[ARRAY_SIZE(saved_offsets)];
	u32 event_addr;
	u32 saved_cmd;
	u32 saved_mux;
	u32 saved_gate;
	u8 saved_vtp;
	bool power_owned;
	bool clocks_owned;
	bool spi_owned;
	bool raw_mode_changed;
	bool touching;
	unsigned long last_contact;
};

static struct spmi_device *degas_spmi_find(struct device_node *bus, const char *compatible,
					  u8 sid)
{
	struct device_node *node __free(device_node) =
		of_get_compatible_child(bus, compatible);
	struct spmi_device *sdev;

	if (!of_device_is_available(node))
		return ERR_PTR(-ENODEV);
	sdev = spmi_find_device_by_of_node(node);
	if (!sdev)
		return ERR_PTR(-EPROBE_DEFER);
	if (sdev->ctrl->dev.of_node != bus || sdev->usid != sid) {
		spmi_device_put(sdev);
		return ERR_PTR(-ENODEV);
	}
	return sdev;
}

static void degas_spmi_put_device(void *data)
{
	spmi_device_put(data);
}

static int degas_pmic_read(struct degas_board *board, u16 reg, u8 *value)
{
	return spmi_ext_register_readl(board->pmic, reg, value, 1);
}

static void degas_conn_pmic_report(struct degas_board *board,
				  struct device_node *bus)
{
	static const struct {
		const char *name;
		const char *compatible;
		u16 reg;
		u8 sid;
	} registers[] = {
		{ "VCN13_MON", "mediatek,mt6363", MT6363_VCN13_MON, MT6363_SID },
		{ "VRFIO18_MON", "mediatek,mt6363", MT6363_VRFIO18_MON, MT6363_SID },
		{ "DCXO_DIGCLK_ELR", "mediatek,mt6685", MT6685_DCXO_DIGCLK_ELR, MT6685_SID },
	};
	struct spmi_device *sdev;
	u8 value;
	int ret;

	for (int i = 0; i < ARRAY_SIZE(registers); i++) {
		sdev = degas_spmi_find(bus, registers[i].compatible, registers[i].sid);
		if (IS_ERR(sdev)) {
			ret = PTR_ERR(sdev);
		} else {
			ret = spmi_ext_register_readl(sdev, registers[i].reg, &value, 1);
			spmi_device_put(sdev);
		}
		if (ret) {
			dev_warn(board->dev, "CONN SPMI read %s failed: %pe\n",
				 registers[i].name, ERR_PTR(ret));
			return;
		}

		dev_info(board->dev, "CONN SPMI %s=0x%02x\n", registers[i].name, value);
	}
}

static int vtp_set_enable(struct degas_board *board, bool enable)
{
	u8 value, expected;
	int ret;

	guard(mutex)(&board->vtp_lock);
	ret = degas_pmic_read(board, VTP_ENABLE, &value);
	if (ret || !!(value & BIT(0)) == enable)
		return ret;
	expected = (value & ~BIT(0)) | enable;
	ret = spmi_ext_register_writel(board->pmic, VTP_ENABLE, &expected, 1);
	if (ret)
		return ret;
	ret = degas_pmic_read(board, VTP_ENABLE, &value);
	return ret ?: (value == expected ? 0 : -EIO);
}

static int degas_vusb_enabled(struct degas_board *board)
{
	u8 value;
	int ret;

	ret = degas_pmic_read(board, MT6368_VUSB_ENABLE, &value);
	return ret ?: !!(value & BIT(0));
}

static int degas_vusb_is_enabled(struct regulator_dev *rdev)
{
	return degas_vusb_enabled(rdev_get_drvdata(rdev));
}

static const struct regulator_ops degas_vusb_ops = {
	.is_enabled = degas_vusb_is_enabled,
};

static const struct regulator_desc degas_vusb_desc = {
	.name = "mt6368_vusb",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &degas_vusb_ops,
};

/*
 * HACK(degas): expose firmware's VUSB state until the MT6368 regulator
 * driver is available. The VUSB operations do not change the PMIC.
 */
static void degas_vusb_register(struct degas_board *board)
{
	static const struct regulator_init_data init_data = {
		.constraints.always_on = true,
	};
	struct device *dev = board->dev;
	struct regulator_config cfg = {
		.dev = dev,
		.driver_data = board,
		.init_data = &init_data,
	};
	struct device_node *usb __free(device_node) =
		of_find_node_by_path("/soc/usb0@11201000");
	struct device_node *vusb __free(device_node) =
		of_find_node_by_path("/soc/spmi@1cc04000/second_pmic@5/regulators/vusb");
	struct device_node *supply __free(device_node) =
		usb ? of_parse_phandle(usb, "vusb33-supply", 0) : NULL;
	struct regulator_dev *rdev;
	int ret;

	if (!vusb || supply != vusb || !of_device_is_available(vusb) ||
	    !of_property_read_bool(vusb, "regulator-always-on"))
		return;

	ret = degas_vusb_enabled(board);
	if (ret < 0) {
		dev_warn(dev, "could not read MT6368 VUSB: %pe\n", ERR_PTR(ret));
		return;
	}
	if (!ret) {
		dev_info(dev, "firmware left MT6368 VUSB disabled\n");
		return;
	}

	cfg.of_node = vusb;
	rdev = devm_regulator_register(dev, &degas_vusb_desc, &cfg);
	if (IS_ERR(rdev)) {
		dev_warn(dev, "could not register MT6368 VUSB: %pe\n", rdev);
		return;
	}
	dev_info(dev, "registered firmware-enabled MT6368 VUSB (read-only)\n");
}

struct degas_usb_gate {
	struct clk_hw hw;
	void __iomem *base;
	u32 id, status, set, clear, mask;
	bool was_gated;
};

static struct degas_usb_gate *to_degas_usb_gate(struct clk_hw *hw)
{
	return container_of(hw, struct degas_usb_gate, hw);
}

static int degas_usb_gate_is_enabled(struct clk_hw *hw)
{
	struct degas_usb_gate *gate = to_degas_usb_gate(hw);

	return !(readl(gate->base + gate->status) & gate->mask);
}

static int degas_usb_gate_enable(struct clk_hw *hw)
{
	struct degas_usb_gate *gate = to_degas_usb_gate(hw);

	gate->was_gated = !degas_usb_gate_is_enabled(hw);
	if (gate->was_gated)
		writel(gate->mask, gate->base + gate->clear);
	return degas_usb_gate_is_enabled(hw) ? 0 : -EIO;
}

static void degas_usb_gate_disable(struct clk_hw *hw)
{
	struct degas_usb_gate *gate = to_degas_usb_gate(hw);

	if (gate->was_gated)
		writel(gate->mask, gate->base + gate->set);
}

static const struct clk_ops degas_usb_gate_ops = {
	.enable = degas_usb_gate_enable,
	.disable = degas_usb_gate_disable,
	.is_enabled = degas_usb_gate_is_enabled,
};

static struct clk_hw *degas_usb_gate_get(struct of_phandle_args *spec, void *data)
{
	struct degas_usb_gate *gate = data;

	if (spec->args_count != 1 || spec->args[0] != gate->id)
		return ERR_PTR(-EPROBE_DEFER);
	return &gate->hw;
}

static void degas_usb_gate_remove_provider(void *data)
{
	of_clk_del_provider(data);
}

/* HACK(degas): expose the stock USB clock IDs through the shared MMIO. */
static int degas_usb_gate_register(struct degas_board *board,
				   const struct degas_usb_gate *desc,
				   const char *clock, const char *path)
{
	struct clk_init_data init = {
		.name = clock,
		.ops = &degas_usb_gate_ops,
		.flags = CLK_IGNORE_UNUSED,
	};
	struct device *dev = board->dev;
	struct device_node *node __free(device_node) = of_find_node_by_path(path);
	struct degas_usb_gate *gate;
	int ret;

	if (!node || !of_device_is_available(node))
		return -ENODEV;
	gate = devm_kmemdup(dev, desc, sizeof(*desc), GFP_KERNEL);
	if (!gate)
		return -ENOMEM;
	gate->hw.init = &init;
	ret = devm_clk_hw_register(dev, &gate->hw);
	if (ret)
		return ret;
	ret = of_clk_add_hw_provider(node, degas_usb_gate_get, gate);
	if (ret)
		return ret;
	return devm_add_action_or_reset(dev, degas_usb_gate_remove_provider, node);
}

static void degas_usb_clocks_register(struct degas_board *board)
{
	/* Vendor CLK_TOP_USB_TOP and CLK_PERAOP_SSUSB0_FRMCNT. */
	const struct degas_usb_gate sys = {
		.base = board->topck, .id = 239, .mask = BIT(23),
		.status = 0x80, .set = 0x84, .clear = 0x88,
	};
	const struct degas_usb_gate frame = {
		.base = board->peri, .id = 21, .mask = BIT(4),
		.status = 0x14, .set = 0x2c, .clear = 0x30,
	};
	int sys_ret, frame_ret;

	sys_ret = degas_usb_gate_register(board, &sys, "degas_usb_sys", "/syscon@10000000");
	frame_ret = degas_usb_gate_register(board, &frame, "degas_usb_frmcnt", "/syscon@11036000");
	if (sys_ret || frame_ret)
		dev_warn(board->dev, "MTU3 clock providers: sys=%d frame=%d\n", sys_ret, frame_ret);
	else
		dev_info(board->dev, "registered stock MTU3 sys_ck and frmcnt_ck gates\n");
}

static bool degas_touch_gpio_matches(struct device_node *np, const char *property,
				     unsigned int pin)
{
	struct of_phandle_args args;
	struct resource gpio;
	bool matches;

	if (of_parse_phandle_with_args(np, property, "#gpio-cells", 0, &args))
		return false;

	matches = args.args_count == 2 && args.args[0] == pin && !args.args[1] &&
		  of_device_is_compatible(args.np, "mediatek,mt6897-pinctrl") &&
		  !of_address_to_resource(args.np, 0, &gpio) &&
		  gpio.start == DEGAS_GPIO_BASE && resource_size(&gpio) == SZ_4K;
	of_node_put(args.np);

	return matches;
}

/*
 * HACK(degas): opt in to GPIO descriptors on the next FT3683 probe
 * while bringing up the modular MT6897 pin controller.
 */
static bool late_pinctrl;
module_param(late_pinctrl, bool, 0644);
MODULE_PARM_DESC(late_pinctrl, "Wait for modular MT6897 pinctrl on the next FT3683 probe");

static bool degas_goodix_matches(void)
{
	struct device_node *np __free(device_node) = of_find_node_by_path(DEGAS_TOUCH_NODE);
	const char *fw;
	u32 x, y, factor;

	return np && !of_property_read_string(np, "goodix,firmware-name", &fw) &&
	       !strcmp(fw, "goodix_firmware_degas") &&
	       !of_property_read_u32(np, "goodix,panel-max-x", &x) && x == DEGAS_X_MAX &&
	       !of_property_read_u32(np, "goodix,panel-max-y", &y) && y == DEGAS_Y_MAX &&
	       !of_property_read_u32(np, "goodix,super-resolution-factor", &factor) &&
	       factor == DEGAS_SCALE &&
	       degas_touch_gpio_matches(np, "goodix,reset-gpio", 60) &&
	       degas_touch_gpio_matches(np, "goodix,avdd-gpio", 73);
}

static int degas_touch_gpio_init(struct degas_touch *touch)
{
	static const struct resource resource =
		DEFINE_RES_MEM_NAMED(DEGAS_GPIO_BASE, SZ_4K, "gpio");
	bool use_pinctrl = IS_BUILTIN(CONFIG_PINCTRL_MT6897) ||
			   (IS_MODULE(CONFIG_PINCTRL_MT6897) && READ_ONCE(late_pinctrl));
	struct device *dev = touch->dev;
	void __iomem *gpio;

	/*
	 * HACK(degas): preserve the LK mux, direction and output latch checks.
	 * With pinctrl enabled this mapping is only used to read those registers.
	 */
	if (use_pinctrl)
		gpio = devm_ioremap(dev, DEGAS_GPIO_BASE, SZ_4K);
	else
		gpio = devm_ioremap_resource(dev, &resource);
	if (IS_ERR_OR_NULL(gpio))
		return gpio ? PTR_ERR(gpio) : -ENOMEM;
	if ((readl(gpio + 0x370) & GENMASK(19, 16)) ||
	    (readl(gpio + 0x390) & GENMASK(7, 4)) ||
	    !(readl(gpio + 0x010) & GPIO_RESET) ||
	    !(readl(gpio + 0x020) & GPIO_AVDD) ||
	    (readl(gpio + GPIO_RESET_DOUT) & GPIO_RESET) ||
	    (readl(gpio + GPIO_AVDD_DOUT) & GPIO_AVDD) ||
	    (readl(gpio + 0x310) & 0x0ffff000) != 0x01111000)
		return dev_err_probe(touch->dev, -ENODEV, "unexpected LK touch pin state\n");

	touch->gpio = gpio;
	if (use_pinctrl) {
		struct device_node *np __free(device_node) = of_find_node_by_path(DEGAS_TOUCH_NODE);
		struct fwnode_handle *node;
		const char *reset = goodix ? "goodix,reset" : "focaltech,reset";

		if (!np ||
		    (!goodix && !degas_touch_gpio_matches(np, "focaltech,reset-gpio", 60)) ||
		    !degas_touch_gpio_matches(np, "goodix,avdd-gpio", 73))
			return -ENODEV;
		node = of_fwnode_handle(np);
		touch->reset_gpio = devm_fwnode_gpiod_get_index(dev, node, reset, 0,
							       GPIOD_ASIS, "touch-reset");
		if (IS_ERR(touch->reset_gpio))
			return dev_err_probe(dev, PTR_ERR(touch->reset_gpio), "reset GPIO\n");

		/* The stock touch node shares the AVDD pin between panel variants. */
		touch->avdd_gpio = devm_fwnode_gpiod_get_index(dev, node, "goodix,avdd", 0,
							      GPIOD_ASIS, "touch-avdd");
		if (IS_ERR(touch->avdd_gpio))
			return dev_err_probe(dev, PTR_ERR(touch->avdd_gpio), "AVDD GPIO\n");
	}

	return 0;
}

static int degas_touch_gpio_set(struct degas_touch *touch, struct gpio_desc *desc,
			       unsigned int dout, u32 mask, bool high)
{
	int ret;

	if (desc) {
		ret = gpiod_set_raw_value_cansleep(desc, high);
		if (ret)
			return ret;
	} else {
		writel(mask, touch->gpio + dout + (high ? 4 : 8));
	}

	if (!!(readl(touch->gpio + dout) & mask) != high)
		return -EIO;

	return 0;
}

static int degas_touch_power_on(struct degas_touch *touch)
{
	u8 selector, trim;
	int ret;

	ret = degas_pmic_read(touch->board, VTP_SELECTOR, &selector);
	if (ret)
		return ret;
	ret = degas_pmic_read(touch->board, VTP_TRIM, &trim);
	if (ret)
		return ret;
	if ((selector & 0xf) != 4 || (trim & 0xf))
		return dev_err_probe(touch->dev, -ENODEV, "unexpected VTP voltage setup\n");
	ret = degas_pmic_read(touch->board, VTP_ENABLE, &touch->saved_vtp);
	if (ret)
		return ret;

	touch->power_owned = true;
	usleep_range(2100, 2300);
	ret = vtp_set_enable(touch->board, true);
	if (ret)
		return ret;
	/* Berlin VDDIO and AVDD settling times from goodix_berlin_power_on(). */
	if (goodix)
		usleep_range(3000, 3100);
	else
		usleep_range(1000, 1200);
	ret = degas_touch_gpio_set(touch, touch->avdd_gpio, GPIO_AVDD_DOUT, GPIO_AVDD, true);
	if (ret)
		return ret;
	if (goodix)
		usleep_range(15000, 15100);
	else
		usleep_range(510, 700);
	ret = degas_touch_gpio_set(touch, touch->reset_gpio, GPIO_RESET_DOUT, GPIO_RESET, true);
	if (ret)
		return ret;
	msleep(100);
	return 0;
}

static void degas_touch_clock_select(struct degas_touch *touch, u32 mux, bool gated)
{
	struct degas_board *board = touch->board;

	writel(CLK_SPI2_GATE, board->peri + 0x24);
	writel(CLK_SPI2_FIELD, board->topck + 0x138);
	if (mux)
		writel(mux, board->topck + 0x134);
	writel(CLK_SPI2_UPDATE, board->topck + 0x0c);
	udelay(10);
	if (!gated)
		writel(CLK_SPI2_GATE, board->peri + 0x28);
	udelay(10);
}

static int degas_touch_spi_on(struct degas_touch *touch)
{
	struct degas_board *board = touch->board;
	void __iomem *spi = touch->spi;
	unsigned int i;

	touch->saved_mux = readl(board->topck + 0x130) & CLK_SPI2_FIELD;
	touch->saved_gate = readl(board->peri + 0x10) & CLK_SPI2_GATE;
	touch->clocks_owned = true;
	degas_touch_clock_select(touch, 0, false);
	if ((readl(board->topck + 0x130) & CLK_SPI2_FIELD) ||
	    (readl(board->peri + 0x10) & CLK_SPI2_GATE))
		return -EIO;

	touch->saved_cmd = readl(spi + SPI_CMD);
	if (touch->saved_cmd & (SPI_DMA | SPI_ACT | SPI_RESUME | SPI_RESET))
		return -EBUSY;
	for (i = 0; i < ARRAY_SIZE(saved_offsets); i++)
		touch->saved_spi[i] = readl(spi + saved_offsets[i]);
	touch->spi_owned = true;

	writel(SPI_RESET, spi + SPI_CMD);
	writel(0, spi + SPI_CMD);
	/* 26 MHz / (13 + 13) = 1 MHz. Keep transfers in a single FIFO packet. */
	writel(0x000c000c, spi + SPI_CFG0);
	writel(12, spi + SPI_CFG1);
	writel(0, spi + SPI_PAD_SEL);
	writel(0x000c000c, spi + SPI_CFG2);
	writel(0, spi + SPI_CFG3);
	writel(SPI_BASE_CMD, spi + SPI_CMD);
	readl(spi + SPI_STATUS0);
	return 0;
}

int degas_touch_transfer(struct degas_touch *touch, const u8 *tx, u8 *rx, size_t length)
{
	void __iomem *spi = touch->spi;
	const u32 cmd = SPI_BASE_CMD | SPI_CS_POL;
	u8 words[SPI_FIFO_BYTES] = {};
	unsigned int i;
	u32 status;
	int ret;

	if (!length || length > sizeof(words))
		return -EINVAL;
	memcpy(words, tx, length);
	writel(cmd, spi + SPI_CMD);
	readl(spi + SPI_STATUS0);
	writel(12 | ((length - 1) << 16), spi + SPI_CFG1);
	for (i = 0; i < length; i += sizeof(u32))
		writel(get_unaligned_le32(words + i), spi + SPI_TX_DATA);
	writel(cmd | SPI_ACT, spi + SPI_CMD);
	ret = readl_poll_timeout(spi + SPI_STATUS1, status, status, 10, 20000);
	if (!ret) {
		readl(spi + SPI_STATUS0);
		for (i = 0; i < length; i += sizeof(u32))
			put_unaligned_le32(readl(spi + SPI_RX_DATA), words + i);
		memcpy(rx, words, length);
	}
	writel(SPI_BASE_CMD, spi + SPI_CMD);
	writel(SPI_BASE_CMD | SPI_RESET, spi + SPI_CMD);
	writel(SPI_BASE_CMD, spi + SPI_CMD);
	usleep_range(150, 250);
	return ret;
}

static int fts_read(struct degas_touch *touch, u8 reg, u8 *data, size_t count)
{
	u8 tx[SPI_FIFO_BYTES] = { reg, FTS_READ_CRC, 0, count };
	u8 rx[SPI_FIFO_BYTES];
	int ret;

	if (!count || count > sizeof(rx) - FTS_HEADER_BYTES - sizeof(u16))
		return -EINVAL;
	ret = degas_touch_transfer(touch, tx, rx, FTS_HEADER_BYTES + count + sizeof(u16));
	if (ret)
		return ret;
	if (rx[3] & FTS_READ_CRC)
		return -EIO;
	if (crc_ccitt(0xffff, rx + FTS_HEADER_BYTES, count) !=
	    get_unaligned_le16(rx + FTS_HEADER_BYTES + count))
		return -EBADMSG;
	memcpy(data, rx + FTS_HEADER_BYTES, count);
	return 0;
}

static int fts_set_raw_mode(struct degas_touch *touch, u8 mode)
{
	u8 tx[] = { FTS_RAW_MODE, 0, 0, 1, 0, 0, 0, mode };
	u8 rx[sizeof(tx)], actual;
	int ret;

	ret = degas_touch_transfer(touch, tx, rx, sizeof(tx));
	if (ret || (rx[3] & FTS_READ_CRC))
		return ret ?: -EIO;
	usleep_range(1000, 1200);
	ret = fts_read(touch, FTS_RAW_MODE, &actual, 1);
	return ret ?: (actual == mode ? 0 : -EIO);
}

static int fts_read_id(struct degas_touch *touch, u8 reg, u8 *id)
{
	int ret, attempt;

	for (attempt = 0; attempt < 5; attempt++) {
		ret = fts_read(touch, reg, id, 1);
		if (!ret || ret == -ETIMEDOUT)
			return ret;
		msleep(200);
	}
	return ret;
}

static void degas_touch_restore(void *data)
{
	struct degas_touch *touch = data;
	struct degas_board *board = touch->board;
	unsigned int i;

	if (touch->raw_mode_changed) {
		if (fts_set_raw_mode(touch, FTS_RAW_ENABLED))
			dev_warn(touch->dev, "could not restore FT3683 raw mode\n");
		touch->raw_mode_changed = false;
	}
	if (touch->spi_owned) {
		writel(SPI_RESET, touch->spi + SPI_CMD);
		writel(0, touch->spi + SPI_CMD);
		for (i = 0; i < ARRAY_SIZE(saved_offsets); i++)
			writel(touch->saved_spi[i], touch->spi + saved_offsets[i]);
		writel(touch->saved_cmd, touch->spi + SPI_CMD);
		readl(touch->spi + SPI_CMD);
		touch->spi_owned = false;
	}
	if (touch->clocks_owned) {
		degas_touch_clock_select(touch, touch->saved_mux, touch->saved_gate);
		if ((readl(board->topck + 0x130) & CLK_SPI2_FIELD) != touch->saved_mux ||
		    (readl(board->peri + 0x10) & CLK_SPI2_GATE) != touch->saved_gate)
			dev_warn(touch->dev, "could not restore SPI2 clocks\n");
		touch->clocks_owned = false;
	}
	if (touch->power_owned) {
		if (degas_touch_gpio_set(touch, touch->reset_gpio,
					 GPIO_RESET_DOUT, GPIO_RESET, false))
			dev_warn(touch->dev, "could not assert touch reset\n");
		usleep_range(2100, 2300);
		if (degas_touch_gpio_set(touch, touch->avdd_gpio, GPIO_AVDD_DOUT, GPIO_AVDD, false))
			dev_warn(touch->dev, "could not disable touch AVDD\n");
		usleep_range(1000, 1200);
		if (vtp_set_enable(board, touch->saved_vtp & BIT(0)))
			dev_warn(touch->dev, "could not restore VTP enable\n");
		touch->power_owned = false;
	}
}

static bool fts_decode_contact(const u8 *report, unsigned int *x,
			       unsigned int *y, bool *down)
{
	const u8 *record = report + 4;
	u8 event = record[0] >> 6;
	u32 raw_x, raw_y;

	if (report[1] != 0x21 || event == 3 || (record[2] >> 4) >= 10)
		return false;
	raw_x = ((record[0] & 0xf) << 12) | (record[1] << 4) | (record[4] >> 4);
	raw_y = ((record[2] & 0xf) << 12) | (record[3] << 4) | (record[4] & 0xf);
	*x = (raw_x * DEGAS_SCALE) >> 4;
	*y = (raw_y * DEGAS_SCALE) >> 4;
	*down = event != 1;
	return *x <= DEGAS_X_MAX && *y <= DEGAS_Y_MAX;
}

static void fts_poll(struct degas_touch *touch)
{
	struct input_dev *input = touch->input;
	unsigned int x, y;
	u8 report[16];
	bool down;

	if (!fts_read(touch, FTS_REPORT, report, sizeof(report)) &&
	    fts_decode_contact(report, &x, &y, &down)) {
		if (down) {
			dev_info_once(touch->dev, "first FT3683 contact at x=%u y=%u\n", x, y);
			touch->last_contact = jiffies;
			input_report_key(input, BTN_TOUCH, 1);
			input_report_abs(input, ABS_X, x);
			input_report_abs(input, ABS_Y, y);
			input_sync(input);
		} else if (touch->touching) {
			dev_info_once(touch->dev, "first FT3683 release\n");
			input_report_key(input, BTN_TOUCH, 0);
			input_sync(input);
		}
		touch->touching = down;
	}
}

static void degas_touch_release(struct degas_touch *touch)
{
	if (!touch->touching)
		return;
	if (goodix)
		input_mt_sync_frame(touch->input);
	else
		input_report_key(touch->input, BTN_TOUCH, 0);
	input_sync(touch->input);
	touch->touching = false;
}

static void degas_touch_poll(struct work_struct *work)
{
	struct degas_touch *touch = container_of(to_delayed_work(work), struct degas_touch, work);
	int count;

	if (goodix) {
		count = degas_goodix_poll(touch, touch->input, touch->event_addr);
		if (count >= 0) {
			touch->touching = count > 0;
			touch->last_contact = jiffies;
		} else if (count != -EAGAIN) {
			dev_warn_ratelimited(touch->dev, "Goodix event failed: %d\n", count);
		}
	} else {
		fts_poll(touch);
	}

	if (touch->touching &&
	    time_after_eq(jiffies, touch->last_contact + msecs_to_jiffies(120)))
		degas_touch_release(touch);
	schedule_delayed_work(&touch->work, msecs_to_jiffies(20));
}

static void degas_touch_stop(void *data)
{
	struct degas_touch *touch = data;

	cancel_delayed_work_sync(&touch->work);
}

static int fts_init(struct degas_touch *touch, struct input_dev *input)
{
	struct device *dev = touch->dev;
	u8 id_h, id_l, raw_mode;
	int ret;

	ret = fts_read_id(touch, FTS_CHIP_ID_H, &id_h);
	if (!ret)
		ret = fts_read_id(touch, FTS_CHIP_ID_L, &id_l);
	if (ret)
		return dev_err_probe(dev, ret, "FT3683 ID read failed\n");
	if (id_h != 0x36 || id_l != 0x83)
		return dev_err_probe(dev, -ENODEV, "unexpected touch ID %02x%02x\n", id_h, id_l);

	ret = fts_read(touch, FTS_RAW_MODE, &raw_mode, 1);
	if (ret)
		return dev_err_probe(dev, ret, "FT3683 mode read failed\n");
	if (raw_mode != 0 && raw_mode != FTS_RAW_ENABLED)
		return dev_err_probe(dev, -ENODEV, "unexpected FT3683 mode %02x\n", raw_mode);
	if (raw_mode == FTS_RAW_ENABLED) {
		touch->raw_mode_changed = true;
		ret = fts_set_raw_mode(touch, 0);
		if (ret)
			return dev_err_probe(dev, ret, "FT3683 contact mode setup failed\n");
	}

	input->name = "Xiaomi 14T FT3683 touchscreen";
	__set_bit(INPUT_PROP_DIRECT, input->propbit);
	input_set_capability(input, EV_KEY, BTN_TOUCH);
	input_set_abs_params(input, ABS_X, 0, DEGAS_X_MAX, 0, 0);
	input_set_abs_params(input, ABS_Y, 0, DEGAS_Y_MAX, 0, 0);
	return 0;
}

static int degas_touch_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct degas_touch *touch;
	struct input_dev *input;
	int ret;

	if (goodix && !degas_goodix_matches())
		return dev_err_probe(dev, -ENODEV, "unexpected Goodix wiring or geometry\n");

	touch = devm_kzalloc(dev, sizeof(*touch), GFP_KERNEL);
	if (!touch)
		return -ENOMEM;
	touch->dev = dev;
	touch->board = dev_get_drvdata(dev->parent);
	touch->spi = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(touch->spi))
		return PTR_ERR(touch->spi);

	ret = degas_touch_gpio_init(touch);
	if (ret)
		return ret;

	ret = devm_add_action_or_reset(dev, degas_touch_restore, touch);
	if (ret)
		return ret;
	ret = degas_touch_power_on(touch);
	if (ret)
		return dev_err_probe(dev, ret, "touch power setup failed\n");
	ret = degas_touch_spi_on(touch);
	if (ret)
		return dev_err_probe(dev, ret, "SPI2 setup failed\n");

	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;
	touch->input = input;
	input->id.bustype = BUS_SPI;
	if (goodix) {
		dev_warn(dev, "experimental Goodix GT9916, untested on device\n");
		ret = degas_goodix_init(touch, input, &touch->event_addr);
		if (ret)
			return dev_err_probe(dev, ret, "Goodix initialization failed\n");
	} else {
		ret = fts_init(touch, input);
		if (ret)
			return ret;
	}

	ret = input_register_device(input);
	if (ret)
		return ret;

	INIT_DELAYED_WORK(&touch->work, degas_touch_poll);
	ret = devm_add_action_or_reset(dev, degas_touch_stop, touch);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, touch);
	schedule_delayed_work(&touch->work, msecs_to_jiffies(20));
	dev_info(dev, "%s ready, polling contact reports over SPI2\n", input->name);
	return 0;
}

static int degas_touch_suspend(struct device *dev)
{
	struct degas_touch *touch = dev_get_drvdata(dev);

	/* Drain SPI before the suppliers suspend. Keep the LK rails in place. */
	degas_touch_stop(touch);
	degas_touch_release(touch);
	return 0;
}

static int degas_touch_resume(struct device *dev)
{
	struct degas_touch *touch = dev_get_drvdata(dev);

	schedule_delayed_work(&touch->work, msecs_to_jiffies(20));
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(degas_touch_pm, degas_touch_suspend, degas_touch_resume);

static void degas_touch_shutdown(struct platform_device *pdev)
{
	struct degas_touch *touch = platform_get_drvdata(pdev);

	degas_touch_stop(touch);
	degas_touch_restore(touch);
}

static struct platform_driver degas_touch_driver = {
	.probe = degas_touch_probe,
	.shutdown = degas_touch_shutdown,
	.driver = {
		.name = "degas-ft3683",
		.pm = pm_sleep_ptr(&degas_touch_pm),
	},
};

static void degas_touch_unregister(void *data)
{
	platform_device_unregister(data);
}

/* HACK(degas): the firmware USB suppliers outlive the touchscreen. */
static int degas_board_probe(struct platform_device *pdev)
{
	static const struct resource spi = DEFINE_RES_MEM(0x11012000, 0x100);
	struct device *dev = &pdev->dev;
	struct device_node *spmi __free(device_node) =
		of_find_node_by_path("/soc/spmi@1cc04000");
	struct device_node *usb __free(device_node) =
		of_find_node_by_path("/soc/usb0@11201000");
	struct platform_device *supplier __free(platform_device_put) =
		of_find_device_by_node(spmi);
	struct platform_device *mtu3 __free(platform_device_put) =
		of_find_device_by_node(usb);
	struct platform_device *child;
	struct device_link *link;
	struct degas_board *board;
	int ret;

	if (!of_device_is_available(spmi))
		return -ENODEV;
	if (!supplier)
		return -EPROBE_DEFER;
	link = device_link_add(dev, &supplier->dev, DL_FLAG_AUTOPROBE_CONSUMER);
	if (!link || READ_ONCE(link->status) != DL_STATE_CONSUMER_PROBE)
		return -EPROBE_DEFER;

	board = devm_kzalloc(dev, sizeof(*board), GFP_KERNEL);
	if (!board)
		return -ENOMEM;
	board->dev = dev;
	mutex_init(&board->vtp_lock);
	board->topck = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(board->topck))
		return PTR_ERR(board->topck);
	board->peri = devm_platform_ioremap_resource(pdev, 1);
	if (IS_ERR(board->peri))
		return PTR_ERR(board->peri);

	board->pmic = degas_spmi_find(spmi, "mediatek,mt6368", MT6368_SID);
	if (IS_ERR(board->pmic))
		return dev_err_probe(dev, PTR_ERR(board->pmic), "could not find MT6368\n");
	ret = devm_add_action_or_reset(dev, degas_spmi_put_device, board->pmic);
	if (ret)
		return ret;

	if (mtu3 && !device_link_add(&mtu3->dev, dev, DL_FLAG_AUTOPROBE_CONSUMER))
		return dev_err_probe(dev, -EINVAL, "could not link USB to its suppliers\n");

	platform_set_drvdata(pdev, board);
	if (IS_ENABLED(CONFIG_COMMON_CLK))
		degas_usb_clocks_register(board);
	if (IS_ENABLED(CONFIG_REGULATOR))
		degas_vusb_register(board);
	degas_conn_pmic_report(board, spmi);

	child = platform_device_register_resndata(dev, "degas-ft3683",
						  PLATFORM_DEVID_NONE, &spi, 1, NULL, 0);
	if (IS_ERR(child))
		return dev_err_probe(dev, PTR_ERR(child), "could not register touchscreen\n");

	return devm_add_action_or_reset(dev, degas_touch_unregister, child);
}

static struct platform_driver degas_board_driver = {
	.probe = degas_board_probe,
	.driver = {
		.name = "degas-board",
		.suppress_bind_attrs = true,
	},
};

static int __init degas_touch_init(void)
{
	/* Resources from the stock degas DT: topckgen and peri. */
	static const struct resource resources[] = {
		DEFINE_RES_MEM(0x10000000, 0x1000),
		DEFINE_RES_MEM(0x11036000, 0x1000),
	};
	struct device_node *np;
	struct platform_device *pdev;
	u32 coords[4], factor;
	int ret;

	if (!of_machine_is_compatible("mediatek,MT6897"))
		return 0;
	np = of_find_node_by_path(DEGAS_TOUCH_NODE);
	if (!np)
		return 0;
	ret = of_device_is_available(np) && of_device_is_compatible(np, "xiaomi,touch-spi");
	if (ret && !goodix)
		ret = !of_property_read_u32(np, "focaltech,super-resolution-factors", &factor) &&
		      factor == DEGAS_SCALE &&
		      !of_property_read_u32_array(np, "focaltech,display-coords", coords, 4) &&
		      !coords[0] && !coords[1] && coords[2] == DEGAS_X_MAX &&
		      coords[3] == DEGAS_Y_MAX;
	if (ret && goodix)
		ret = of_property_match_string(np, "goodix,firmware-name",
					       "goodix_firmware_degas") >= 0;
	of_node_put(np);
	if (!ret)
		return -ENODEV;

	ret = platform_driver_register(&degas_touch_driver);
	if (ret)
		return ret;

	ret = platform_driver_register(&degas_board_driver);
	if (ret)
		goto unregister_touch_driver;

	pdev = platform_device_register_simple("degas-board", PLATFORM_DEVID_NONE,
					       resources, ARRAY_SIZE(resources));
	if (IS_ERR(pdev)) {
		ret = PTR_ERR(pdev);
		platform_driver_unregister(&degas_board_driver);
		goto unregister_touch_driver;
	}
	return 0;

unregister_touch_driver:
	platform_driver_unregister(&degas_touch_driver);
	return ret;
}
late_initcall(degas_touch_init);

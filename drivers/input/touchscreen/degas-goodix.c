// SPDX-License-Identifier: GPL-2.0-only
/*
 * HACK(degas): experimental Goodix Berlin D on Xiaomi 14T, untested on
 * hardware. Use the existing SPI2 FIFO while the board runs without SPI.
 * Wire format from goodix_berlin_{spi,core}.c and goodix_core_rothko.
 * Only use the configuration already programmed into the controller.
 */
#include <linux/bitops.h>
#include <linux/input/mt.h>
#include <linux/sizes.h>
#include <linux/slab.h>
#include <linux/unaligned.h>

#include "degas-touch.h"
#include "goodix_berlin.h"

#define GT_READ_PREFIX		8
#define GT_MAX_CONTACTS		10
#define GT_HEADER_SIZE		8
#define GT_POINT_SIZE		8
#define GT_CHECKSUM_SIZE	2
#define GT_MAX_DATA		(GT_MAX_CONTACTS * GT_POINT_SIZE + GT_CHECKSUM_SIZE)
#define GT_TOUCH_EVENT		BIT(7)

/* Each FIFO packet starts a new transaction, including its own address. */
static int gt_read(struct degas_touch *touch, u32 addr, u8 *data, size_t len)
{
	u8 tx[SPI_FIFO_BYTES] = { 0xf1 };
	u8 rx[SPI_FIFO_BYTES];

	memset(tx + 5, 0xff, 3);
	while (len) {
		size_t n = min(len, sizeof(tx) - GT_READ_PREFIX);
		int ret;

		put_unaligned_be32(addr, tx + 1);
		ret = degas_touch_transfer(touch, tx, rx, GT_READ_PREFIX + n);
		if (ret)
			return ret;
		memcpy(data, rx + GT_READ_PREFIX, n);
		data += n;
		addr += n;
		len -= n;
	}

	return 0;
}

static bool gt_checksum_valid(const u8 *data, size_t len)
{
	u16 sum = 0;

	if (len < GT_CHECKSUM_SIZE)
		return false;
	while (len-- > GT_CHECKSUM_SIZE)
		sum += *data++;

	return sum == get_unaligned_le16(data);
}

/*
 * Berlin IC_INFO starts with length, version (16), features (10) and
 * four channel counts. Five counted tables of LE16 frequencies precede
 * goodix_berlin_ic_info_misc. Validate the layout before allowing an ACK.
 */
static int gt_event_addr(const u8 *info, size_t len, u32 *event_addr)
{
	size_t pos = sizeof(u16) + 16 + 10 + 4;
	unsigned int i;
	u32 addr;

	if (len < pos || get_unaligned_le16(info) != len || !gt_checksum_valid(info, len))
		return -EBADMSG;
	len -= GT_CHECKSUM_SIZE;
	for (i = 0; i < 5; i++) {
		if (pos >= len)
			return -EINVAL;
		pos += 1 + info[pos] * sizeof(u16);
	}

	/* touch_data_addr, touch_data_head_len and point_struct_len */
	pos += 44;
	if (pos + 8 > len || get_unaligned_le16(info + pos + 4) != GT_HEADER_SIZE ||
	    get_unaligned_le16(info + pos + 6) != GT_POINT_SIZE)
		return -EINVAL;

	addr = get_unaligned_le32(info + pos);
	if (!addr || addr > U32_MAX - GT_HEADER_SIZE - GT_MAX_DATA)
		return -EINVAL;

	*event_addr = addr;
	return 0;
}

int degas_goodix_init(struct degas_touch *touch, struct input_dev *input, u32 *event_addr)
{
	u8 *info __free(kfree) = NULL;
	u8 version[28], size[2];
	u16 len;
	int ret;

	ret = gt_read(touch, GOODIX_BERLIN_FW_VERSION_INFO_ADDR_D, version, sizeof(version));
	if (ret)
		return ret;
	/* The eight-byte patch PID follows the ROM PID and VID. */
	if (!gt_checksum_valid(version, sizeof(version)) || memcmp(version + 10, "9916", 4))
		return -ENODEV;

	ret = gt_read(touch, GOODIX_BERLIN_IC_INFO_ADDR_D, size, sizeof(size));
	if (ret)
		return ret;
	len = get_unaligned_le16(size);
	if (!len || len >= SZ_1K)
		return -EINVAL;
	info = kmalloc(len, GFP_KERNEL);
	if (!info)
		return -ENOMEM;
	ret = gt_read(touch, GOODIX_BERLIN_IC_INFO_ADDR_D, info, len);
	if (ret)
		return ret;
	ret = gt_event_addr(info, len, event_addr);
	if (ret)
		return ret;

	input->name = "Xiaomi 14T Goodix GT9916 touchscreen";
	input_set_abs_params(input, ABS_MT_POSITION_X, 0, DEGAS_X_MAX, 0, 0);
	input_set_abs_params(input, ABS_MT_POSITION_Y, 0, DEGAS_Y_MAX, 0, 0);
	return input_mt_init_slots(input, GT_MAX_CONTACTS, INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
}

static int gt_report(struct input_dev *input, const u8 *data, unsigned int count)
{
	unsigned int i, seen = 0;
	const u8 *point;

	/* Validate the whole frame before changing any slot. */
	for (i = 0; i < count; i++) {
		unsigned int id, type;

		point = data + i * GT_POINT_SIZE;
		id = point[0] >> 4;
		type = point[0] & 0xf;
		if (type == 1 || type == 3 || id >= GT_MAX_CONTACTS || (seen & BIT(id)))
			return -EINVAL;
		if (get_unaligned_le16(point + 2) * DEGAS_SCALE > DEGAS_X_MAX ||
		    get_unaligned_le16(point + 4) * DEGAS_SCALE > DEGAS_Y_MAX)
			return -ERANGE;
		seen |= BIT(id);
	}

	for (i = 0; i < count; i++) {
		point = data + i * GT_POINT_SIZE;
		input_mt_slot(input, point[0] >> 4);
		input_mt_report_slot_state(input, MT_TOOL_FINGER, true);
		input_report_abs(input, ABS_MT_POSITION_X,
				 get_unaligned_le16(point + 2) * DEGAS_SCALE);
		input_report_abs(input, ABS_MT_POSITION_Y,
				 get_unaligned_le16(point + 4) * DEGAS_SCALE);
	}
	input_mt_sync_frame(input);
	input_sync(input);
	return count;
}

int degas_goodix_poll(struct degas_touch *touch, struct input_dev *input, u32 addr)
{
	u8 header[GT_HEADER_SIZE], data[GT_MAX_DATA];
	u8 ack[] = { 0xf0, 0, 0, 0, 0, 0 };
	u8 rx[sizeof(ack)];
	unsigned int count;
	bool valid;
	int ret;

	ret = gt_read(touch, addr, header, sizeof(header));
	if (ret)
		return ret;
	if (!header[0])
		return -EAGAIN;

	count = header[2] & 0xf;
	valid = gt_checksum_valid(header, sizeof(header)) && (header[0] & GT_TOUCH_EVENT) &&
		count <= GT_MAX_CONTACTS;
	if (valid && count) {
		size_t len = count * GT_POINT_SIZE + GT_CHECKSUM_SIZE;

		ret = gt_read(touch, addr + sizeof(header), data, len);
		if (ret)
			return ret;
		valid = gt_checksum_valid(data, len);
	}

	/* Clear even a corrupt pending event, as in goodix_berlin_irq(). */
	put_unaligned_be32(addr, ack + 1);
	ret = degas_touch_transfer(touch, ack, rx, sizeof(ack));
	if (ret)
		return ret;
	if (!valid)
		return -EBADMSG;

	return gt_report(input, data, count);
}

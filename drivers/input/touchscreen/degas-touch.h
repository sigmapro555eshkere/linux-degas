/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _DEGAS_TOUCH_H
#define _DEGAS_TOUCH_H

#include <linux/types.h>

#define SPI_FIFO_BYTES		32
#define DEGAS_X_MAX		121999
#define DEGAS_Y_MAX		271199
#define DEGAS_SCALE		100

struct degas_touch;
struct input_dev;

int degas_touch_transfer(struct degas_touch *touch, const u8 *tx, u8 *rx, size_t length);
int degas_goodix_init(struct degas_touch *touch, struct input_dev *input, u32 *event_addr);
int degas_goodix_poll(struct degas_touch *touch, struct input_dev *input, u32 addr);

#endif

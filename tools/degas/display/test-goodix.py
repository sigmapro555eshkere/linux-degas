#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the degas Berlin D and N12A 42 paths with synthetic SPI and DSI."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
ts = root / 'drivers/input/touchscreen'
panel = (root / 'drivers/misc/degas-disp.c').read_text()
disp = (root / 'include/linux/degas-disp.h').read_text()


def body(text, start):
    i = text.index(start)
    return text[i:text.index('\n}', i) + 2] + '\n'


stubs = r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/types.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define __free(name) __attribute__((cleanup(drop_##name)))
static void drop_kfree(u8 **p) { free(*p); }
#define kmalloc(n, flags) malloc(n)
#define U32_MAX UINT32_MAX
#define SZ_1K 1024
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define BIT(i) (1U << (i))
static u16 get_unaligned_le16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 get_unaligned_le32(const u8 *p)
{
	return get_unaligned_le16(p) | (u32)get_unaligned_le16(p + 2) << 16;
}
static void put_unaligned_be32(u32 n, u8 *p)
{
	for (int i = 3; i >= 0; i--, n >>= 8)
		p[i] = n;
}

struct input_dev { const char *name; };
enum { ABS_MT_POSITION_X, ABS_MT_POSITION_Y, INPUT_MT_DIRECT = 1, INPUT_MT_DROP_UNUSED = 2 };
static int slot, contacts, frames, acks, coords[10][2], fail_ack;
#define input_set_abs_params(dev, axis, lo, hi, fuzz, flat) assert((hi) > 0)
#define input_mt_init_slots(dev, n, f) ((n) == 10 && (f) == 3 ? 0 : -EINVAL)
#define input_mt_slot(dev, id) (slot = (id))
#define input_mt_report_slot_state(dev, tool, active) (contacts++)
#define input_report_abs(dev, axis, val) (coords[slot][axis] = (val))
#define input_mt_sync_frame(dev) ((void)(dev))
#define input_sync(dev) (frames++)

/* An artificial register map. No device I/O. */
static u8 version[28], info[128], event[90];
#define EVENT 0x12345678U
struct degas_touch { int unused; };
int degas_touch_transfer(struct degas_touch *ts, const u8 *tx, u8 *rx, size_t n)
{
	u32 a = (u32)tx[1] << 24 | tx[2] << 16 | tx[3] << 8 | tx[4];

	assert(n <= 32);
	if (tx[0] == 0xf0) {
		assert(n == 6 && a == EVENT && tx[5] == 0);
		if (fail_ack)
			return -EIO;
		acks++;
		event[0] = 0;
		return 0;
	}
	assert(tx[0] == 0xf1 && n > 8 && !memcmp(tx + 5, "\xff\xff\xff", 3));
	n -= 8;
	if (a >= EVENT && a - EVENT + n <= sizeof(event))
		memcpy(rx + 8, event + (a - EVENT), n);
	else if (a >= 0x10070 && a - 0x10070 + n <= sizeof(info))
		memcpy(rx + 8, info + (a - 0x10070), n);
	else if (a >= 0x10014 && a - 0x10014 + n <= sizeof(version))
		memcpy(rx + 8, version + (a - 0x10014), n);
	else
		assert(0);
	return 0;
}

#define __init
#define pr_warn(...) ((void)0)
struct device_node { const char *compat; };
static struct device_node mock_dsi = { "mediatek,dsi0" }, remote;
static void drop_device_node(struct device_node **p) {}
#define of_find_compatible_node(a, b, name) (&mock_dsi)
#define of_device_is_available(node) ((node)->compat != NULL)
#define of_graph_get_remote_node(node, port, ep) (&remote)
#define of_device_is_compatible(node, name) (!strcmp((node)->compat, name))
static int writes, fail_at;
static u8 packets[6];
static int degas_dsi_write(const u8 *p, size_t len)
{
	assert(len == 2 && writes < 3);
	memcpy(packets + 2 * writes, p, 2);
	return ++writes == fail_at ? -EIO : 0;
}
"""

tests = r"""
static void finish(u8 *p, size_t len)
{
	unsigned int sum = 0;
	for (size_t i = 0; i < len - 2; i++)
		sum += p[i];
	p[len - 2] = sum;
	p[len - 1] = sum >> 8;
}

static void test_touch(void)
{
	struct input_dev input = {};
	u32 addr = 0;
	u8 *points = event + 8;

	info[0] = sizeof(info);
	info[32] = 2;
	info[37] = 1;
	memcpy(info + 87, "\x78\x56\x34\x12\x08\x00\x08\x00", 8);
	finish(info, sizeof(info));
	assert(degas_goodix_init(NULL, &input, &addr) == -ENODEV);
	memcpy(version + 10, "9916K", 5);
	assert(degas_goodix_init(NULL, &input, &addr) == -ENODEV);
	finish(version, sizeof(version));
	info[32] = 255;
	finish(info, sizeof(info));
	assert(degas_goodix_init(NULL, &input, &addr) == -EINVAL);
	info[32] = 2;
	assert(degas_goodix_init(NULL, &input, &addr) == -EBADMSG);
	finish(info, sizeof(info));
	assert(!degas_goodix_init(NULL, &input, &addr) && addr == EVENT && !acks);
	assert(degas_goodix_poll(NULL, &input, addr) == -EAGAIN && !acks);

	for (int i = 0; i < 10; i++) {
		points[i * 8] = i << 4;
		memcpy(points + 8 * i + 2, "\xc3\x04\x97\x0a", 4);
	}
	event[0] = 0x80;
	event[2] = 10;
	finish(event, 8);
	finish(points, 82);
	fail_ack = 1;
	assert(degas_goodix_poll(NULL, &input, addr) == -EIO && !contacts);
	fail_ack = 0;
	assert(degas_goodix_poll(NULL, &input, addr) == 10);
	assert(contacts == 10 && frames == 1 && acks == 1);
	assert(coords[9][0] == 121900 && coords[9][1] == 271100);
	event[0] = 0x80;
	event[2] = 0;
	finish(event, 8);
	assert(!degas_goodix_poll(NULL, &input, addr) && frames == 2);
	event[0] = 0x80;
	event[2] = 11;
	finish(event, 8);
	assert(degas_goodix_poll(NULL, &input, addr) == -EBADMSG);
	event[0] = 0x80;
	event[2] = 2;
	assert(degas_goodix_poll(NULL, &input, addr) == -EBADMSG);
	event[0] = 0x80;
	finish(event, 8);
	assert(degas_goodix_poll(NULL, &input, addr) == -EBADMSG);
	event[0] = 0x80;
	points[8] = 0;
	finish(points, 18);
	assert(degas_goodix_poll(NULL, &input, addr) == -EINVAL);
	event[0] = 0x80;
	points[8] = 0x10;
	points[10]++;
	finish(points, 18);
	assert(degas_goodix_poll(NULL, &input, addr) == -ERANGE);
	assert(frames == 2 && contacts == 10 && acks == 7);
	puts("Berlin D: probe, FIFO, ACK, 10 slots, release and invalid frames passed");
}

static void test_panel(void)
{
	remote.compat = "n12a_42_02_0a_dsc_cmd,lcm";
	assert(degas_find_panel() == DEGAS_PANEL_42_FIXED);
	assert(!degas_fps_setup("p2") && degas_find_panel() == DEGAS_PANEL_42_FIXED);
	assert(!degas_fps_setup("n12a42") && degas_find_panel() == DEGAS_PANEL_42);
	remote.compat = "n12a_36_02_0b_dsc_cmd,lcm";
	assert(degas_find_panel() == DEGAS_PANEL_DEFAULT);
	assert(!degas_fps_setup("p2") && degas_find_panel() == DEGAS_PANEL_36_P2);
	remote.compat = "unknown";
	assert(degas_find_panel() == DEGAS_PANEL_DEFAULT);
	assert(degas_set_42_refresh(75) == -EINVAL && !writes);
	assert(!degas_set_42_refresh(60) && writes == 3);
	assert(!memcmp(packets, "\x5a\x01\x2f\x30\x6d\x00", 6));
	writes = 0;
	assert(!degas_set_42_refresh(90) && !degas_set_42_refresh(120));
	assert(!degas_set_42_refresh(144) && writes == 3);
	assert(!memcmp(packets, "\x2f\x01\x2f\x00\x2f\x02", 6));
	writes = 0;
	fail_at = 2;
	assert(degas_set_42_refresh(60) == -EIO && writes == 2);
	puts("N12A: panel selection, 60/90/120/144 Hz and write failure passed");
}

int main(void)
{
	test_panel();
	test_touch();
}
"""

# Compile the actual protocol code against the stubs above.
src = stubs + body(disp, 'enum degas_panel {').rstrip() + ';\n'
src += 'static enum degas_panel degas_requested;\n'
src += body(panel, 'static int __init degas_fps_setup(')
src += body(panel, 'static enum degas_panel __init degas_find_panel(')
src += body(panel, 'static int degas_set_42_refresh(')
for name in ('degas-touch.h', 'goodix_berlin.h', 'degas-goodix.c'):
    src += ''.join(line for line in (ts / name).read_text().splitlines(True)
                   if not line.startswith('#include'))
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'test'
    subprocess.run([os.environ.get('CC', 'cc'), '-Wall', '-Werror', '-O1',
                    '-fsanitize=address,undefined', '-x', 'c', '-', '-o', exe],
                   input=src + tests, text=True, check=True)
    subprocess.run([exe], check=True)

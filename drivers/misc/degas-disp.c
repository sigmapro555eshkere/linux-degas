// SPDX-License-Identifier: GPL-2.0-only
/*
 * degas-disp: повтор «пинка» DSI, которым прошивка degas выводит кадр на панель.
 *
 * Зачем. На Xiaomi 14T (MT6897) mainline поднимает efifb на памяти кадра
 * 0xfcc2f000, и запись в /dev/fb0 доходит до этой памяти: проверено на железе
 * 2026-11-24 21:47 — кадр читался как 0x00, после записи как 0xff. Экран при
 * этом не изменился. Панель degas — n12a_36_02_0b_dsc_cmd, то есть command
 * mode: она держит кадр сама и обновляется по командам DSI, а не сканированием
 * памяти. Значит нужен «пинок» DSI, а из userspace его не сделать: на arm64
 * /dev/mem не отдаёт MMIO, потому что valid_phys_addr_range()
 * (arch/arm64/mm/mmap.c) требует, чтобы адрес был описан в memblock как RAM.
 *
 * Откуда адреса и значения. Не придуманы, а перенесены из этого же репозитория:
 *
 *   Port-woa-uefi-Xiaomi-14T/mu/Platforms/Xiaomi/degasPkg/
 *     Library/MemoryMapLib/MemoryMapLib.c
 *        — "Display MMIO" 0x14000000 + 0x800000
 *        — "Display Reserved" 0xfcc2f000 + 0xcea000
 *     Drivers/DegasGopDxe/DegasGop.c
 *        — DegasDisplayHardwareGuard(): девять «стражей»
 *        — DegasDisplayRefresh():       последовательность записи
 *        — DegasDisplayIdle():          ожидание BIT31 в 0x1400d00c
 *
 * Прошивка панель НЕ инициализирует: она сверяет стражи и при несовпадении
 * возвращает EFI_UNSUPPORTED. Инициализацию делает LK до UEFI. Поэтому драйвер
 * ведёт себя так же: стражи не совпали — не пишем ничего, только логируем.
 * Это защита от записи «вслепую» в чужое состояние.
 *
 * HACK(degas): reuse the LK display pipeline for EFI DRM. For the
 * n12a 36-02-0b P2 and experimental 42-02-0a panels, only the DDIC needs a new refresh setting.
 *
 * Почему драйвер сам ищет узел, а не получает platform_device. Узлы
 * /reserved-memory не превращаются в platform_device: of_platform_default_
 * populate() создаёт их только для восьми compatible из reserved_mem_matches[]
 * (drivers/of/platform.c:490), и "mediatek,framebuffer" в этот список не входит.
 * Поэтому здесь device_initcall и of_find_compatible_node(), а не platform_driver.
 */

#include <linux/cacheflush.h>
#include <linux/cpufreq.h>
#include <linux/delay.h>
#include <linux/degas-disp.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_graph.h>
#include <linux/pm_qos.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>
#include <video/mipi_display.h>

/* Геометрия кадра: stride и virtual_size из /sys/class/graphics/fb0
 * (4992 и 1220,2712), совпадает с PcdFrameBuffer* прошивки. */
#define DEGAS_FB_BASE		0xfcc2f000
#define DEGAS_FB_WIDTH		1220
#define DEGAS_FB_PITCH		4992
#define DEGAS_FB_HEIGHT		2712
#define DEGAS_FB_SIZE		(DEGAS_FB_PITCH * DEGAS_FB_HEIGHT)

/* MemoryMapLib.c: "Display MMIO", 0x14000000, 0x800000. */
#define DEGAS_DISP_BASE		0x14000000
#define DEGAS_DISP_SIZE		0x800000

/* DegasDisplayFlush() and GceFramePacket.h use the MT6897 INTSTA bits. */
#define DEGAS_DSI_INTSTA	0x1400d00c
#define DEGAS_DSI_BUSY		BIT(31)
#define DEGAS_DSI_FRAME_DONE	BIT(4)
#define DEGAS_DSI_CMD_DONE	BIT(1)
#define DEGAS_DSI_TE_READY	BIT(2)
#define DEGAS_POLL_US		100
#define DEGAS_TIMEOUT_US	100000
#define DEGAS_TE_TIMEOUT_US	25000
#define DEGAS_TE_PERIOD_144_US	6944
#define DEGAS_TE_ADVANCE_MAX_US	2000
#define DEGAS_P2_TE_ADVANCE_US	2000

/* MT6897 mtk_dsi_cmdq() and the LK frame trigger use this command queue. */
#define DEGAS_DSI_START		0x1400d000
#define DEGAS_DSI_CMDQ_SIZE	0x1400d060
#define DEGAS_DSI_CMDQ		0x1400dd00
#define DEGAS_DSI_CMDQ_MANUAL	BIT(15)
#define DEGAS_DSI_LONG_PACKET	2

/* DegasOpaque.h: both OVL pipes use the same pitch and opaque controls. */
#define DEGAS_OVL_OPAQUE_PITCH	(BIT(28) | DEGAS_FB_PITCH)
#define DEGAS_OVL_OPAQUE_CON	0x000021ff

/* Девять «стражей» из DegasDisplayHardwareGuard() (DegasGop.c:79-88). */
struct degas_guard {
	u32 addr;
	u32 want;
};

static const struct degas_guard degas_guards[] = {
	{ 0x14402f40, DEGAS_FB_BASE },	/* OVL0 addr */
	{ 0x14602f40, 0xfcc2f95c },	/* OVL1 addr */
	{ 0x14402038, 0x0a98026d },	/* OVL0 con */
	{ 0x14602038, 0x0a98026d },	/* OVL1 con */
	{ 0x1400d014, 0x00000000 },	/* DSI */
	{ 0x14001030, 0xbc7423ff },	/* MUTEX0 */
	{ 0x14201030, 0x9c6083ff },	/* MUTEX1 */
	{ 0x14401030, 0x00008007 },	/* MUTEX2 */
	{ 0x14601030, 0x00008007 },	/* MUTEX3 */
};

static void __iomem *disp_regs;
static void *disp_fb;
static DEFINE_MUTEX(degas_lock);
static enum degas_panel degas_requested __initdata;
static enum degas_panel degas_panel;
static bool degas_te_sync;
static unsigned int degas_te_advance_us;
static unsigned int degas_panel_hz;

/* HACK(degas): only for the P2 command-mode 120 Hz path, under degas_lock. */
static bool pipeline_enabled;
static bool frame_pending;
static u64 pipeline_started, pipeline_done, pipeline_errors, pipeline_overlaps;
static ktime_t pipeline_last_start;
static u64 pipeline_late_entry, pipeline_late_copy, pipeline_skipped;

/*
 * HACK(degas): on MT6897 the little cluster tops out at 2.2 GHz.
 * Request a temporary minimum only on the two faster policies. Keep
 * schedutil, cooling constraints and the user's own requests intact.
 * All state below is protected by degas_lock.
 */
#define DEGAS_BOOST_KHZ	2200000
#define DEGAS_BOOST_MS	48

static bool pipeline_boost;
static struct {
	struct cpufreq_policy *policy;
	struct freq_qos_request request;
} boosts[2];
static unsigned int boost_count;
static unsigned long boost_expires;

static void degas_drop_boost(void)
{
	while (boost_count) {
		unsigned int i = --boost_count;

		freq_qos_remove_request(&boosts[i].request);
		cpufreq_cpu_put(boosts[i].policy);
		boosts[i].policy = NULL;
	}
}

static void degas_boost_timeout(struct work_struct *work)
{
	guard(mutex)(&degas_lock);
	/* A frame may have extended the deadline while this work waited. */
	if (time_after_eq(jiffies, boost_expires))
		degas_drop_boost();
}
static DECLARE_DELAYED_WORK(boost_work, degas_boost_timeout);

static void degas_boost_frame(void)
{
	struct cpufreq_policy *policy;
	unsigned long delay = msecs_to_jiffies(DEGAS_BOOST_MS);
	unsigned int cpu;
	int ret;

	if (!pipeline_boost)
		return;

	if (!boost_count) {
		/* Do not boost for an isolated clock or notification update. */
		if (!pipeline_last_start ||
		    ktime_us_delta(ktime_get(), pipeline_last_start) > 25000)
			return;

		for_each_possible_cpu(cpu) {
			policy = cpufreq_cpu_get(cpu);
			if (!policy)
				continue;
			if (cpu != cpumask_first(policy->related_cpus) ||
			    policy->cpuinfo.max_freq <= DEGAS_BOOST_KHZ) {
				cpufreq_cpu_put(policy);
				continue;
			}
			ret = freq_qos_add_request(&policy->constraints,
						   &boosts[boost_count].request,
						   FREQ_QOS_MIN, DEGAS_BOOST_KHZ);
			if (ret < 0) {
				cpufreq_cpu_put(policy);
				continue;
			}
			boosts[boost_count++].policy = policy;
			if (boost_count == ARRAY_SIZE(boosts))
				break;
		}
	}
	if (boost_count) {
		boost_expires = jiffies + delay;
		mod_delayed_work(system_wq, &boost_work, delay);
	}
}

/* The current UEFI replaces the LK command line, including the build ID. */
static int __init degas_fps_setup(char *value)
{
	if (value && !strcmp(value, "p2"))
		degas_requested = DEGAS_PANEL_36_P2;
	else if (value && !strcmp(value, "n12a42"))
		degas_requested = DEGAS_PANEL_42;
	else
		return -EINVAL;

	return 0;
}
early_param("degas_fps", degas_fps_setup);

static enum degas_panel __init degas_find_panel(void)
{
	struct device_node *dsi __free(device_node) =
		of_find_compatible_node(NULL, NULL, "mediatek,dsi0");
	struct device_node *panel __free(device_node) = NULL;

	if (!of_device_is_available(dsi))
		return DEGAS_PANEL_DEFAULT;

	/* Both panels can be present. Only DSI0's outgoing link selects one. */
	panel = of_graph_get_remote_node(dsi, 0, 0);
	if (of_device_is_compatible(panel, "n12a_42_02_0a_dsc_cmd,lcm")) {
		if (degas_requested != DEGAS_PANEL_42)
			return DEGAS_PANEL_42_FIXED;
		pr_warn("degas-disp: experimental N12A 42 refresh, untested on device\n");
		return DEGAS_PANEL_42;
	}
	if (degas_requested == DEGAS_PANEL_36_P2 &&
	    of_device_is_compatible(panel, "n12a_36_02_0b_dsc_cmd,lcm"))
		return DEGAS_PANEL_36_P2;

	return DEGAS_PANEL_DEFAULT;
}

static inline void __iomem *reg(u32 addr)
{
	return disp_regs + (addr - DEGAS_DISP_BASE);
}

static bool degas_guards_match(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(degas_guards); i++)
		if (readl(reg(degas_guards[i].addr)) != degas_guards[i].want)
			return false;
	return true;
}

static void degas_dump_guards(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(degas_guards); i++) {
		u32 got = readl(reg(degas_guards[i].addr));

		pr_info("degas-disp: guard %#010x = %#010x %s\n",
			degas_guards[i].addr, got,
			got == degas_guards[i].want ? "ok" : "MISMATCH");
	}
}

static bool degas_ovl_ready(void)
{
	u32 pitch0 = readl(reg(0x14402044));
	u32 pitch1 = readl(reg(0x14602044));
	u32 con0, con1;

	if (pitch0 == DEGAS_FB_PITCH && pitch1 == DEGAS_FB_PITCH)
		return true;

	con0 = readl(reg(0x14402030));
	con1 = readl(reg(0x14602030));
	if (pitch0 == DEGAS_OVL_OPAQUE_PITCH &&
	    pitch1 == DEGAS_OVL_OPAQUE_PITCH &&
	    con0 == DEGAS_OVL_OPAQUE_CON && con1 == DEGAS_OVL_OPAQUE_CON)
		return true;

	pr_err("degas-disp: unexpected OVL state: CON=%08x/%08x PITCH=%08x/%08x\n",
	       con0, con1, pitch0, pitch1);
	return false;
}

static int degas_wait_dsi(u32 mask, u32 expected, const char *stage,
			  u32 *status)
{
	int ret;

	ret = readl_poll_timeout(reg(DEGAS_DSI_INTSTA), *status,
				 (*status & mask) == expected,
				 DEGAS_POLL_US, DEGAS_TIMEOUT_US);
	if (ret)
		pr_err("degas-disp: %s timed out, DSI INTSTA=%#010x\n", stage,
		       *status);
	return ret;
}

static int degas_dsi_write(const u8 *data, size_t len)
{
	u32 packet, status;
	unsigned int words = 1;
	size_t i;
	int ret;

	ret = degas_wait_dsi(DEGAS_DSI_BUSY, 0, "panel command setup", &status);
	if (ret)
		return ret;

	if (len == 2) {
		packet = (u32)data[1] << 24 | (u32)data[0] << 16 |
			 MIPI_DSI_DCS_SHORT_WRITE_PARAM << 8;
	} else {
		packet = (u32)len << 16 | MIPI_DSI_GENERIC_LONG_WRITE << 8 |
			 DEGAS_DSI_LONG_PACKET;
		for (i = 0; i < len; i += sizeof(u32)) {
			u32 payload = 0;
			size_t j;

			for (j = 0; j < sizeof(u32) && i + j < len; j++)
				payload |= (u32)data[i + j] << (8 * j);
			writel(payload, reg(DEGAS_DSI_CMDQ + words++ * sizeof(u32)));
		}
	}

	writel(packet, reg(DEGAS_DSI_CMDQ));
	writel(DEGAS_DSI_CMDQ_MANUAL | words, reg(DEGAS_DSI_CMDQ_SIZE));
	writel(~(u32)DEGAS_DSI_CMD_DONE, reg(DEGAS_DSI_INTSTA));
	if (readl(reg(DEGAS_DSI_INTSTA)) & DEGAS_DSI_CMD_DONE)
		return -EIO;

	writel(0, reg(DEGAS_DSI_START));
	writel(1, reg(DEGAS_DSI_START));
	return degas_wait_dsi(DEGAS_DSI_BUSY | DEGAS_DSI_CMD_DONE,
			      DEGAS_DSI_CMD_DONE, "panel command", &status);
}

static int degas_set_p2_refresh(unsigned int hz)
{
	/* Stock n12a36_fps*_p2 tables from panel-xiaomi-n12a-data.h in nyx. */
	static const u8 selector[] = { [60] = 0x30, [90] = 0x02,
				      [120] = 0x01, [144] = 0x00 };
	static const u8 page[] = { 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x08 };
	static const u8 offset14[] = { 0x6f, 0x14 };
	static const u8 offset20[] = { 0x6f, 0x20 };
	static const u8 normal14[] = { 0xb7, 0x03, 0xc2, 0x03, 0xc2,
				       0x08, 0x00, 0x08, 0x00, 0x08, 0x00, 0x08, 0x00 };
	static const u8 normal20[] = { 0xb7, 0x08, 0x00, 0x08, 0x00,
				       0x08, 0x00, 0x08, 0x00, 0x0c, 0x14, 0x0c, 0x14,
				       0x00, 0x00 };
	static const u8 fast14[] = { 0xb7, 0x04, 0xe5, 0x04, 0xe5,
				     0x0a, 0x6b, 0x0a, 0x6b, 0x0a, 0x6b, 0x0a, 0x6b };
	static const u8 fast20[] = { 0xb7, 0x0a, 0x6b, 0x0a, 0x6b,
				     0x0a, 0x6b, 0x0a, 0x6b, 0x0f, 0xba, 0x0f, 0xba,
				     0x00, 0x00 };
	u8 refresh[] = { 0x2f, 0 };
	const struct {
		const u8 *data;
		size_t len;
	} commands[] = {
		{ refresh, sizeof(refresh) },
		{ page, sizeof(page) },
		{ offset14, sizeof(offset14) },
		{ hz == 144 ? fast14 : normal14, sizeof(normal14) },
		{ offset20, sizeof(offset20) },
		{ hz == 144 ? fast20 : normal20, sizeof(normal20) },
	};
	unsigned int i;
	int ret;

	if (hz != 60 && hz != 90 && hz != 120 && hz != 144)
		return -EINVAL;

	refresh[1] = selector[hz];
	for (i = 0; i < ARRAY_SIZE(commands); i++) {
		ret = degas_dsi_write(commands[i].data, commands[i].len);
		if (ret)
			return ret;
	}

	return 0;
}

/* HACK(degas): n12a42_fps* from nyx panel-xiaomi-n12a-data.h. */
static int degas_set_42_refresh(unsigned int hz)
{
	static const u8 mode60[][2] = { { 0x5a, 0x01 }, { 0x2f, 0x30 }, { 0x6d, 0x00 } };
	static const u8 selector[] = { [90] = 0x01, [120] = 0x00, [144] = 0x02 };
	u8 refresh[] = { 0x2f, 0 };
	unsigned int i;
	int ret;

	if (hz == 60) {
		for (i = 0; i < ARRAY_SIZE(mode60); i++) {
			ret = degas_dsi_write(mode60[i], sizeof(mode60[i]));
			if (ret)
				return ret;
		}
		return 0;
	}

	if (hz != 90 && hz != 120 && hz != 144)
		return -EINVAL;
	refresh[1] = selector[hz];
	return degas_dsi_write(refresh, sizeof(refresh));
}

static int degas_wait_te_poll(unsigned int timeout_us, unsigned int poll_us)
{
	u32 status;

	/* W0C: discard the previous edge without clearing other DSI flags. */
	writel(~(u32)DEGAS_DSI_TE_READY, reg(DEGAS_DSI_INTSTA));
	return readl_poll_timeout(reg(DEGAS_DSI_INTSTA), status,
				  status & DEGAS_DSI_TE_READY,
				  poll_us, timeout_us);
}

static int degas_wait_te(unsigned int timeout_us)
{
	return degas_wait_te_poll(timeout_us, DEGAS_POLL_US);
}

static void degas_wait_frame_advance(unsigned int advance_us)
{
	unsigned int delay_us = DEGAS_TE_PERIOD_144_US - advance_us;
	ktime_t edge;
	int ret;

	ret = degas_wait_te_poll(DEGAS_TE_TIMEOUT_US, 25);
	if (!ret) {
		edge = ktime_get();
		usleep_range(delay_us, delay_us + 50);
		/* If the wakeup missed the target, fall back to ordinary TE. */
		if (ktime_us_delta(ktime_get(), edge) < DEGAS_TE_PERIOD_144_US - 100)
			return;
		ret = degas_wait_te(DEGAS_TE_TIMEOUT_US);
	}
	if (ret)
		pr_warn_ratelimited("degas-disp: TE wait timed out, submitting frame\n");
}

/*
 * Both OVL halves read the same backing store. ADDCON_DBG.ROI_Y is
 * bits 28:16 at offset 0x244 (MT6897 mtk_disp_ovl.c). The previous
 * end position persists while idle. Never use it as progress until
 * both counters have restarted with BUSY set for the new transfer.
 */
static unsigned int degas_ovl_y(u32 base)
{
	return (readl(reg(base + 0x244)) >> 16) & 0x1fff;
}

static bool degas_scanning(void)
{
	return (readl(reg(DEGAS_DSI_INTSTA)) & DEGAS_DSI_BUSY) &&
	       degas_ovl_y(0x14402000) < DEGAS_FB_HEIGHT &&
	       degas_ovl_y(0x14602000) < DEGAS_FB_HEIGHT;
}

static int degas_drain_frame(void)
{
	u32 status;
	int ret;

	if (!frame_pending)
		return 0;

	ret = degas_wait_dsi(DEGAS_DSI_BUSY | DEGAS_DSI_FRAME_DONE,
			     DEGAS_DSI_FRAME_DONE, "pipeline drain", &status);
	if (!ret) {
		frame_pending = false;
		pipeline_done++;
	}
	return ret;
}

/* The register sequence is shared with DegasDisplayRefresh() in UEFI. */
static int degas_refresh(u32 *status, bool pipeline)
{
	bool advance = degas_te_sync && degas_panel_hz == 144 &&
		       degas_te_advance_us;
	int ret;

	if (!pipeline)
		dcache_clean_poc((unsigned long)disp_fb,
				 (unsigned long)disp_fb + DEGAS_FB_SIZE);

	/* HACK(degas): mirror the TE-gated trigger in UEFI's GceFramePacket.h. */
	if (degas_te_sync && !advance) {
		ret = degas_wait_te_poll(DEGAS_TE_TIMEOUT_US, pipeline ? 25 : DEGAS_POLL_US);
		if (ret && pipeline)
			return ret;
		if (ret)
			pr_warn_ratelimited("degas-disp: TE wait timed out, submitting frame\n");
		else
			pr_info_once("degas-disp: starting frame on a fresh TE edge\n");
	}

	/* DSI: прерывания, снятие сброса, старт передачи. */
	writel(readl(reg(0x1400d190)) | BIT(1), reg(0x1400d190));
	writel(readl(reg(0x1400d190)) | BIT(2), reg(0x1400d190));
	writel(0, reg(0x1400d008));
	writel(readl(reg(0x1400d014)) & ~3U, reg(0x1400d014));
	writel(0x55, reg(0x1400d100));
	writel(readl(reg(0x1400d104)) | BIT(0), reg(0x1400d104));

	/* Мутексы 1, 3, 0, 2 — тот же порядок, что в прошивке. */
	writel(0, reg(0x14201008));
	writel(1, reg(0x14201020));
	writel(0, reg(0x14601008));
	writel(1, reg(0x14601020));
	writel(0, reg(0x14001008));
	writel(1, reg(0x14001020));
	writel(0, reg(0x14401008));
	writel(1, reg(0x14401020));

	ret = degas_wait_dsi(DEGAS_DSI_BUSY, 0, "DSI setup", status);
	if (ret)
		return ret;

	writel(0x002c3909, reg(DEGAS_DSI_CMDQ));
	writel(DEGAS_DSI_CMDQ_MANUAL | 1, reg(DEGAS_DSI_CMDQ_SIZE));

	/* W0C: clear the old FRAME_DONE latch and preserve all other flags. */
	writel(~(u32)DEGAS_DSI_FRAME_DONE, reg(DEGAS_DSI_INTSTA));
	*status = readl(reg(DEGAS_DSI_INTSTA));
	if (*status & DEGAS_DSI_FRAME_DONE) {
		pr_err("degas-disp: could not clear FRAME_DONE, DSI INTSTA=%#010x\n",
		       *status);
		return -EIO;
	}

	/* HACK(degas): start ahead of scanout on P2 at 144 Hz. A full
	 * firmware-path DSI transfer takes about 7.4 ms, longer than 6.94 ms.
	 */
	if (advance)
		degas_wait_frame_advance(degas_te_advance_us);

	writel(readl(reg(DEGAS_DSI_START)) & ~1U, reg(DEGAS_DSI_START));
	writel(readl(reg(DEGAS_DSI_START)) | BIT(0), reg(DEGAS_DSI_START));

	if (pipeline) {
		bool scanning;
		ktime_t now = ktime_get();

		/* Count gaps longer than 1.5 periods, including client pauses. */
		if (pipeline_last_start && ktime_us_delta(now, pipeline_last_start) > 12500)
			pipeline_skipped++;
		pipeline_last_start = now;
		pipeline_started++;
		frame_pending = true;
		ret = read_poll_timeout(degas_scanning, scanning, scanning, 20, 1000, false);
		if (!ret)
			return 0;

		/* A late wakeup or a stalled counter requires synchronous completion. */
		return degas_drain_frame();
	}

	/* BUSY can still be clear immediately after START. Require a new frame. */
	return degas_wait_dsi(DEGAS_DSI_BUSY | DEGAS_DSI_FRAME_DONE,
			      DEGAS_DSI_FRAME_DONE, "frame transfer", status);
}

/*
 * Only overwrite complete rows already consumed by BOTH pipes. Keep a
 * guard band behind the slower pipe. A stalled or invalid counter, and
 * the last band, always take the FRAME_DONE + !BUSY path. No new DSI
 * transaction can start until that check succeeds.
 */
static int degas_wait_rows(unsigned int end)
{
	unsigned int left, right;
	ktime_t deadline;

	if (!frame_pending)
		return 0;
	if (end + 8 >= DEGAS_FB_HEIGHT)
		return degas_drain_frame();

	deadline = ktime_add_us(ktime_get(), 1000);
	do {
		left = degas_ovl_y(0x14402000);
		right = degas_ovl_y(0x14602000);
		if (left >= DEGAS_FB_HEIGHT || right >= DEGAS_FB_HEIGHT)
			break;
		if (min(left, right) >= end + 8)
			return 0;
		usleep_range(20, 50);
	} while (ktime_before(ktime_get(), deadline));

	return degas_drain_frame();
}

/* HACK(degas): return -EOPNOTSUPP only when the normal sysfb copy is safe. */
int degas_disp_pipeline(unsigned int hz, degas_copy_rows_t copy, void *data)
{
	unsigned long base = (unsigned long)disp_fb;
	unsigned int first, end;
	u32 status;
	int ret;

	mutex_lock(&degas_lock);
	if (!pipeline_enabled || !degas_te_sync || !copy || hz != 120 ||
	    degas_panel_hz != hz) {
		ret = degas_drain_frame();
		if (!ret)
			ret = -EOPNOTSUPP;
		goto out;
	}

	if (!base || !degas_guards_match() || !degas_ovl_ready()) {
		ret = -EIO;
		goto out;
	}
	if (!frame_pending) {
		ret = degas_wait_dsi(DEGAS_DSI_BUSY, 0, "pipeline idle", &status);
		if (ret)
			goto out;
	}

	degas_boost_frame();

	/* Diagnostic thresholds relative to the preceding DSI START. */
	if (pipeline_last_start && ktime_us_delta(ktime_get(), pipeline_last_start) > 6000)
		pipeline_late_entry++;

	for (first = 0; first < DEGAS_FB_HEIGHT; first = end) {
		end = min(first + 128, DEGAS_FB_HEIGHT);
		ret = degas_wait_rows(end);
		if (ret)
			goto out;
		if (!first && frame_pending)
			pipeline_overlaps++;
		copy(data, first, end);
		dcache_clean_poc(base + first * DEGAS_FB_PITCH,
				 base + end * DEGAS_FB_PITCH);
	}

	if (pipeline_last_start && ktime_us_delta(ktime_get(), pipeline_last_start) > 8200)
		pipeline_late_copy++;
	ret = degas_refresh(&status, true);
out:
	if (ret && ret != -EOPNOTSUPP) {
		pipeline_errors++;
		pipeline_enabled = false;
		degas_drop_boost();
	}
	mutex_unlock(&degas_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(degas_disp_pipeline);

enum degas_frame {
	DEGAS_FRAME_CURRENT,
	DEGAS_FRAME_GREY,
	DEGAS_FRAME_PATTERN,
};

static void degas_fill_pattern(void)
{
	static const u32 bands[] = { 0xffffffff, 0xffff0000, 0xff00ff00, 0xff0000ff };
	u32 *row = disp_fb;
	unsigned int y;

	for (y = 0; y < DEGAS_FB_HEIGHT; y++) {
		memset32(row, bands[y * ARRAY_SIZE(bands) / DEGAS_FB_HEIGHT],
			 DEGAS_FB_WIDTH);
		row += DEGAS_FB_PITCH / sizeof(*row);
	}
}

static int degas_push_frame(enum degas_frame frame, bool report, unsigned int hz)
{
	static const char * const frame_names[] = {
		[DEGAS_FRAME_CURRENT] = "current frame",
		[DEGAS_FRAME_GREY] = "grey frame",
		[DEGAS_FRAME_PATTERN] = "4-band pattern",
	};
	u32 status;
	int ret;

	mutex_lock(&degas_lock);
	if (!disp_fb) {
		ret = -ENODEV;
		goto out_unlock;
	}
	if (!degas_guards_match()) {
		pr_err("degas-disp: guards do not match, not touching the display\n");
		degas_dump_guards();
		ret = -EIO;
		goto out_unlock;
	}
	if (!degas_ovl_ready()) {
		ret = -EIO;
		goto out_unlock;
	}
	ret = degas_drain_frame();
	if (ret)
		goto out_unlock;
	ret = degas_wait_dsi(DEGAS_DSI_BUSY, 0, "DSI idle before transfer", &status);
	if (ret)
		goto out_unlock;

	if (hz && hz != degas_panel_hz &&
	    (degas_panel == DEGAS_PANEL_36_P2 || degas_panel == DEGAS_PANEL_42)) {
		/* A partial sequence leaves the DDIC in an unknown mode. */
		degas_panel_hz = 0;
		ret = degas_panel == DEGAS_PANEL_42 ? degas_set_42_refresh(hz) :
						      degas_set_p2_refresh(hz);
		if (ret)
			goto out_unlock;
		degas_panel_hz = hz;
	}

	if (frame == DEGAS_FRAME_GREY)
		memset(disp_fb, 0x80, DEGAS_FB_SIZE);
	else if (frame == DEGAS_FRAME_PATTERN)
		degas_fill_pattern();

	ret = degas_refresh(&status, false);
	if (!ret && report)
		pr_info_ratelimited("degas-disp: %s complete, DSI INTSTA=%#010x\n",
				    frame_names[frame], status);

out_unlock:
	mutex_unlock(&degas_lock);
	return ret;
}

static ssize_t degas_do(enum degas_frame frame, const char *buf, size_t count)
{
	int ret, val;

	if (kstrtoint(buf, 0, &val) || val != 1)
		return -EINVAL;

	ret = degas_push_frame(frame, true, 0);
	return ret < 0 ? ret : count;
}

bool degas_disp_matches(phys_addr_t base, int width, int height, int pitch)
{
	struct device_node *np;

	if (base != DEGAS_FB_BASE || width != DEGAS_FB_WIDTH ||
	    height != DEGAS_FB_HEIGHT || pitch != DEGAS_FB_PITCH)
		return false;

	np = of_find_compatible_node(NULL, NULL, "mediatek,framebuffer");
	of_node_put(np);
	return np != NULL;
}
EXPORT_SYMBOL_GPL(degas_disp_matches);

void *degas_disp_scanout(void)
{
	/* Only publish the built-in driver's permanent framebuffer mapping. */
	return smp_load_acquire(&disp_fb);
}
EXPORT_SYMBOL_GPL(degas_disp_scanout);

enum degas_panel degas_disp_panel(void)
{
	return degas_panel;
}
EXPORT_SYMBOL_GPL(degas_disp_panel);

int degas_disp_flush(unsigned int hz)
{
	return degas_push_frame(DEGAS_FRAME_CURRENT, false, hz);
}
EXPORT_SYMBOL_GPL(degas_disp_flush);

static ssize_t poke_store(struct kobject *kobj,
			  struct kobj_attribute *attr,
			  const char *buf, size_t count)
{
	return degas_do(DEGAS_FRAME_GREY, buf, count);
}

static ssize_t pattern_store(struct kobject *kobj,
			     struct kobj_attribute *attr,
			     const char *buf, size_t count)
{
	return degas_do(DEGAS_FRAME_PATTERN, buf, count);
}

static ssize_t refresh_store(struct kobject *kobj, struct kobj_attribute *attr,
			     const char *buf, size_t count)
{
	return degas_do(DEGAS_FRAME_CURRENT, buf, count);
}

static ssize_t guards_show(struct kobject *kobj,
			   struct kobj_attribute *attr, char *buf)
{
	unsigned int i;
	ssize_t n = 0;

	mutex_lock(&degas_lock);
	for (i = 0; i < ARRAY_SIZE(degas_guards); i++) {
		u32 got = readl(reg(degas_guards[i].addr));

		n += sysfs_emit_at(buf, n, "%#010x %#010x %s\n",
				   degas_guards[i].addr, got,
				   got == degas_guards[i].want ? "ok" : "MISMATCH");
	}
	mutex_unlock(&degas_lock);
	return n;
}

static ssize_t te_period_ns_show(struct kobject *kobj,
				 struct kobj_attribute *attr, char *buf)
{
	const unsigned int intervals = 4;
	u64 start = 0, end = 0;
	unsigned int i;
	int ret;

	mutex_lock(&degas_lock);
	if (degas_panel != DEGAS_PANEL_36_P2) {
		ret = -EOPNOTSUPP;
		goto out_unlock;
	}
	if (!degas_guards_match()) {
		ret = -EIO;
		goto out_unlock;
	}

	for (i = 0; i <= intervals; i++) {
		ret = degas_wait_te(DEGAS_TIMEOUT_US);
		if (ret)
			goto out_unlock;
		end = ktime_get_ns();
		if (!i)
			start = end;
	}
	ret = sysfs_emit(buf, "%llu\n", div_u64(end - start, intervals));
out_unlock:
	mutex_unlock(&degas_lock);
	return ret;
}

static ssize_t te_sync_show(struct kobject *kobj,
			    struct kobj_attribute *attr, char *buf)
{
	bool enabled;

	mutex_lock(&degas_lock);
	enabled = degas_te_sync;
	mutex_unlock(&degas_lock);
	return sysfs_emit(buf, "%u\n", enabled);
}

static ssize_t te_sync_store(struct kobject *kobj,
			     struct kobj_attribute *attr, const char *buf,
			     size_t count)
{
	bool enabled;
	int ret;

	ret = kstrtobool(buf, &enabled);
	if (ret)
		return ret;

	mutex_lock(&degas_lock);
	if (degas_panel == DEGAS_PANEL_36_P2)
		degas_te_sync = enabled;
	else
		ret = -EOPNOTSUPP;
	mutex_unlock(&degas_lock);
	return ret ? ret : count;
}

static ssize_t te_advance_us_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%u\n", READ_ONCE(degas_te_advance_us));
}

static ssize_t te_advance_us_store(struct kobject *kobj,
				   struct kobj_attribute *attr, const char *buf,
				   size_t count)
{
	unsigned int advance_us;
	int ret;

	if (degas_panel != DEGAS_PANEL_36_P2)
		return -EOPNOTSUPP;

	ret = kstrtouint(buf, 10, &advance_us);
	if (ret)
		return ret;
	if (advance_us > DEGAS_TE_ADVANCE_MAX_US)
		return -ERANGE;

	mutex_lock(&degas_lock);
	WRITE_ONCE(degas_te_advance_us, advance_us);
	mutex_unlock(&degas_lock);
	return count;
}

static ssize_t pipeline_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	guard(mutex)(&degas_lock);
	return sysfs_emit(buf, "%u\n", pipeline_enabled);
}

static ssize_t pipeline_store(struct kobject *kobj, struct kobj_attribute *attr,
			      const char *buf, size_t count)
{
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;

	guard(mutex)(&degas_lock);
	if (degas_panel != DEGAS_PANEL_36_P2 || (enable && !degas_te_sync))
		return -EOPNOTSUPP;
	ret = degas_drain_frame();
	if (ret)
		return ret;
	if (!enable)
		degas_drop_boost();
	pipeline_enabled = enable;
	return count;
}

static ssize_t pipeline_boost_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	guard(mutex)(&degas_lock);
	return sysfs_emit(buf, "%u\n", pipeline_boost);
}

static ssize_t pipeline_boost_store(struct kobject *kobj, struct kobj_attribute *attr,
				    const char *buf, size_t count)
{
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;

	guard(mutex)(&degas_lock);
	if (degas_panel != DEGAS_PANEL_36_P2 || !IS_ENABLED(CONFIG_CPU_FREQ))
		return -EOPNOTSUPP;
	if (!enable)
		degas_drop_boost();
	pipeline_boost = enable;
	return count;
}

static struct kobj_attribute attr_pipeline_boost = __ATTR(pipeline_boost, 0600,
							 pipeline_boost_show,
							 pipeline_boost_store);

static ssize_t pipeline_stats_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	int len, ret;

	guard(mutex)(&degas_lock);
	ret = degas_drain_frame();
	if (ret)
		return ret;
	len = sysfs_emit(buf, "started=%llu done=%llu overlaps=%llu errors=%llu\n",
			 pipeline_started, pipeline_done, pipeline_overlaps, pipeline_errors);
	return len + sysfs_emit_at(buf, len, "entry6ms=%llu ready8200us=%llu gaps12500us=%llu\n",
				   pipeline_late_entry, pipeline_late_copy, pipeline_skipped);
}

static struct kobj_attribute attr_pipeline = __ATTR(pipeline, 0600, pipeline_show, pipeline_store);
static struct kobj_attribute attr_pipeline_stats = __ATTR(pipeline_stats, 0400,
							 pipeline_stats_show, NULL);
static struct kobj_attribute attr_poke = __ATTR_WO(poke);
static struct kobj_attribute attr_pattern = __ATTR_WO(pattern);
static struct kobj_attribute attr_refresh = __ATTR_WO(refresh);
static struct kobj_attribute attr_guards = __ATTR_RO(guards);
static struct kobj_attribute attr_te_period_ns = __ATTR(te_period_ns, 0400,
						       te_period_ns_show, NULL);
static struct kobj_attribute attr_te_sync = __ATTR(te_sync, 0600, te_sync_show, te_sync_store);
static struct kobj_attribute attr_te_advance_us = __ATTR(te_advance_us, 0600,
						       te_advance_us_show,
						       te_advance_us_store);

static struct attribute *degas_attrs[] = {
	&attr_pipeline.attr,
	&attr_pipeline_boost.attr,
	&attr_pipeline_stats.attr,
	&attr_poke.attr,
	&attr_pattern.attr,
	&attr_refresh.attr,
	&attr_guards.attr,
	&attr_te_period_ns.attr,
	&attr_te_sync.attr,
	&attr_te_advance_us.attr,
	NULL,
};

static const struct attribute_group degas_group = {
	.attrs = degas_attrs,
};

static struct kobject *degas_kobj;

static int __init degas_disp_init(void)
{
	struct device_node *np;
	struct resource fb_res;
	phys_addr_t fb_phys;
	void *fb;
	bool guards_match;
	int ret;

	np = of_find_compatible_node(NULL, NULL, "mediatek,framebuffer");
	if (!np) {
		pr_info("degas-disp: no mediatek,framebuffer node in DT\n");
		return -ENODEV;
	}

	ret = of_address_to_resource(np, 0, &fb_res);
	if (ret) {
		pr_err("degas-disp: no reg in framebuffer node\n");
		of_node_put(np);
		return ret;
	}
	fb_phys = fb_res.start;
	of_node_put(np);
	if (fb_phys != DEGAS_FB_BASE || resource_size(&fb_res) < DEGAS_FB_SIZE) {
		pr_err("degas-disp: unexpected framebuffer resource %pR\n", &fb_res);
		return -ENODEV;
	}

	disp_regs = ioremap(DEGAS_DISP_BASE, DEGAS_DISP_SIZE);
	if (!disp_regs) {
		pr_err("degas-disp: cannot map display MMIO\n");
		return -ENOMEM;
	}

	fb = memremap(fb_phys, DEGAS_FB_SIZE, MEMREMAP_WB);
	if (!fb) {
		pr_err("degas-disp: cannot map framebuffer at %pa\n", &fb_phys);
		iounmap(disp_regs);
		disp_regs = NULL;
		return -ENOMEM;
	}

	guards_match = degas_guards_match();
	pr_info("degas-disp: fb %pa %u bytes, guards %s\n", &fb_phys,
		DEGAS_FB_SIZE, guards_match ? "match" : "DO NOT match");
	if (!guards_match)
		degas_dump_guards();

	degas_kobj = kobject_create_and_add("degas-disp", kernel_kobj);
	if (!degas_kobj) {
		ret = -ENOMEM;
		goto err;
	}

	mutex_lock(&degas_lock);
	if (guards_match)
		degas_panel = degas_find_panel();
	if (degas_panel == DEGAS_PANEL_36_P2) {
		degas_te_sync = true;
		degas_te_advance_us = DEGAS_P2_TE_ADVANCE_US;
	}
	ret = sysfs_create_group(degas_kobj, &degas_group);
	if (!ret)
		smp_store_release(&disp_fb, fb);
	mutex_unlock(&degas_lock);
	if (ret) {
		kobject_put(degas_kobj);
		degas_kobj = NULL;
		goto err;
	}

	return 0;

err:
	memunmap(fb);
	iounmap(disp_regs);
	disp_regs = NULL;
	return ret;
}

static void __exit degas_disp_exit(void)
{
	if (degas_kobj) {
		sysfs_remove_group(degas_kobj, &degas_group);
		kobject_put(degas_kobj);
	}
	cancel_delayed_work_sync(&boost_work);
	degas_drop_boost();
	if (disp_fb)
		memunmap(disp_fb);
	if (disp_regs)
		iounmap(disp_regs);
}

module_init(degas_disp_init);
module_exit(degas_disp_exit);

MODULE_DESCRIPTION("degas: repeat the UEFI DSI flush from Linux");
MODULE_LICENSE("GPL");

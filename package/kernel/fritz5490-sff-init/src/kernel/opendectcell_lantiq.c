// SPDX-License-Identifier: GPL-2.0-only
/*
 * openDECTcell - DECT chip control for the AVM 7412, 7362 SL and 7490.
 *
 * Lantiq VR9 boards: reset and boot control for the DECT chip, through the
 * same /dev/dect0 ioctls as the ipq40xx module. The PCM/TDM link is not
 * ours here: kmod-lantiq-ssc-pcm runs the VR9 SSC (/dev/ssc-pcm0, 7412),
 * kmod-lantiq-tdm-pcm the VR9 TDM block (/dev/tdm-pcm0, 7362 SL, 7490), and
 * dect-stubd talks to them directly. This module's own SSC engine
 * (opendectcell_ssc.c) went when nothing used it any more (2026-10-29).
 *
 * Facts: docs/models/7412-DECT-analysis.md, docs/7412-spi-tdm-and-loader.md,
 * docs/models/7362SL-DECT-analysis.md, docs/models/7490-DECT-analysis.md.
 */
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/pinctrl/machine.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "opendectcell.h"

/* Reset GPIO 33, the boot-mode strap ("rd") GPIO 8 and the PCM clock enable
 * GPIO 7 ("the PCM clock-enable line"), all active high in the table; the module
 * drives reset/strap low to assert. GPIO7 must be high before the chip's
 * reset: the chip only starts its PCM bit clock (DCL) if it sees it. */
static struct gpiod_lookup_table fritz7412_gpio_lookup = {
	.dev_id = "dect0",
	.table = {
		GPIO_LOOKUP("gpio-xway", 33, "reset", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("gpio-xway", 8, "strap", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("gpio-xway", 7, "clk-en", GPIO_ACTIVE_HIGH),
		{},
	},
};

/* The 7362 SL: reset GPIO 30, low holds the chip in reset (stock board
 * table, [CR 7362SL/A-0001]); no clock-enable line. The boot strap is the
 * chip's TX line, GPIO 11, which is the USIF's RX pin: the ROM answers only
 * if it is held low while reset is released, as on the 7520 (observed on a
 * 7362 SL, 2026-11-01, docs/journals/bench-7362sl.md). */
static struct gpiod_lookup_table fritz7362sl_gpio_lookup = {
	.dev_id = "dect0",
	.table = {
		GPIO_LOOKUP("gpio-xway", 30, "reset", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("gpio-xway", 11, "strap", GPIO_ACTIVE_HIGH),
		{},
	},
};

/*
 * The 7490: the 7362 SL's lines. Reset GPIO 30, low holds the chip in
 * reset; the boot strap is GPIO 11, the USIF's RX pin, held low from before
 * reset until 15 ms after its release [CR 7490/A-0001 §4, §6]. No
 * clock-enable line: GPIO 7 is the FPGA's 12 MHz clock on this board
 * [CR 7490/A-0001 §4], driven by the SoC's clock output, not as a GPIO.
 *
 * The FPGA (a Xilinx Spartan-3E, configured slave serial) sits in the PCM
 * path: without it the bus has no clock [CR 7490/A-0003 §1]. Its lines, all
 * active high in the table, the module drives the levels itself: PROG_B
 * GPIO 15 (low clears the FPGA), CCLK GPIO 28, DIN GPIO 20, DONE GPIO 19
 * (input, high when configured) [CR 7490/A-0003 §3.2]. "fpga-clk" (GPIO 7)
 * is only taken as a GPIO at unload, to stop the clock (see
 * dect_fpga_release_locked()).
 */
static struct gpiod_lookup_table fritz7490_gpio_lookup = {
	.dev_id = "dect0",
	.table = {
		GPIO_LOOKUP("gpio-xway", 30, "reset", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("gpio-xway", 11, "strap", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("gpio-xway", 15, "fpga-prog", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("gpio-xway", 28, "fpga-cclk", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("gpio-xway", 20, "fpga-din", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("gpio-xway", 19, "fpga-done", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("gpio-xway", 7, "fpga-clk", GPIO_ACTIVE_HIGH),
		{},
	},
};

/*
 * The 7490 FPGA's 12 MHz clock: the VR9 CGU's clock output 1, on GPIO 7
 * (pin group "clkout1", function "cgu", mainline pinctrl-xway.c), 12 MHz
 * being one of its rates (mainline arch/mips/lantiq/xway/sysctrl.c). The
 * stock loader switches it on just before configuring the FPGA
 * [CR 7490/A-0003 §3.4]. The pad must also be an output: the mux alone
 * leaves the direction as it was (pinctrl-xway parameter 4 = output).
 * And push-pull: the vendor sets the pad's OD bit [CR 7490/A-0006 §2],
 * which pinctrl-xway calls open-drain off (parameter 1 = 0); the mux and
 * the direction leave that bit as it was, unlike a GPIO output.
 */
#define XWAY_PINMUX_DEV		"1e100b10.pinmux"
#define XWAY_PAD_OPEN_DRAIN(on)	((1UL << 16) | (on))
#define XWAY_PAD_OUTPUT(on)	((4UL << 16) | (on))
#define FPGA_CLOCK_STATE	"fpga-clock"

static unsigned long fpga_clk_pad[] = {
	XWAY_PAD_OPEN_DRAIN(0),
	XWAY_PAD_OUTPUT(1),
};

static const struct pinctrl_map fritz7490_fpga_maps[] = {
	PIN_MAP_MUX_GROUP("dect0", FPGA_CLOCK_STATE, XWAY_PINMUX_DEV,
			  "clkout1", "cgu"),
	PIN_MAP_CONFIGS_PIN("dect0", FPGA_CLOCK_STATE, XWAY_PINMUX_DEV,
			    "io7", fpga_clk_pad),
};

struct dect_fpga {
	const char *clk_dev;		/* clkdev name of the clock output */
	const char *clk_con;
	unsigned long clk_rate;
	const struct pinctrl_map *maps;	/* state FPGA_CLOCK_STATE */
	unsigned int n_maps;
};

static const struct dect_fpga fritz7490_fpga = {
	.clk_dev = "1f103000.cgu",
	.clk_con = "clkout1",
	.clk_rate = 12000000,
	.maps = fritz7490_fpga_maps,
	.n_maps = ARRAY_SIZE(fritz7490_fpga_maps),
};

/*
 * VR9 GPIO port 0 registers, as mainline pinctrl-xway.c lays them out:
 * direction at +0x08, alternate-function selects ALT0 at +0x0C and ALT1 at
 * +0x10, one bit per pin. Requesting a pin as a GPIO switches it to the GPIO
 * function and pinctrl-lantiq never switches it back, so a strap on a UART
 * pin must be handed back to the UART by hand.
 */
#define XWAY_GPIO_BASE		0x1e100b10
#define XWAY_P0_DIR		0x08
#define XWAY_P0_ALT0		0x0c
#define XWAY_P0_ALT1		0x10

struct dect_board {
	const char *compatible;
	const char *transport;
	struct gpiod_lookup_table *gpio_lookup;
	/*
	 * Port-0 pin the strap borrows from a peripheral, and that
	 * peripheral's function (bit 0 = ALT0, bit 1 = ALT1); -1: none.
	 */
	int strap_pin;
	unsigned int strap_alt;
	const struct dect_fpga *fpga;	/* NULL: no FPGA in the PCM path */
};

static const struct dect_board dect_boards[] = {
	{
		.compatible = "avm,fritz5490",
		.transport = "none",
		.gpio_lookup = &fritz7362sl_gpio_lookup,
		.strap_pin = 11,
		.strap_alt = 1,
	},
	{
		.compatible = "avm,fritz5490-micron",
		.transport = "none",
		.gpio_lookup = &fritz7362sl_gpio_lookup,
		.strap_pin = 11,
		.strap_alt = 1,
	},
	{
		.compatible = "avm,fritz7412",
		.transport = "none",	/* PCM: kmod-lantiq-ssc-pcm */
		.gpio_lookup = &fritz7412_gpio_lookup,
		.strap_pin = -1,
	},
	{
		.compatible = "avm,fritz7362sl",
		.transport = "none",	/* PCM: kmod-lantiq-tdm-pcm */
		.gpio_lookup = &fritz7362sl_gpio_lookup,
		.strap_pin = 11,	/* USIF uart_rx: function 1, ALT0 */
		.strap_alt = 1,
	},
	{
		.compatible = "avm,fritz7490",
		.transport = "none",	/* PCM: kmod-lantiq-tdm-pcm */
		.gpio_lookup = &fritz7490_gpio_lookup,
		.strap_pin = 11,	/* USIF uart_rx: function 1, ALT0 */
		.strap_alt = 1,
		.fpga = &fritz7490_fpga,
	},
	{
		/* Same board; OpenWrt's image for boxes with Micron NAND. */
		.compatible = "avm,fritz7490-micron",
		.transport = "none",	/* PCM: kmod-lantiq-tdm-pcm */
		.gpio_lookup = &fritz7490_gpio_lookup,
		.strap_pin = 11,	/* USIF uart_rx: function 1, ALT0 */
		.strap_alt = 1,
		.fpga = &fritz7490_fpga,
	},
};

struct opendectcell {
	struct miscdevice misc;
	struct mutex lock;
	const struct dect_board *board;
	struct gpio_desc *reset;
	bool opened;
	struct gpio_desc *strap;
	struct gpio_desc *clk_en;
	void __iomem *gpio_base;	/* port 0, map only: pinctrl owns it */
	/* FPGA (board->fpga): held from the first DECT_IOC_FPGA to unload */
	bool fpga_maps;
	struct clk *fpga_clk;
	struct pinctrl *fpga_pinctrl;
	struct gpio_desc *fpga_prog;
	struct gpio_desc *fpga_cclk;
	struct gpio_desc *fpga_din;
	struct gpio_desc *fpga_done;
};

static struct opendectcell dect;

static int dect_open(struct inode *inode, struct file *file)
{
	struct opendectcell *dw = &dect;
	int ret;

	ret = nonseekable_open(inode, file);
	if (ret)
		return ret;

	mutex_lock(&dw->lock);
	if (dw->opened) {
		ret = -EBUSY;
		goto out;
	}

	/* Request and start with reset released (the line high). */
	dw->reset = gpiod_get(dw->misc.this_device, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(dw->reset)) {
		ret = PTR_ERR(dw->reset);
		dw->reset = NULL;
		goto out;
	}
	/*
	 * The boot-mode strap ("rd", GPIO8) is claimed lazily, on the first
	 * DECT_IOC_STRAP: claiming it changes the pin, which the 7412's chip
	 * does not tolerate at reset, so an unused strap must stay untouched.
	 */

	dw->opened = true;
	file->private_data = dw;
	ret = 0;
out:
	mutex_unlock(&dw->lock);
	return ret;
}

/*
 * Let go of the strap: the line becomes an input again (never left driven),
 * and where it is borrowed from a peripheral (the 7362 SL's USIF RX) that
 * peripheral gets its pin function back. The read-modify-write cannot
 * serialize against pinctrl-xway; nothing else changes port 0's mux while
 * the chip is being loaded.
 */
static void dect_unstrap_locked(struct opendectcell *dw)
{
	const struct dect_board *b = dw->board;
	u32 bit, v;

	if (!dw->strap)
		return;
	gpiod_direction_input(dw->strap);
	gpiod_put(dw->strap);
	dw->strap = NULL;
	if (b->strap_pin < 0 || !dw->gpio_base)
		return;
	bit = BIT(b->strap_pin);
	v = __raw_readl(dw->gpio_base + XWAY_P0_DIR);
	__raw_writel(v & ~bit, dw->gpio_base + XWAY_P0_DIR);
	v = __raw_readl(dw->gpio_base + XWAY_P0_ALT0);
	v = (b->strap_alt & 1) ? v | bit : v & ~bit;
	__raw_writel(v, dw->gpio_base + XWAY_P0_ALT0);
	v = __raw_readl(dw->gpio_base + XWAY_P0_ALT1);
	v = (b->strap_alt & 2) ? v | bit : v & ~bit;
	__raw_writel(v, dw->gpio_base + XWAY_P0_ALT1);
}

static void dect_close_locked(struct opendectcell *dw)
{
	dect_unstrap_locked(dw);
	if (dw->reset) {
		/* Raw high releases this active-low reset before release. */
		gpiod_set_value(dw->reset, 1);
		gpiod_put(dw->reset);
		dw->reset = NULL;
	}
}

static int dect_release(struct inode *inode, struct file *file)
{
	struct opendectcell *dw = file->private_data;

	mutex_lock(&dw->lock);
	dect_close_locked(dw);
	dw->opened = false;
	mutex_unlock(&dw->lock);
	return 0;
}

/*
 * FPGA (slave serial), after the stock loader's sequence [CR 7490/A-0003
 * §3.3, A-0004 §8]: PROG_B low, 500 us, DONE must be low; PROG_B high,
 * 200 us; per bit, most significant first: CCLK low, DIN, CCLK high (1 us
 * per edge in the slow pass); then DONE high within about 1 s, after which
 * CCLK and DIN are left high. The fast pass is retried slowly if DONE
 * stays low.
 */
#define FPGA_DONE_TIMEOUT_MS	1000

/* Stop the clock, clear the FPGA, let go of everything; any partial state. */
static void dect_fpga_release_locked(struct opendectcell *dw)
{
	struct gpio_desc *clk_pin;

	if (dw->fpga_prog) {
		gpiod_set_value(dw->fpga_prog, 0);
		gpiod_put(dw->fpga_prog);
		dw->fpga_prog = NULL;
	}
	if (dw->fpga_cclk) {
		gpiod_put(dw->fpga_cclk);
		dw->fpga_cclk = NULL;
	}
	if (dw->fpga_din) {
		gpiod_put(dw->fpga_din);
		dw->fpga_din = NULL;
	}
	if (dw->fpga_done) {
		gpiod_put(dw->fpga_done);
		dw->fpga_done = NULL;
	}
	if (dw->fpga_pinctrl) {
		pinctrl_put(dw->fpga_pinctrl);
		dw->fpga_pinctrl = NULL;
		/*
		 * The clock output has no disable here (mainline sysctrl.c
		 * gives clkout no disable hook): taking the pin as a GPIO
		 * switches it from the clock to the GPIO function, held low.
		 */
		clk_pin = gpiod_get(dw->misc.this_device, "fpga-clk",
				    GPIOD_OUT_LOW);
		if (!IS_ERR(clk_pin))
			gpiod_put(clk_pin);
	}
	if (dw->fpga_clk) {
		clk_disable(dw->fpga_clk);
		clk_put(dw->fpga_clk);
		dw->fpga_clk = NULL;
	}
}

/* Clock on, pins claimed (PROG_B high, CCLK and DIN low); idempotent. */
static int dect_fpga_claim_locked(struct opendectcell *dw)
{
	const struct dect_fpga *f = dw->board->fpga;
	struct device *dev = dw->misc.this_device;
	struct pinctrl_state *state;

	if (dw->fpga_prog)
		return 0;

	dw->fpga_clk = clk_get_sys(f->clk_dev, f->clk_con);
	if (IS_ERR(dw->fpga_clk)) {
		pr_err("openDECTcell: FPGA clock %s.%s not found: %ld\n",
		       f->clk_dev, f->clk_con, PTR_ERR(dw->fpga_clk));
		dw->fpga_clk = NULL;
		return -ENODEV;
	}
	if (clk_set_rate(dw->fpga_clk, f->clk_rate) || clk_enable(dw->fpga_clk)) {
		pr_err("openDECTcell: FPGA clock %s.%s: %lu Hz refused\n",
		       f->clk_dev, f->clk_con, f->clk_rate);
		goto fail;
	}
	dw->fpga_pinctrl = pinctrl_get(dev);
	if (IS_ERR(dw->fpga_pinctrl)) {
		pr_err("openDECTcell: FPGA clock pin: %ld\n",
		       PTR_ERR(dw->fpga_pinctrl));
		dw->fpga_pinctrl = NULL;
		goto fail;
	}
	state = pinctrl_lookup_state(dw->fpga_pinctrl, FPGA_CLOCK_STATE);
	if (IS_ERR(state) || pinctrl_select_state(dw->fpga_pinctrl, state)) {
		pr_err("openDECTcell: FPGA clock pin: state not selected\n");
		goto fail;
	}

	dw->fpga_prog = gpiod_get(dev, "fpga-prog", GPIOD_OUT_HIGH);
	dw->fpga_cclk = gpiod_get(dev, "fpga-cclk", GPIOD_OUT_LOW);
	dw->fpga_din = gpiod_get(dev, "fpga-din", GPIOD_OUT_LOW);
	dw->fpga_done = gpiod_get(dev, "fpga-done", GPIOD_IN);
	if (IS_ERR(dw->fpga_prog) || IS_ERR(dw->fpga_cclk) ||
	    IS_ERR(dw->fpga_din) || IS_ERR(dw->fpga_done)) {
		pr_err("openDECTcell: FPGA lines not claimed\n");
		if (IS_ERR(dw->fpga_prog))
			dw->fpga_prog = NULL;
		if (IS_ERR(dw->fpga_cclk))
			dw->fpga_cclk = NULL;
		if (IS_ERR(dw->fpga_din))
			dw->fpga_din = NULL;
		if (IS_ERR(dw->fpga_done))
			dw->fpga_done = NULL;
		goto fail;
	}
	return 0;
fail:
	dect_fpga_release_locked(dw);
	return -ENODEV;
}

static void dect_fpga_shift(struct opendectcell *dw, const u8 *data, u32 len,
			    bool slow)
{
	u32 i;
	int bit;

	for (i = 0; i < len; i++) {
		for (bit = 7; bit >= 0; bit--) {
			gpiod_set_value(dw->fpga_cclk, 0);
			gpiod_set_value(dw->fpga_din, (data[i] >> bit) & 1);
			if (slow)
				udelay(1);
			gpiod_set_value(dw->fpga_cclk, 1);
			if (slow)
				udelay(1);
		}
		/* CCLK may pause in slave serial: let others run. */
		if ((i & 1023) == 1023)
			cond_resched();
	}
}

static int dect_fpga_program_locked(struct opendectcell *dw, const u8 *data,
				    u32 len, bool slow)
{
	unsigned long deadline;

	gpiod_set_value(dw->fpga_cclk, 0);
	gpiod_set_value(dw->fpga_din, 0);
	gpiod_set_value(dw->fpga_prog, 0);
	usleep_range(500, 600);
	if (gpiod_get_value(dw->fpga_done)) {
		pr_err("openDECTcell: FPGA DONE not low with PROG_B low\n");
		return -EIO;
	}
	gpiod_set_value(dw->fpga_prog, 1);
	usleep_range(200, 300);

	dect_fpga_shift(dw, data, len, slow);

	deadline = jiffies + msecs_to_jiffies(FPGA_DONE_TIMEOUT_MS) + 1;
	while (!gpiod_get_value(dw->fpga_done) && time_before(jiffies, deadline))
		usleep_range(10, 20);
	gpiod_set_value(dw->fpga_cclk, 1);
	gpiod_set_value(dw->fpga_din, 1);
	return gpiod_get_value(dw->fpga_done) ? 0 : -ETIMEDOUT;
}

static long dect_ioctl_fpga(struct opendectcell *dw, void __user *uarg)
{
	struct dect_ioc_fpga req;
	unsigned int i;
	u8 *data;
	int ret;

	if (!dw->board->fpga)
		return -EOPNOTSUPP;
	if (copy_from_user(&req, uarg, sizeof(req)))
		return -EFAULT;
	if (req.flags || !req.len || req.len > DECT_FPGA_MAX_BYTES)
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(req.reserved); i++)
		if (req.reserved[i])
			return -EINVAL;

	data = kvmalloc(req.len, GFP_KERNEL);
	if (!data)
		return -ENOMEM;
	if (copy_from_user(data, u64_to_user_ptr(req.data_ptr), req.len)) {
		kvfree(data);
		return -EFAULT;
	}

	mutex_lock(&dw->lock);
	ret = dect_fpga_claim_locked(dw);
	if (!ret) {
		req.attempts = 1;
		ret = dect_fpga_program_locked(dw, data, req.len, false);
		if (ret == -ETIMEDOUT) {
			req.attempts = 2;
			ret = dect_fpga_program_locked(dw, data, req.len, true);
		}
		req.done = gpiod_get_value(dw->fpga_done) ? 1 : 0;
		pr_info("openDECTcell: FPGA %s: %u bytes, %u pass(es)\n",
			req.done ? "configured" : "NOT configured", req.len,
			req.attempts);
	}
	mutex_unlock(&dw->lock);
	kvfree(data);

	if (ret != -ENODEV && copy_to_user(uarg, &req, sizeof(req)))
		return -EFAULT;
	return ret;
}

static long dect_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct opendectcell *dw = file->private_data;
	struct dect_ioc_info info = {};
	__u32 value;

	switch (cmd) {
	case DECT_IOC_INFO:
		info.version = DECT_IOC_VERSION;
		info.stage = DECT_STAGE_A;
		info.features = DECT_FEATURE_RESET | DECT_FEATURE_STRAP;
		if (dw->board->fpga)
			info.features |= DECT_FEATURE_FPGA;
		strscpy(info.board, dw->board->compatible, sizeof(info.board));
		strscpy(info.transport, dw->board->transport,
			sizeof(info.transport));
		if (copy_to_user((void __user *)arg, &info, sizeof(info)))
			return -EFAULT;
		return 0;
	case DECT_IOC_RESET:
		if (copy_from_user(&value, (void __user *)arg, sizeof(value)))
			return -EFAULT;
		if (value > 1)
			return -EINVAL;
		mutex_lock(&dw->lock);
		if (dw->reset)
			/* RESET(1) -> the line low; RESET(0) -> high. */
			gpiod_set_value(dw->reset, !value);
		mutex_unlock(&dw->lock);
		return 0;
	case DECT_IOC_STRAP:
		/* The chip samples its "rd" line (GPIO8) during reset. */
		if (copy_from_user(&value, (void __user *)arg, sizeof(value)))
			return -EFAULT;
		mutex_lock(&dw->lock);
		if (value) {
			/* fwload's "strap low": claim and drive low. */
			if (!dw->strap) {
				dw->strap = gpiod_get(dw->misc.this_device, "strap",
						      GPIOD_OUT_LOW);
				if (IS_ERR(dw->strap)) {
					dw->strap = NULL;
					mutex_unlock(&dw->lock);
					return -EOPNOTSUPP;
				}
			} else {
				gpiod_set_value(dw->strap, 0);
			}
		} else {
			/* fwload's "strap release" */
			dect_unstrap_locked(dw);
		}
		mutex_unlock(&dw->lock);
		return 0;
	case DECT_IOC_FPGA:
		return dect_ioctl_fpga(dw, (void __user *)arg);
	case DECT_IOC_PCM_CONFIG:
	case DECT_IOC_PCM_STEP:
	case DECT_IOC_PCM_REGS:
	case DECT_IOC_PCM_STATS:
	case DECT_IOC_PCM_TX_FRAME:
	case DECT_IOC_CAPTURE:
		/* PCM is kmod-lantiq-ssc-pcm's or kmod-lantiq-tdm-pcm's */
		return -EOPNOTSUPP;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations dect_fops = {
	.owner = THIS_MODULE,
	.open = dect_open,
	.release = dect_release,
	.unlocked_ioctl = dect_ioctl,
};

static int __init dect_init(void)
{
	const struct dect_board *board = NULL;
	struct device_node *root;
	const char *model = "unknown", *compatible = "unknown";
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(dect_boards); i++) {
		if (of_machine_is_compatible(dect_boards[i].compatible)) {
			board = &dect_boards[i];
			break;
		}
	}
	if (!board) {
		root = of_find_node_by_path("/");
		if (root) {
			of_property_read_string(root, "model", &model);
			of_property_read_string(root, "compatible", &compatible);
			of_node_put(root);
		}
		pr_err("opendectcell: unsupported board: model=%s compatible=%s\n",
		       model, compatible);
		return -ENODEV;
	}

	mutex_init(&dect.lock);
	dect.board = board;

	dect.misc.minor = MISC_DYNAMIC_MINOR;
	dect.misc.name = "dect0";
	dect.misc.mode = 0600;
	dect.misc.fops = &dect_fops;
	dect.misc.parent = NULL;

	gpiod_add_lookup_table(board->gpio_lookup);
	if (board->fpga) {
		ret = pinctrl_register_mappings(board->fpga->maps,
						board->fpga->n_maps);
		if (ret) {
			gpiod_remove_lookup_table(board->gpio_lookup);
			return ret;
		}
		dect.fpga_maps = true;
	}
	ret = misc_register(&dect.misc);
	if (ret) {
		if (dect.fpga_maps)
			pinctrl_unregister_mappings(board->fpga->maps);
		gpiod_remove_lookup_table(board->gpio_lookup);
		return ret;
	}

	/*
	 * PCM clock enable (GPIO7): high from module load to unload. The chip
	 * only starts its PCM bit clock if the line is high before its reset,
	 * and the stock firmware never lowers it again [CR A-0001]. Holding it
	 * per open() dropped it between dect-fwload and dect-stubd, and the
	 * bus stayed silent (observed on a 7412, 2026-10-28). Optional: another
	 * driver may already hold the line high.
	 */
	dect.clk_en = gpiod_get(dect.misc.this_device, "clk-en", GPIOD_OUT_HIGH);
	if (IS_ERR(dect.clk_en)) {
		pr_info("openDECTcell: clock-enable line not claimed: %ld\n",
			PTR_ERR(dect.clk_en));
		dect.clk_en = NULL;
	}

	/* Do not request the region: pinctrl-xway owns it. */
	if (board->strap_pin >= 0) {
		dect.gpio_base = ioremap(XWAY_GPIO_BASE, XWAY_P0_ALT1 + 4);
		if (!dect.gpio_base) {
			if (dect.clk_en)
				gpiod_put(dect.clk_en);
			misc_deregister(&dect.misc);
			if (dect.fpga_maps)
				pinctrl_unregister_mappings(board->fpga->maps);
			gpiod_remove_lookup_table(board->gpio_lookup);
			return -ENOMEM;
		}
	}

	pr_info("openDECTcell: chip control loaded for %s\n", board->compatible);
	return 0;
}

static void __exit dect_exit(void)
{
	misc_deregister(&dect.misc);
	mutex_lock(&dect.lock);
	dect_close_locked(&dect);
	dect_fpga_release_locked(&dect);
	mutex_unlock(&dect.lock);
	if (dect.gpio_base)
		iounmap(dect.gpio_base);
	if (dect.clk_en)
		gpiod_put(dect.clk_en);
	if (dect.fpga_maps)
		pinctrl_unregister_mappings(dect.board->fpga->maps);
	gpiod_remove_lookup_table(dect.board->gpio_lookup);
	pr_info("openDECTcell: chip control unloaded\n");
}

module_init(dect_init);
module_exit(dect_exit);

MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("openDECTcell contributors");
MODULE_DESCRIPTION("DECT chip control for the AVM 7412, 7362 SL and 7490");

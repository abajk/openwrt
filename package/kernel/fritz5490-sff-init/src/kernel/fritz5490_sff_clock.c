// SPDX-License-Identifier: GPL-2.0-only
#include <linux/clk.h>
#include <linux/err.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/pinctrl/machine.h>
#include <linux/platform_device.h>

static struct platform_device *pdev;
static struct clk *clock;
static struct pinctrl *pins;
static unsigned long pad[] = { (1UL << 16), (4UL << 16) | 1 };
static const struct pinctrl_map maps[] = {
	PIN_MAP_MUX_GROUP("fritz5490-sff-clock", "default", "1e100b10.pinmux", "clkout1", "cgu"),
	PIN_MAP_CONFIGS_PIN("fritz5490-sff-clock", "default", "1e100b10.pinmux", "io7", pad),
};

static int __init sff_clock_init(void)
{
	int ret;

	if (!of_machine_is_compatible("avm,fritz5490") &&
	    !of_machine_is_compatible("avm,fritz5490-micron"))
		return -ENODEV;
	ret = pinctrl_register_mappings(maps, ARRAY_SIZE(maps));
	if (ret)
		return ret;
	pdev = platform_device_register_simple("fritz5490-sff-clock", -1, NULL, 0);
	if (IS_ERR(pdev)) {
		ret = PTR_ERR(pdev);
		goto unmap;
	}
	clock = clk_get_sys("1f103000.cgu", "clkout1");
	if (IS_ERR(clock)) {
		ret = PTR_ERR(clock);
		goto unregister;
	}
	ret = clk_set_rate(clock, 12000000);
	if (ret)
		goto put_clock;
	ret = clk_enable(clock);
	if (ret)
		goto put_clock;
	pins = pinctrl_get_select_default(&pdev->dev);
	if (IS_ERR(pins)) {
		ret = PTR_ERR(pins);
		goto disable;
	}
	return 0;
disable:
	clk_disable(clock);
put_clock:
	clk_put(clock);
unregister:
	platform_device_unregister(pdev);
unmap:
	pinctrl_unregister_mappings(maps);
	return ret;
}
static void __exit sff_clock_exit(void)
{
	pinctrl_put(pins);
	clk_disable(clock);
	clk_put(clock);
	platform_device_unregister(pdev);
	pinctrl_unregister_mappings(maps);
}
module_init(sff_clock_init);
module_exit(sff_clock_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("FRITZ!Box 5490 FPGA clock");

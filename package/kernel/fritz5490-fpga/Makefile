include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=fritz5490-fpga
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define KernelPackage/fpga-mgr
  SUBMENU:=Other modules
  TITLE:=FPGA manager core
  DEPENDS:=@TARGET_lantiq_xrx200
  KCONFIG:=CONFIG_FPGA
  FILES:=$(LINUX_DIR)/drivers/fpga/fpga-mgr.ko
  AUTOLOAD:=$(call AutoProbe,fpga-mgr)
endef

define KernelPackage/fritz5490-fpga
  SUBMENU:=Other modules
  TITLE:=FRITZ!Box 5490 FPGA loader
  DEPENDS:=@TARGET_lantiq_xrx200 +kmod-fpga-mgr +kmod-spi-gpio
  KCONFIG:=CONFIG_FPGA_MGR_XILINX_SPI CONFIG_FPGA_MGR_XILINX_CORE
  FILES:=$(LINUX_DIR)/drivers/fpga/xilinx-core.ko \
	$(LINUX_DIR)/drivers/fpga/xilinx-spi.ko
  AUTOLOAD:=$(call AutoProbe,xilinx-core xilinx-spi)
endef

define KernelPackage/fritz5490-fpga/description
 Xilinx slave serial FPGA manager for the FRITZ!Box 5490.
 The AVM bitstream must be supplied separately.
endef

define KernelPackage/fritz5490-fpga/install
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/fritz5490-fpga.init $(1)/etc/init.d/fritz5490-fpga
endef


define Build/Compile
endef

$(eval $(call KernelPackage,fpga-mgr))
$(eval $(call KernelPackage,fritz5490-fpga))

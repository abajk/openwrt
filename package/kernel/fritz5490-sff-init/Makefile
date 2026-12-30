# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=fritz5490-sff-init
PKG_VERSION:=0.1
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only GPL-2.0-or-later
PKG_BUILD_DIR:=$(KERNEL_BUILD_DIR)/$(PKG_NAME)-$(PKG_VERSION)
include $(INCLUDE_DIR)/package.mk

define KernelPackage/fritz5490-sff-control
  SUBMENU:=Other modules
  TITLE:=FRITZ!Box 5490 DECT control and FPGA clock
  DEPENDS:=@TARGET_lantiq_xrx200
  FILES:=$(PKG_BUILD_DIR)/kernel/opendectcell.ko $(PKG_BUILD_DIR)/kernel/fritz5490_sff_clock.ko
endef

define Package/fritz5490-sff-init
  SECTION:=utils
  CATEGORY:=Utilities
  TITLE:=Initialize FRITZ!Box 5490 SFF transport
  DEPENDS:=@TARGET_lantiq_xrx200 +fritz5490-sff-firmware +kmod-fritz5490-sff-control +kmod-lantiq-usif-uart +kmod-lantiq-tdm-pcm +kmod-fritz5490-fpga
endef

define Build/Prepare
	$(INSTALL_DIR) $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)/kernel" modules
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -o $(PKG_BUILD_DIR)/dect-fwload $(PKG_BUILD_DIR)/fwload/*.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -o $(PKG_BUILD_DIR)/fritz5490-pcm-start $(PKG_BUILD_DIR)/pcm-start.c
endef

define Package/fritz5490-sff-init/install
	$(INSTALL_DIR) $(1)/usr/sbin $(1)/etc/init.d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/dect-fwload $(1)/usr/sbin/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/fritz5490-pcm-start $(1)/usr/sbin/
	$(INSTALL_BIN) ./files/fritz5490-sff.init $(1)/etc/init.d/fritz5490-sff
endef

$(eval $(call KernelPackage,fritz5490-sff-control))
$(eval $(call BuildPackage,fritz5490-sff-init))

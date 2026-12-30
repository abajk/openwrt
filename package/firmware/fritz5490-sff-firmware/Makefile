# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=fritz5490-sff-firmware
PKG_VERSION:=7.31
PKG_RELEASE:=1
PKG_LICENSE:=LicenseRef-AVM-proprietary
PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)
PKG_FLAGS:=nonshared

include $(INCLUDE_DIR)/package.mk

define Package/fritz5490-sff-firmware
  SECTION:=firmware
  CATEGORY:=Firmware
  TITLE:=AVM FRITZ!Box 5490 DECT and FPGA firmware
  DEPENDS:=@TARGET_lantiq_xrx200
  PKGARCH:=all
endef

define Package/fritz5490-sff-firmware/description
  FRITZ!OS 7.31 DECT firmware and FPGA bitstream for the FRITZ!Box
  5490 and 5491 SFF transport. The firmware remains subject to AVM's terms.
endef

define Package/fritz5490-sff-firmware/conffiles
/lib/firmware/avm/dectfw_firstlevel_441.hex
/lib/firmware/avm/dectfw_secondlevel_441.hex
/lib/firmware/avm/fritz5490-fpga.bit
endef

define Build/Compile
endef

define Package/fritz5490-sff-firmware/install
	$(INSTALL_DIR) $(1)/lib/firmware/avm
	$(INSTALL_DATA) ./files/dectfw_firstlevel_441.hex $(1)/lib/firmware/avm/
	$(INSTALL_DATA) ./files/dectfw_secondlevel_441.hex $(1)/lib/firmware/avm/
	$(INSTALL_DATA) ./files/fritz5490-fpga.bit $(1)/lib/firmware/avm/
endef

$(eval $(call BuildPackage,fritz5490-sff-firmware))

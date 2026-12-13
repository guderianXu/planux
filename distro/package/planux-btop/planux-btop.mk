PLANUX_BTOP_VERSION = 1.4.8
PLANUX_BTOP_SITE = $(call github,aristocratos,btop,v$(PLANUX_BTOP_VERSION))
PLANUX_BTOP_LICENSE = Apache-2.0, MIT (bundled fmt and GPU code)
PLANUX_BTOP_LICENSE_FILES = LICENSE include/fmt/LICENSE.rst
PLANUX_BTOP_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_BTOP_CONF_OPTS = -DBTOP_GPU=ON -DBTOP_LTO=OFF -DBUILD_TESTING=OFF

# Run through the user's existing terminal.
define PLANUX_BTOP_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(PLANUX_BTOP_BUILDDIR)/btop $(TARGET_DIR)/usr/bin/btop
	$(INSTALL) -d $(TARGET_DIR)/usr/share/btop/themes
	$(INSTALL) -m 0644 $(@D)/themes/*.theme $(TARGET_DIR)/usr/share/btop/themes/
endef

$(eval $(cmake-package))

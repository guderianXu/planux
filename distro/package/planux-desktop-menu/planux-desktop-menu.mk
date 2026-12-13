################################################################################
# Planux desktop controls
################################################################################

PLANUX_DESKTOP_MENU_VERSION = 1
PLANUX_DESKTOP_MENU_SITE = $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-menu
PLANUX_DESKTOP_MENU_SITE_METHOD = local
PLANUX_DESKTOP_MENU_LICENSE = MIT

define PLANUX_DESKTOP_MENU_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -I$(BR2_EXTERNAL_PLANUX_PATH)/src \
		$(@D)/desktop-control.c $(@D)/power-profile.c -o $(@D)/planux-desktopctl
endef

define PLANUX_DESKTOP_MENU_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/planux-desktopctl $(TARGET_DIR)/usr/bin/planux-desktopctl
	ln -sf ../bin/planux-desktopctl $(TARGET_DIR)/usr/sbin/planux-desktopd
endef

$(eval $(generic-package))

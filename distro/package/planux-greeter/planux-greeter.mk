################################################################################
# Planux graphical login
################################################################################

PLANUX_GREETER_VERSION = 0.2
PLANUX_GREETER_SITE = $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-greeter
PLANUX_GREETER_SITE_METHOD = local
PLANUX_GREETER_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_GREETER_CMAKE_BACKEND = ninja
PLANUX_GREETER_DEPENDENCIES = qt6base qt6declarative qt6wayland qt6svg linux-pam seatd planux-desktop-preview util-linux planux-refind
PLANUX_GREETER_CONF_OPTS = -DQT_HOST_PATH=$(HOST_DIR) \
	-DPLAOS_GREETER_DIR=$(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/plaos/linux-desktop/greeter-compositor

define PLANUX_GREETER_TYPOGRAPHY
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/src/desktop-account.h $(@D)/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/src/sleep-peer.h $(@D)/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/window-style/planux_typography.h $(@D)/
	$(PLANUX_WINDOW_STYLE) cpp > $(@D)/planuxwindowstyle.h
endef
PLANUX_GREETER_POST_RSYNC_HOOKS += PLANUX_GREETER_TYPOGRAPHY

define PLANUX_GREETER_BOOT_MARK
	python3 $(@D)/boot-mark.py \
		$(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/assets/moonveil/Moonveil-Intro.svg \
		$(@D)/boot-mark.svg
endef
PLANUX_GREETER_POST_RSYNC_HOOKS += PLANUX_GREETER_BOOT_MARK

define PLANUX_GREETER_USERS
	plaos-display -1 plaos-display -1 * - /bin/false - Plaos login compositor
	planux-greeter -1 planux-greeter -1 * - /bin/false - Planux graphical login user
endef

$(eval $(cmake-package))

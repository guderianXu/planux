################################################################################
#
# planux-plaagent-desktop
#
################################################################################

PLANUX_PLAAGENT_DESKTOP_VERSION = 0.1
PLANUX_PLAAGENT_DESKTOP_SITE = $(or $(PLANUX_PLAAGENT_SOURCE_DIR),$(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/plaagent)
PLANUX_PLAAGENT_DESKTOP_SITE_METHOD = local
PLANUX_PLAAGENT_DESKTOP_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_PLAAGENT_DESKTOP_CMAKE_BACKEND = ninja
PLANUX_PLAAGENT_DESKTOP_DEPENDENCIES = libsecret planux-vterm libglib2 planux-plaagent-core planux-portal python3 qt6base qt6declarative qt6wayland qt6svg webp planux-webengine bubblewrap
PLANUX_PLAAGENT_DESKTOP_CONF_OPTS = -DQT_HOST_PATH=$(HOST_DIR) \
	-DPLAAGENT_PLANUX=ON -DPLAAGENT_SYSTEM_CORE=ON \
	-DPLANUX_QT_COMMON_DIR=$(BR2_EXTERNAL_PLANUX_PATH)/qt-common \
	-DPLAAGENT_EMOJI_FONT=$(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/plafox/browser/fonts/TwemojiMozilla.ttf \
	-DPLAOS_DIR=$(PLANUX_DESKTOP_SOURCE_DIR)/linux-desktop

# Local sources are rsynced from the pinned PlaAgent checkout, without a patch phase.
define PLANUX_PLAAGENT_DESKTOP_APP_MENU
	$(PLANUX_WINDOW_STYLE) qml > $(@D)/WindowStyle.qml
	grep -q 'property var systemMenus:' "$(@D)/qml/app/Main.qml"
	grep -q 'Planux::attachAppMenu' "$(@D)/src/main.cpp"
endef
PLANUX_PLAAGENT_DESKTOP_POST_RSYNC_HOOKS += PLANUX_PLAAGENT_DESKTOP_APP_MENU

ifeq ($(BR2_PACKAGE_PLANUX_KEYCHAIN_PLAAGENT),y)
PLANUX_PLAAGENT_DESKTOP_CONF_OPTS += -DPLAAGENT_NATIVE_KEYCHAIN=ON
endif

$(eval $(cmake-package))

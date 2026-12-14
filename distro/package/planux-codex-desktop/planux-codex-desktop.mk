################################################################################
#
# planux-codex-desktop
#
################################################################################

PLANUX_CODEX_DESKTOP_VERSION = 0.1
PLANUX_CODEX_DESKTOP_SITE = $(or $(PLANUX_PLAAGENT_SOURCE_DIR),$(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/plaagent)
PLANUX_CODEX_DESKTOP_SITE_METHOD = local
PLANUX_CODEX_DESKTOP_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_CODEX_DESKTOP_CMAKE_BACKEND = ninja
PLANUX_CODEX_DESKTOP_DEPENDENCIES = planux-vterm libglib2 planux-codex planux-portal python3 qt6base qt6declarative qt6wayland qt6svg webp
PLANUX_CODEX_DESKTOP_CONF_OPTS = -DQT_HOST_PATH=$(HOST_DIR) \
	-DPLAAGENT_PLANUX=ON \
	-DPLANUX_QT_COMMON_DIR=$(BR2_EXTERNAL_PLANUX_PATH)/qt-common \
	-DPLAOS_DIR=$(PLANUX_DESKTOP_SOURCE_DIR)/linux-desktop

$(eval $(cmake-package))

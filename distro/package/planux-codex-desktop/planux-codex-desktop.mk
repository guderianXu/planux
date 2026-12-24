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
PLANUX_CODEX_DESKTOP_DEPENDENCIES = planux-vterm libglib2 planux-codex planux-portal python3 qt6base qt6declarative qt6wayland qt6svg webp webkitgtk bubblewrap
PLANUX_CODEX_DESKTOP_CONF_OPTS = -DQT_HOST_PATH=$(HOST_DIR) \
	-DPLAAGENT_PLANUX=ON -DPLAAGENT_SYSTEM_CORE=ON \
	-DPLANUX_QT_COMMON_DIR=$(BR2_EXTERNAL_PLANUX_PATH)/qt-common \
	-DPLAOS_DIR=$(PLANUX_DESKTOP_SOURCE_DIR)/linux-desktop

# Local sources are rsynced from the pinned PlaAgent checkout, without a patch phase.
define PLANUX_CODEX_DESKTOP_APP_MENU
	$(SED) 's/MacOSLinux/Plaos/g;s/MACOS_/PLAOS_/g' \
		$(@D)/placode/native/src/applications/external_launch_environment.h
	$(PLANUX_WINDOW_STYLE) qml > $(@D)/WindowStyle.qml
	grep -q 'property var systemMenus:' "$(@D)/qml/app/Main.qml"
	grep -q 'Planux::attachAppMenu' "$(@D)/src/main.cpp"
endef
PLANUX_CODEX_DESKTOP_POST_RSYNC_HOOKS += PLANUX_CODEX_DESKTOP_APP_MENU

# Only the Planux build uses the system Plafox workspace.
define PLANUX_CODEX_DESKTOP_PLAFOX
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex-desktop/plafox.patch
endef
PLANUX_CODEX_DESKTOP_POST_RSYNC_HOOKS += PLANUX_CODEX_DESKTOP_PLAFOX

define PLANUX_CODEX_DESKTOP_ACCOUNT_RETRY
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex-desktop/account-retry.patch
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex-desktop/background-poll.patch
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex-desktop/image-steer.patch
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex-desktop/model-progress.patch
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex-desktop/prompt-tools.patch
endef
PLANUX_CODEX_DESKTOP_POST_RSYNC_HOOKS += PLANUX_CODEX_DESKTOP_ACCOUNT_RETRY

$(eval $(cmake-package))

PLANUX_PLADESK_SOURCE_REF ?= $(shell git -C "$(BR2_EXTERNAL_PLANUX_PATH)/.." rev-parse --verify :3rdparty/pladesk 2>/dev/null)
PLANUX_PLADESK_SOURCE_DIR ?= $(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/pladesk
PLANUX_PLADESK_VERSION := $(or $(PLANUX_PLADESK_SOURCE_REF),local)
PLANUX_PLADESK_SITE = $(PLANUX_PLADESK_SOURCE_DIR)
PLANUX_PLADESK_SITE_METHOD = local
PLANUX_PLADESK_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_PLADESK_CMAKE_BACKEND = ninja
PLANUX_PLADESK_DEPENDENCIES = planux-desktop-preview planux-freerdp3 planux-qtkeychain \
	qt6base qt6declarative qt6svg qt6wayland host-wayland wayland wayland-protocols \
	host-pkgconf openssl ffmpeg libxcb alsa-lib
PLANUX_PLADESK_CONF_OPTS = -DQT_HOST_PATH=$(HOST_DIR) \
	-DPLANUX_QT_COMMON_DIR=$(BR2_EXTERNAL_PLANUX_PATH)/qt-common \
	-DREMOTE_BUILD_TESTS=OFF -DREMOTE_ENABLE_AGENT_TRANSPORT=OFF \
	-DREMOTE_WAYLAND_SCANNER=$(HOST_DIR)/bin/wayland-scanner \
	-DREMOTE_WAYLAND_PROTOCOLS_DIR=$(STAGING_DIR)/usr/share/wayland-protocols

# Keep the upstream RDP session and display components without starting
# account enrollment, incoming Agent sessions or the standalone updater.
define PLANUX_PLADESK_ADAPT_SOURCE
	$(APPLY_PATCHES) $(@D) $(PLANUX_PLADESK_PKGDIR) planux.patch
	$(INSTALL) -m 0644 $(PLANUX_PLADESK_PKGDIR)/main.cpp $(@D)/src/planux-main.cpp
endef
PLANUX_PLADESK_POST_RSYNC_HOOKS += PLANUX_PLADESK_ADAPT_SOURCE

define PLANUX_PLADESK_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(PLANUX_PLADESK_BUILDDIR)/pladesk $(TARGET_DIR)/usr/libexec/pladesk
	$(INSTALL) -D -m 0755 $(PLANUX_PLADESK_PKGDIR)/pladesk $(TARGET_DIR)/usr/bin/pladesk
	$(INSTALL) -D -m 0644 $(PLANUX_PLADESK_PKGDIR)/io.remote.rdp.desktop $(TARGET_DIR)/usr/share/applications/io.remote.rdp.desktop
	$(INSTALL) -D -m 0644 $(@D)/assets/icons/io.remote.rdp.svg $(TARGET_DIR)/usr/share/icons/hicolor/scalable/apps/io.remote.rdp.svg
endef

$(eval $(cmake-package))

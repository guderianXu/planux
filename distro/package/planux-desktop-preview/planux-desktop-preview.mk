################################################################################
#
# planux-desktop-preview
#
################################################################################

PLANUX_DESKTOP_PREVIEW_VERSION = b1396634687e7aa69787d009e118af5c4059377a
PLANUX_DESKTOP_PREVIEW_SITE = $(PLANUX_DESKTOP_SOURCE_DIR)
PLANUX_DESKTOP_PREVIEW_SITE_METHOD = local
PLANUX_DESKTOP_PREVIEW_SUBDIR = linux-desktop
PLANUX_DESKTOP_PREVIEW_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_DESKTOP_PREVIEW_CMAKE_BACKEND = ninja
PLANUX_DESKTOP_PREVIEW_DEPENDENCIES = qt6base qt6declarative qt6svg qt6wayland \
	libglib2 xlib_libX11 xlib_libXext vulkan-headers vulkan-loader planux-vterm \
	planux-cjk-font linux-pam wayland-protocols
PLANUX_DESKTOP_PREVIEW_CONF_OPTS = \
	-DBUILD_TESTING=OFF \
	-DMACOS_DESKTOP_ENABLE_WAYLAND=OFF \
	-DMACOS_DESKTOP_ENABLE_QT_COMPOSITOR=OFF \
	-DMACOS_DESKTOP_ENABLE_QT_COMPOSITOR_CLIENT=OFF \
	-DMACOS_DESKTOP_ENABLE_NATIVE_COMPONENTS=OFF \
	-DQT_HOST_PATH=$(HOST_DIR) \
	-DPLANUX_WAYLAND_PROTOCOLS_DIR=$(STAGING_DIR)/usr/share/wayland-protocols \
	-DVTERM_ROOT=$(STAGING_DIR)/usr

define PLANUX_DESKTOP_PREVIEW_PATCH_SOURCE
	$(APPLY_PATCHES) $(@D) $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview \
		0001-use-libc-statx-header.patch 0002-preview-wallpaper-background.patch \
		0003-install-lock-preview.patch 0004-display-lock-username.patch \
		0005-qt-wayland-session-lock.patch
	$(INSTALL) -m 0644 $(addprefix $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/,\
		session-lock.cpp session-lock.cmake session-lock.json) $(@D)/linux-desktop/lock-preview/
endef
PLANUX_DESKTOP_PREVIEW_POST_RSYNC_HOOKS += PLANUX_DESKTOP_PREVIEW_PATCH_SOURCE

define PLANUX_DESKTOP_PREVIEW_INSTALL_LOCK_LAUNCHER
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/lock-preview \
		$(TARGET_DIR)/usr/bin/lock-preview
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/lock-session \
		$(TARGET_DIR)/usr/bin/lock-session
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/planux-lock.pam \
		$(TARGET_DIR)/etc/pam.d/planux-lock
endef
PLANUX_DESKTOP_PREVIEW_POST_INSTALL_TARGET_HOOKS += PLANUX_DESKTOP_PREVIEW_INSTALL_LOCK_LAUNCHER

define PLANUX_DESKTOP_PREVIEW_PERMISSIONS
	/usr/sbin/unix_chkpwd f 4755 0 0 - - - - -
endef

$(eval $(cmake-package))

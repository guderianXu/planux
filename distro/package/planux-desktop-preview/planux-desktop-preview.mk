################################################################################
#
# planux-desktop-preview
#
################################################################################

PLANUX_DESKTOP_PREVIEW_VERSION = bf64970b00e1919790deafa38da29d62873bbb22
PLANUX_DESKTOP_PREVIEW_SITE = $(PLANUX_DESKTOP_SOURCE_DIR)
PLANUX_DESKTOP_PREVIEW_SITE_METHOD = local
PLANUX_DESKTOP_PREVIEW_SUBDIR = linux-desktop
PLANUX_DESKTOP_PREVIEW_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_DESKTOP_PREVIEW_CMAKE_BACKEND = ninja
PLANUX_DESKTOP_PREVIEW_DEPENDENCIES = qt6base qt6declarative qt6svg qt6wayland \
	libglib2 xlib_libX11 xlib_libXext vulkan-headers vulkan-loader planux-vterm \
	planux-cjk-font
PLANUX_DESKTOP_PREVIEW_CONF_OPTS = \
	-DBUILD_TESTING=OFF \
	-DMACOS_DESKTOP_ENABLE_WAYLAND=OFF \
	-DMACOS_DESKTOP_ENABLE_QT_COMPOSITOR=OFF \
	-DMACOS_DESKTOP_ENABLE_QT_COMPOSITOR_CLIENT=OFF \
	-DMACOS_DESKTOP_ENABLE_NATIVE_COMPONENTS=OFF \
	-DQT_HOST_PATH=$(HOST_DIR) \
	-DVTERM_ROOT=$(STAGING_DIR)/usr

define PLANUX_DESKTOP_PREVIEW_PATCH_SOURCE
	$(APPLY_PATCHES) $(@D) $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview \
		0001-use-libc-statx-header.patch 0002-preview-wallpaper-background.patch
endef
PLANUX_DESKTOP_PREVIEW_POST_RSYNC_HOOKS += PLANUX_DESKTOP_PREVIEW_PATCH_SOURCE

$(eval $(cmake-package))

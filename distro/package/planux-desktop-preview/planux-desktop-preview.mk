################################################################################
#
# planux-desktop-preview
#
################################################################################

PLANUX_DESKTOP_SOURCE_REF ?= $(shell git -C "$(BR2_EXTERNAL_PLANUX_PATH)/.." rev-parse --verify :3rdparty/plaos 2>/dev/null)
PLANUX_DESKTOP_SOURCE_DIR ?= $(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/plaos
PLANUX_DESKTOP_PREVIEW_VERSION := $(or $(PLANUX_DESKTOP_SOURCE_REF),local)
PLANUX_DESKTOP_PREVIEW_SITE = $(PLANUX_DESKTOP_SOURCE_DIR)
PLANUX_DESKTOP_PREVIEW_SITE_METHOD = local
PLANUX_DESKTOP_PREVIEW_SUBDIR = linux-desktop
PLANUX_DESKTOP_PREVIEW_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_DESKTOP_PREVIEW_CMAKE_BACKEND = ninja
PLANUX_DESKTOP_PREVIEW_DEPENDENCIES = cups libegl libgles sqlite qt6base qt6declarative qt6svg qt6wayland \
	libglib2 xlib_libX11 xlib_libXext vulkan-headers vulkan-loader planux-vterm \
	planux-cjk-font planux-inter fontconfig linux-pam wayland-protocols gsettings-desktop-schemas \
	planux-librime planux-rime-data \
	host-wayland qt6shadertools wayland libdrm libgbm libinput libxkbcommon \
	udev seatd lcms2 libxcb xcb-util-wm libarchive ntfs-3g zlib python3 planux-portal \
	libpng libexif webp poppler tesseract-ocr planux-placv pulseaudio
ifeq ($(BR2_PACKAGE_PLANUX_OCR),y)
PLANUX_DESKTOP_PREVIEW_DEPENDENCIES += planux-ocr
endif
ifeq ($(BR2_PACKAGE_FFMPEG),y)
PLANUX_DESKTOP_PREVIEW_DEPENDENCIES += ffmpeg
endif
PLANUX_DESKTOP_PREVIEW_CONF_OPTS = \
	-DPLANUX_NTFS_TOOLS=ON \
	-DBUILD_TESTING=OFF \
	-DPLAOS_DESKTOP_ENABLE_WAYLAND=OFF \
	-DPLAOS_DESKTOP_ENABLE_QT_COMPOSITOR=ON \
	-DPLAOS_DESKTOP_ENABLE_QT_COMPOSITOR_CLIENT=ON \
	-DPLAOS_DESKTOP_ENABLE_NATIVE_COMPONENTS=ON \
	-DWAYLAND_PROTOCOLS_DIR=$(STAGING_DIR)/usr/share/wayland-protocols \
	-DQT_HOST_PATH=$(HOST_DIR) \
	-DPLANUX_WAYLAND_PROTOCOLS_DIR=$(STAGING_DIR)/usr/share/wayland-protocols \
	-DVTERM_ROOT=$(STAGING_DIR)/usr

define PLANUX_DESKTOP_PREVIEW_PATCH_SOURCE
	python3 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/prepare-plaos.py $(@D)/linux-desktop
	$(APPLY_PATCHES) $(@D) $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview \
		0002-preview-wallpaper-background.patch \
		0003-install-lock-preview.patch 0004-display-lock-username.patch \
		0005-qt-wayland-session-lock.patch 0006-planux-desktop-menu.patch \
		0007-enable-planux-session-popups.patch 0008-anchor-top-menus-to-desktop.patch \
		0009-dock-minimized-items.patch 0010-dock-and-window-menu.patch 0011-shared-window-style.patch \
		0020-desktop-files.patch 0021-dock-idle-refresh.patch \
		0022-shell-ready.patch 0023-idle-surface-resources.patch \
		0030-native-seatd.patch 0031-native-lock.patch 0032-vulkan-client-submissions.patch \
		0033-display-group.patch 0034-vulkan-idle-scheduling.patch 0035-live-displays.patch \
		0036-vulkan-fence-wakeup.patch 0037-vulkan-damage.patch \
		0040-desktop-typography.patch 0050-desktop-apps.patch 0051-moonveil-menu-icon.patch \
		0060-native-input-source.patch 0070-shortcut-guide.patch \
		0071-activity-monitor-copy.patch 0072-wsl-window.patch 0073-wsl-opengl.patch \
		0074-wsl-network.patch 0075-apple-wallpaper-posters.patch \
		0076-wallpaper-4k-nvdec.patch 0077-wsl-wallpaper-layer.patch \
		0078-lock-menu.patch 0079-lock-screen.patch 0080-native-outputs.patch \
		0081-output-pacing.patch 0082-native-recovery.patch 0083-per-output-rendering.patch \
		0084-vulkan-occlusion.patch 0085-output-workers.patch 0086-direct-scanout.patch \
		0087-output-scenes.patch 0088-multi-direct-scanout.patch 0089-video-overlay.patch \
		0091-output-bindings.patch 0092-yuv-overlay.patch 0093-computer.patch \
		0094-video-modifiers.patch 0095-cleaner.patch 0096-dock-minimize.patch \
		0097-wsl-vulkan.patch 0098-wsl-vulkan-frame.patch 0099-dock-recents.patch \
		0100-wsl-clipboard.patch 0101-dock-exit.patch 0103-dock-dismiss.patch \
		0104-printing.patch 0105-placode-menu.patch 0106-client-title-frame.patch \
		0107-unified-windows.patch 0108-shared-motion.patch 0109-application-lifecycle.patch 0110-plaagent.patch \
		0111-screenshot-tools.patch 0112-screenshot-interface.patch 0113-finder-screenshots.patch \
		0114-mapped-launch-windows.patch 0115-tidal-wallpapers.patch 0116-dock-artwork.patch \
		0117-finder-scroll.patch 0118-launcher-overlay.patch 0119-native-network.patch \
		0120-launcher-input.patch 0121-storage.patch 0122-input-sources.patch 0123-launcher-controls.patch \
		0124-wifi-terminal.patch 0125-native-brightness.patch 0126-system-menu.patch \
		0127-system-action-dialog.patch 0128-monitor-idle.patch 0129-idle-updates.patch \
		0130-idle-sampling.patch 0131-core-trace.patch 0132-idle-refresh.patch 0133-frame-resize.patch 0134-live-battery.patch \
		0135-finder-file-transfer.patch 0136-computer-relative-pointer.patch 0137-resize-front.patch \
		0138-audio-mixer.patch 0139-finder-folder-name.patch 0140-xdg-client-geometry.patch 0141-wifi-hidden-details.patch
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/audio/audio_mixer.* $(@D)/linux-desktop/src/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/audio/AudioMixerPane.qml $(@D)/linux-desktop/qml/PlaosDesktop/
	$(INSTALL) -d $(@D)/linux-desktop/planux-storage
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/storage/* $(@D)/linux-desktop/planux-storage/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/placode_menu.h $(@D)/linux-desktop/src/
	$(INSTALL) -m 0644 $(PLANUX_PRINT_DIR)/printing.h $(@D)/linux-desktop/src/
	$(INSTALL) -m 0644 $(PLANUX_PRINT_DIR)/PrinterSettingsPane.qml $(@D)/linux-desktop/qml/PlaosDesktop/
	$(INSTALL) -d $(@D)/linux-desktop/qt-common
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/qt-common/* $(@D)/linux-desktop/qt-common/
	$(INSTALL) -d $(@D)/linux-desktop/qt-render
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/qt-render/* $(@D)/linux-desktop/qt-render/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/tools/plaos-wsl-*-probe.c $(@D)/linux-desktop/qt-render/
	$(INSTALL) -d $(@D)/linux-desktop/authorization
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/authorization/* $(@D)/linux-desktop/authorization/
	$(INSTALL) -d $(@D)/linux-desktop/cleaner
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/cleaner/* $(@D)/linux-desktop/cleaner/
	$(INSTALL) -d $(@D)/linux-desktop/computer
	$(INSTALL) -m 0644 $(addprefix $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/computer/,\
		CMakeLists.txt main.cpp workspace.cpp workspace.h guest_gpu.cpp guest_gpu.h Preview.qml Notes.qml plafox-prefs.js browser-host planux.browser.json computer.py plaagent-computer) \
		$(@D)/linux-desktop/computer/
	$(INSTALL) -m 0644 $(addprefix $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/,\
		output_schedule.h output_view.h output_device.h output_queue.h output_workers.h output_scene.h output_bindings.h) \
		$(@D)/linux-desktop/compositor/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/native_outputs.* \
		$(@D)/linux-desktop/compositor/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/display_settings.* \
		$(@D)/linux-desktop/src/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/DisplayArrangement.qml \
		$(@D)/linux-desktop/qml/PlaosDesktop/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/lock-pam.h \
		$(@D)/linux-desktop/
	$(INSTALL) -m 0644 $(addprefix $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/,\
		native_lock.h native_lock.cpp lock_output.cpp lock_visual.h lock-native.c display_group.cpp display_layout.h display_monitor.cpp idle_refresh.h) \
		$(@D)/linux-desktop/native-session/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/apps/*.qml \
		$(@D)/linux-desktop/qml/PlaosDesktop/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/apps/*.svg \
		$(@D)/linux-desktop/data/assets/
	$(INSTALL) -m 0644 $(addprefix $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/apps/,\
		planux_apps.cpp planux_apps.h file_job.cpp file_tasks.h image_session.cpp image_session.h \
		image_decode.cpp image_decode.h gis_raster.cpp gis_raster.h) $(@D)/linux-desktop/src/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/window-style/planux_typography.h \
		$(@D)/linux-desktop/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/seat_session.cpp \
		$(@D)/linux-desktop/native-session/
	$(INSTALL) -m 0644 $(addprefix $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/,\
		desktop_workspace.cpp desktop_workspace.h) $(@D)/linux-desktop/src/finder/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/DesktopWorkspace.qml \
		$(@D)/linux-desktop/qml/PlaosDesktop/
	$(PLANUX_WINDOW_STYLE) qml > $(@D)/linux-desktop/qml/shared/WindowStyle.qml
	$(PLANUX_WINDOW_STYLE) cpp > $(@D)/linux-desktop/planuxwindowstyle.h
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/DockMenuSymbol.qml \
		$(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/moonveil.svg \
		$(@D)/linux-desktop/qml/PlaosDesktop/
	$(INSTALL) -m 0644 $(addprefix $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/,\
		session-lock.cpp session-lock.cmake session-lock.json) $(@D)/linux-desktop/lock-preview/
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/assets/moonveil/Moonveil-Loop.png \
		$(@D)/linux-desktop/lock-preview/
endef
PLANUX_DESKTOP_PREVIEW_POST_RSYNC_HOOKS += PLANUX_DESKTOP_PREVIEW_PATCH_SOURCE

# Share the skill between PlaAgent sessions without changing users' MCP settings.
define PLANUX_DESKTOP_PREVIEW_INSTALL_COMPUTER_SKILL
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/computer/skills/plaos-computer-use/SKILL.md \
		$(TARGET_DIR)/etc/plaagent/skills/plaos-computer-use/SKILL.md
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/computer/skills/plaos-computer-use/agents/openai.yaml \
		$(TARGET_DIR)/etc/plaagent/skills/plaos-computer-use/agents/openai.yaml
endef
PLANUX_DESKTOP_PREVIEW_POST_INSTALL_TARGET_HOOKS += PLANUX_DESKTOP_PREVIEW_INSTALL_COMPUTER_SKILL

define PLANUX_DESKTOP_PREVIEW_INSTALL_LOCK_LAUNCHER
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/migrate-plaos \
		$(TARGET_DIR)/usr/libexec/planux-migrate-plaos
	$(INSTALL) -d $(TARGET_DIR)/usr/share/planux/wallpapers
	$(INSTALL) -m 0644 $(addprefix $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/assets/wallpapers/,\
		tide-dawn.png tide-moon.png) $(TARGET_DIR)/usr/share/planux/wallpapers/
	$(INSTALL) -D -m 0644 $(@D)/linux-desktop/share/xdg-desktop-portal/portals/plaos-filechooser.portal \
		$(TARGET_DIR)/usr/share/xdg-desktop-portal/portals/plaos-filechooser.portal
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-portal/plaos-portals.conf \
		$(TARGET_DIR)/usr/share/xdg-desktop-portal/plaos-portals.conf
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/56-planux-ui.conf \
		$(TARGET_DIR)/etc/fonts/conf.d/56-planux-ui.conf
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/planux-run-plaos \
		$(TARGET_DIR)/usr/libexec/planux-run-plaos
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/audio/planux-audio \
		$(TARGET_DIR)/usr/libexec/planux-audio
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/planux-plaos-shell \
		$(TARGET_DIR)/usr/libexec/planux-plaos-shell
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/lock-preview \
		$(TARGET_DIR)/usr/bin/lock-preview
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/lock-session \
		$(TARGET_DIR)/usr/bin/lock-session
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/planux-lock.pam \
		$(TARGET_DIR)/etc/pam.d/planux-lock
endef
PLANUX_DESKTOP_PREVIEW_POST_INSTALL_TARGET_HOOKS += PLANUX_DESKTOP_PREVIEW_INSTALL_LOCK_LAUNCHER

# Reuse Plaos's GTK theme entry points with antialiased controls.
define PLANUX_DESKTOP_PREVIEW_INSTALL_GTK_THEME
	$(INSTALL) -d $(TARGET_DIR)/usr/share/themes/Planux/gtk-3.0/traffic-lights
	$(INSTALL) -m 0644 $(addprefix $(@D)/linux-desktop/tools/firefox/desktop-assets/gtk-3.0/,gtk.css gtk-dark.css settings.ini) \
		$(TARGET_DIR)/usr/share/themes/Planux/gtk-3.0/
	printf '\ngtk-font-name=Inter 10.5\n' >> $(TARGET_DIR)/usr/share/themes/Planux/gtk-3.0/settings.ini
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/traffic-lights.css \
		$(TARGET_DIR)/usr/share/themes/Planux/gtk-3.0/
	$(PLANUX_WINDOW_STYLE) gtk >> $(TARGET_DIR)/usr/share/themes/Planux/gtk-3.0/gtk.css
	$(PLANUX_WINDOW_STYLE) gtk-dark >> $(TARGET_DIR)/usr/share/themes/Planux/gtk-3.0/gtk-dark.css
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/traffic-lights/*.png \
		$(TARGET_DIR)/usr/share/themes/Planux/gtk-3.0/traffic-lights/
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/90-planux-desktop.gschema.override \
		$(STAGING_DIR)/usr/share/glib-2.0/schemas/90-planux-desktop.gschema.override
endef
PLANUX_DESKTOP_PREVIEW_POST_INSTALL_TARGET_HOOKS += PLANUX_DESKTOP_PREVIEW_INSTALL_GTK_THEME

define PLANUX_DESKTOP_PREVIEW_PERMISSIONS
	/usr/sbin/unix_chkpwd f 4755 0 0 - - - - -
endef

PLANUX_PRINT_DIR = $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/printing
define PLANUX_DESKTOP_PREVIEW_INSTALL_PRINTING
	$(INSTALL) -D -m 0755 $(PLANUX_PRINT_DIR)/planux-print $(TARGET_DIR)/usr/libexec/planux-print
	for action in start add remove default discover; do \
		$(INSTALL) -D -m 0755 $(PLANUX_PRINT_DIR)/planux-print $(TARGET_DIR)/usr/libexec/planux-actions/printer-$$action || exit 1; \
		$(INSTALL) -D -m 0644 $(PLANUX_PRINT_DIR)/printer-$$action.txt $(TARGET_DIR)/usr/share/planux/actions/printer-$$action.txt || exit 1; \
	done
	if test -f $(TARGET_DIR)/usr/share/applications/cups.desktop; then \
		$(SED) '/^NoDisplay=/d; /^\[Desktop Entry\]/a NoDisplay=true' $(TARGET_DIR)/usr/share/applications/cups.desktop; \
	fi
endef
PLANUX_DESKTOP_PREVIEW_POST_INSTALL_TARGET_HOOKS += PLANUX_DESKTOP_PREVIEW_INSTALL_PRINTING

$(eval $(cmake-package))

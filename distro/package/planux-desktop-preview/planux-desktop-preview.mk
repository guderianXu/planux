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
	libpng libexif libheif webp poppler tesseract-ocr planux-placv pulseaudio
ifeq ($(BR2_PACKAGE_PLANUX_OCR),y)
PLANUX_DESKTOP_PREVIEW_DEPENDENCIES += planux-ocr
endif
ifeq ($(BR2_PACKAGE_FFMPEG),y)
PLANUX_DESKTOP_PREVIEW_DEPENDENCIES += ffmpeg
endif
PLANUX_DESKTOP_PREVIEW_CONF_OPTS = \
	-DPLANUX_DISTRO_DIR="$(BR2_EXTERNAL_PLANUX_PATH)" \
	-DPLAOS_BUILD_PLANUX_UTILITIES=ON \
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

# The user-supplied GGUF is kept out of Git. Verify the exact tested weights
# before copying them into the desktop installation, never on first boot.
PLANUX_TERMINAL_MODEL := $(file <$(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/ai-service/model.sha256)
PLANUX_TERMINAL_GGUF ?= $(BR2_EXTERNAL_PLANUX_PATH)/../.private/terminal-ai/$(word 2,$(PLANUX_TERMINAL_MODEL))
PLANUX_DESKTOP_PREVIEW_DEPENDENCIES += planux-llama planux-plaagent-core
define PLANUX_DESKTOP_PREVIEW_INSTALL_TERMINAL_AI
	printf '%s  %s\n' "$(word 1,$(PLANUX_TERMINAL_MODEL))" "$(PLANUX_TERMINAL_GGUF)" | sha256sum -c -
	$(INSTALL) -D -m 0644 "$(PLANUX_TERMINAL_GGUF)" "$(TARGET_DIR)/usr/share/planux/ai/$(word 2,$(PLANUX_TERMINAL_MODEL))"
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/ai-service/planux_ai.py $(TARGET_DIR)/usr/libexec/planux-ai/planux_ai.py
	ln -snf ../libexec/planux-ai/planux_ai.py $(TARGET_DIR)/usr/bin/planux-ai
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/terminal/ai $(TARGET_DIR)/usr/bin/ai
endef
PLANUX_DESKTOP_PREVIEW_POST_INSTALL_TARGET_HOOKS += PLANUX_DESKTOP_PREVIEW_INSTALL_TERMINAL_AI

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
	# Incremental installs can retain the retired toolkit profile.
	$(RM) $(TARGET_DIR)/usr/share/planux/runtime/defaults/webkitgtk.conf
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/audio/planux-audio \
		$(TARGET_DIR)/usr/libexec/planux-audio
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/planux-plaos-shell \
		$(TARGET_DIR)/usr/libexec/planux-plaos-shell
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

################################################################################
#
# planux-plafox
#
################################################################################

PLANUX_PLAFOX_VERSION = 153.8.0esr
PLANUX_PLAFOX_SITE = https://archive.mozilla.org/pub/firefox/releases/$(PLANUX_PLAFOX_VERSION)/linux-x86_64/xpi
PLANUX_PLAFOX_SOURCE = zh-CN.xpi
PLANUX_PLAFOX_DL_SUBDIR = planux-plafox/$(PLANUX_PLAFOX_VERSION)
PLANUX_PLAFOX_CHECKOUT = $(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/plafox
PLANUX_PLAFOX_LICENSE = MPL-2.0 (Plafox, based on Firefox ESR), various (bundled libraries)
PLANUX_PLAFOX_LICENSE_FILES = toolkit/content/license.html
PLANUX_PLAFOX_DEPENDENCIES = host-nasm host-pkgconf host-rust-bin \
	alsa-lib dbus ffmpeg fontconfig icu libdrm libffi libgtk3 \
	planux-dbusmenu shared-mime-info wayland wayland-protocols zlib

# These run on the Linux build host. Keep them out of the image.
PLANUX_PLAFOX_LLVM_DIR ?= /usr/lib/llvm-20
PLANUX_PLAFOX_PYTHON ?= /usr/bin/python3.12
PLANUX_PLAFOX_TOOLS_PATH ?= $(HOME)/.cargo/bin:$(HOME)/.local/bin:/usr/local/bin:/usr/bin:/bin
PLANUX_PLAFOX_PKGDIR := $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-plafox
PLANUX_PLAFOX_JOBS ?= $(PARALLEL_JOBS)

define PLANUX_PLAFOX_EXTRACT_CMDS
	$(if $(PLANUX_PLAFOX_SNAPSHOT),,bash "$(PLANUX_PLAFOX_PKGDIR)/snapshot.sh" "$(PLANUX_PLAFOX_CHECKOUT)" "$(@D)/source.tar")
	$(TAR) -xf "$(or $(PLANUX_PLAFOX_SNAPSHOT),$(@D)/source.tar)" -C "$(@D)"
	cp "$(or $(PLANUX_PLAFOX_SNAPSHOT),$(@D)/source.tar).tree" "$(@D)/.planux-tree"
	grep -Fxq "$(PLANUX_PLAFOX_VERSION)" "$(@D)/browser/config/version_display.txt" || \
		{ echo "Plafox checkout does not match Planux $(PLANUX_PLAFOX_VERSION)" >&2; exit 1; }
endef

define PLANUX_PLAFOX_WINDOW_STYLE
	$(PLANUX_WINDOW_STYLE) web >> $(@D)/browser/themes/linux/browser.css
endef
PLANUX_PLAFOX_POST_PATCH_HOOKS += PLANUX_PLAFOX_WINDOW_STYLE

PLANUX_PLAFOX_MACH_ENV = $(TARGET_MAKE_ENV) env -u GIT_DIR \
	PATH="$(HOST_DIR)/bin:$(PLANUX_PLAFOX_LLVM_DIR)/bin:$(PLANUX_PLAFOX_TOOLS_PATH)" \
	MOZCONFIG="$(PLANUX_PLAFOX_PKGDIR)/mozconfig" MOZ_OBJDIR="$(@D)/obj" \
	PLANUX_PLAFOX_LLVM_DIR="$(PLANUX_PLAFOX_LLVM_DIR)" \
	PLANUX_PLAFOX_GCC_RESOURCE_DIR="$(PLANUX_PLAFOX_GCC_RESOURCE_DIR)" \
	PLANUX_PLAFOX_CC="$(TARGET_CC)" PLANUX_PLAFOX_CXX="$(TARGET_CXX)" \
	PLANUX_PLAFOX_RUST_TARGET="$(RUSTC_TARGET_NAME)" \
	PKG_CONFIG="$(PKG_CONFIG_HOST_BINARY)" \
	RUSTC="$(HOST_DIR)/bin/rustc" CARGO="$(HOST_DIR)/bin/cargo" \
	MOZ_NOSPAM=1 MACH_BUILD_PYTHON_NATIVE_PACKAGE_SOURCE=none

define PLANUX_PLAFOX_BUILD_CMDS
	cd $(@D) && $(PLANUX_PLAFOX_MACH_ENV) "$(PLANUX_PLAFOX_PYTHON)" ./mach build -j$(PLANUX_PLAFOX_JOBS) \
		$$(if test -f .planux-build-mode && grep -qx faster .planux-build-mode; then echo faster; fi)
	bash "$(PLANUX_PLAFOX_PKGDIR)/check-gcc.sh" "$(@D)/obj"
	cd $(@D) && "$(PLANUX_PLAFOX_PYTHON)" browser/branding/plafox/stage_zh_cn.py \
		"$(PLANUX_PLAFOX_DL_DIR)/$(PLANUX_PLAFOX_SOURCE)" obj/dist/bin
	cd $(@D) && $(PLANUX_PLAFOX_MACH_ENV) MOZ_CHROME_MULTILOCALE="en-US zh-CN" "$(PLANUX_PLAFOX_PYTHON)" ./mach package
	PYTHONPATH="$(@D)/python/mozbuild" "$(PLANUX_PLAFOX_PYTHON)" "$(PLANUX_PLAFOX_PKGDIR)/check-locales.py" "$(@D)/obj/dist/plafox"
	$(RM) $(@D)/.planux-build-mode
endef

define PLANUX_PLAFOX_INSTALL_TARGET_CMDS
	$(RM) $(TARGET_DIR)/usr/share/applications/firefox.desktop
	$(INSTALL) -d $(TARGET_DIR)/usr/lib/plafox
	cp -a $(@D)/obj/dist/plafox/. $(TARGET_DIR)/usr/lib/plafox/
	$(INSTALL) -D -m 0755 $(PLANUX_PLAFOX_PKGDIR)/plafox $(TARGET_DIR)/usr/bin/plafox
	$(INSTALL) -D -m 0644 $(PLANUX_PLAFOX_PKGDIR)/gtk-wayland.immodules \
		$(TARGET_DIR)/usr/lib/plafox/gtk-wayland.immodules
	ln -sf plafox $(TARGET_DIR)/usr/bin/firefox
	$(INSTALL) -D -m 0644 $(PLANUX_PLAFOX_PKGDIR)/plafox.desktop \
		$(TARGET_DIR)/usr/share/applications/plafox.desktop
	for size in 16 32 48 64 128; do \
		$(INSTALL) -D -m 0644 $(TARGET_DIR)/usr/lib/plafox/browser/chrome/icons/default/default$$size.png \
			$(TARGET_DIR)/usr/share/icons/hicolor/$${size}x$$size/apps/plafox.png || exit 1; \
	done
	$(RM) $(TARGET_DIR)/usr/lib/plafox/defaults/pref/planux.js
	$(INSTALL) -D -m 0644 $(PLANUX_PLAFOX_PKGDIR)/planux-prefs.js \
		$(TARGET_DIR)/usr/lib/plafox/browser/defaults/preferences/planux.js
endef

$(eval $(generic-package))

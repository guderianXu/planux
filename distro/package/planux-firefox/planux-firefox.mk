################################################################################
#
# planux-firefox
#
################################################################################

PLANUX_FIREFOX_VERSION = 153.8.0esr
# Keep Buildroot's download step for the hash-checked WASI SDK.
PLANUX_FIREFOX_SOURCE =
PLANUX_FIREFOX_CHECKOUT = $(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/firefox
PLANUX_FIREFOX_WASI_ARCHIVE = wasi-sdk-33.0-x86_64-linux.tar.gz
PLANUX_FIREFOX_EXTRA_DOWNLOADS = https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-33/$(PLANUX_FIREFOX_WASI_ARCHIVE)
PLANUX_FIREFOX_LICENSE = MPL-2.0 (Firefox), various (bundled libraries)
PLANUX_FIREFOX_LICENSE_FILES = toolkit/content/license.html
PLANUX_FIREFOX_DEPENDENCIES = host-nasm host-pkgconf host-rust-bin \
	alsa-lib dbus ffmpeg fontconfig icu libdrm libffi libgtk3 \
	shared-mime-info wayland wayland-protocols zlib

# These run on the Linux build host. Keep them out of the image.
PLANUX_FIREFOX_LLVM_DIR ?= /usr/lib/llvm-20
PLANUX_FIREFOX_PYTHON ?= /usr/bin/python3.12
PLANUX_FIREFOX_TOOLS_PATH ?= $(HOME)/.cargo/bin:$(HOME)/.local/bin:/usr/local/bin:/usr/bin:/bin
PLANUX_FIREFOX_PKGDIR := $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-firefox
PLANUX_FIREFOX_JOBS ?= $(PARALLEL_JOBS)

define PLANUX_FIREFOX_EXTRACT_CMDS
	$(if $(PLANUX_FIREFOX_SNAPSHOT),,bash "$(PLANUX_FIREFOX_PKGDIR)/snapshot.sh" "$(PLANUX_FIREFOX_CHECKOUT)" "$(@D)/source.tar")
	$(TAR) -xf "$(or $(PLANUX_FIREFOX_SNAPSHOT),$(@D)/source.tar)" -C "$(@D)"
	grep -Fxq "$(PLANUX_FIREFOX_VERSION)" "$(@D)/browser/config/version_display.txt" || \
		{ echo "Firefox checkout does not match Planux $(PLANUX_FIREFOX_VERSION)" >&2; exit 1; }
endef

define PLANUX_FIREFOX_WINDOW_STYLE
	$(PLANUX_WINDOW_STYLE) web >> $(@D)/browser/themes/linux/browser.css
endef
PLANUX_FIREFOX_POST_PATCH_HOOKS += PLANUX_FIREFOX_WINDOW_STYLE

define PLANUX_FIREFOX_CONFIGURE_CMDS
	$(INSTALL) -d $(@D)/planux-wasi
	$(TAR) -xzf $(PLANUX_FIREFOX_DL_DIR)/$(PLANUX_FIREFOX_WASI_ARCHIVE) \
		-C $(@D)/planux-wasi --strip-components=1
endef

PLANUX_FIREFOX_MACH_ENV = $(TARGET_MAKE_ENV) env -u GIT_DIR \
	PATH="$(HOST_DIR)/bin:$(PLANUX_FIREFOX_LLVM_DIR)/bin:$(PLANUX_FIREFOX_TOOLS_PATH)" \
	MOZCONFIG="$(PLANUX_FIREFOX_PKGDIR)/mozconfig" MOZ_OBJDIR="$(@D)/obj" \
	PLANUX_FIREFOX_LLVM_DIR="$(PLANUX_FIREFOX_LLVM_DIR)" \
	PLANUX_FIREFOX_GCC_INSTALL_DIR="$$(dirname "$$("$(TARGET_CC)" -print-libgcc-file-name)")" \
	PLANUX_FIREFOX_SYSROOT="$(STAGING_DIR)" PLANUX_FIREFOX_TARGET="$(GNU_TARGET_NAME)" \
	PLANUX_FIREFOX_RUST_TARGET="$(RUSTC_TARGET_NAME)" \
	PKG_CONFIG="$(PKG_CONFIG_HOST_BINARY)" \
	RUSTC="$(HOST_DIR)/bin/rustc" CARGO="$(HOST_DIR)/bin/cargo" \
	WASM_CC="$(@D)/planux-wasi/bin/clang" WASM_CXX="$(@D)/planux-wasi/bin/clang++" \
	MOZ_NOSPAM=1 MACH_BUILD_PYTHON_NATIVE_PACKAGE_SOURCE=none

define PLANUX_FIREFOX_BUILD_CMDS
	cd $(@D) && $(PLANUX_FIREFOX_MACH_ENV) "$(PLANUX_FIREFOX_PYTHON)" ./mach build -j$(PLANUX_FIREFOX_JOBS)
	cd $(@D) && $(PLANUX_FIREFOX_MACH_ENV) "$(PLANUX_FIREFOX_PYTHON)" ./mach package
endef

define PLANUX_FIREFOX_INSTALL_TARGET_CMDS
	$(INSTALL) -d $(TARGET_DIR)/usr/lib/firefox
	cp -a $(@D)/obj/dist/firefox/. $(TARGET_DIR)/usr/lib/firefox/
	$(INSTALL) -D -m 0755 $(PLANUX_FIREFOX_PKGDIR)/firefox $(TARGET_DIR)/usr/bin/firefox
	$(INSTALL) -D -m 0644 $(PLANUX_FIREFOX_PKGDIR)/firefox.desktop \
		$(TARGET_DIR)/usr/share/applications/firefox.desktop
	$(INSTALL) -D -m 0644 $(TARGET_DIR)/usr/lib/firefox/browser/chrome/icons/default/default128.png \
		$(TARGET_DIR)/usr/share/icons/hicolor/128x128/apps/firefox.png
	$(INSTALL) -D -m 0644 $(PLANUX_FIREFOX_PKGDIR)/planux-prefs.js \
		$(TARGET_DIR)/usr/lib/firefox/defaults/pref/planux.js
endef

$(eval $(generic-package))

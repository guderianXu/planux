################################################################################
#
# planux-clash-verge
#
################################################################################

PLANUX_CLASH_VERGE_VERSION = 2.5.10
PLANUX_CLASH_VERGE_SITE = https://github.com/clash-verge-rev/clash-verge-rev/releases/download/v$(PLANUX_CLASH_VERGE_VERSION)
PLANUX_CLASH_VERGE_SOURCE = Clash.Verge_$(PLANUX_CLASH_VERGE_VERSION)_amd64.deb
PLANUX_CLASH_VERGE_LICENSE = GPL-3.0-only
PLANUX_CLASH_VERGE_LICENSE_FILES = source/LICENSE
PLANUX_CLASH_VERGE_DEPENDENCIES = host-pkgconf dbus libgtk3 webkitgtk gsettings-desktop-schemas procps-ng
PLANUX_CLASH_VERGE_TRIPLE = $(RUSTC_TARGET_NAME)
PLANUX_CLASH_VERGE_CC_SUFFIX = $(subst -,_,$(PLANUX_CLASH_VERGE_TRIPLE))
PLANUX_CLASH_VERGE_CARGO_TARGET = CARGO_TARGET_$(call UPPERCASE,$(PLANUX_CLASH_VERGE_CC_SUFFIX))
PLANUX_CLASH_VERGE_PKGDIR := $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-clash-verge
PLANUX_DESKTOP_TOOLS_PATH ?= $(HOME)/.cargo/bin:$(HOME)/.local/bin:/usr/local/bin:/usr/bin:/bin

define PLANUX_CLASH_VERGE_EXTRACT_CMDS
	dpkg-deb -x $(PLANUX_CLASH_VERGE_DL_DIR)/$(PLANUX_CLASH_VERGE_SOURCE) $(@D)/upstream
	$(INSTALL) -d $(@D)/source
	cp -a $(PLANUX_CLASH_VERGE_SOURCE_DIR)/. $(@D)/source/
endef

define PLANUX_CLASH_VERGE_WINDOW_STYLE
	$(PLANUX_WINDOW_STYLE) web >> $(@D)/source/src/assets/styles/layout.scss
endef
PLANUX_CLASH_VERGE_POST_PATCH_HOOKS += PLANUX_CLASH_VERGE_WINDOW_STYLE

define PLANUX_CLASH_VERGE_CONFIGURE_CMDS
	cp $(PLANUX_CLASH_VERGE_PKGDIR)/icons/* $(@D)/source/src-tauri/icons/
	for theme in light dark; do \
		cp $(PLANUX_CLASH_VERGE_PKGDIR)/flower.svg $(@D)/source/src/assets/image/icon_$$theme.svg || exit 1; \
	done
	$(INSTALL) -d $(@D)/source/src-tauri/sidecar $(@D)/source/src-tauri/resources
	cp -a "$(@D)/upstream/usr/lib/Clash Verge/resources/." $(@D)/source/src-tauri/resources/
	for core in verge-mihomo verge-mihomo-alpha; do \
		$(INSTALL) -m 0755 $(@D)/upstream/usr/bin/$$core \
			$(@D)/source/src-tauri/sidecar/$$core-$(PLANUX_CLASH_VERGE_TRIPLE) || exit 1; \
	done
endef

define PLANUX_CLASH_VERGE_BUILD_CMDS
	cd $(@D)/source && \
		env -u GIT_DIR PATH="$(PLANUX_DESKTOP_TOOLS_PATH):$(BR_PATH)" \
			bash $(PLANUX_CLASH_VERGE_PKGDIR)/build-frontend.sh
	cd $(@D)/source && \
		$(TARGET_MAKE_ENV) env -u GIT_DIR PATH="$(PLANUX_DESKTOP_TOOLS_PATH):$(BR_PATH)" \
		RUSTUP_TOOLCHAIN="$$(awk -F '\"' '/^channel =/ {print $$2}' rust-toolchain.toml)" \
		$(PLANUX_CLASH_VERGE_CARGO_TARGET)_LINKER="$(TARGET_CC)" \
		CARGO_NET_GIT_FETCH_WITH_CLI=true CARGO_PROFILE_RELEASE_LTO=false \
		CARGO_PROFILE_RELEASE_DEBUG=0 CARGO_PROFILE_RELEASE_CODEGEN_UNITS=16 \
		CC_$(PLANUX_CLASH_VERGE_CC_SUFFIX)="$(TARGET_CC)" \
		CXX_$(PLANUX_CLASH_VERGE_CC_SUFFIX)="$(TARGET_CXX)" \
		AR_$(PLANUX_CLASH_VERGE_CC_SUFFIX)="$(TARGET_AR)" \
		PKG_CONFIG_$(PLANUX_CLASH_VERGE_CC_SUFFIX)="$(PKG_CONFIG_HOST_BINARY)" \
		PKG_CONFIG_ALLOW_CROSS=1 \
		TAURI_CONFIG='{"bundle":{"externalBin":["sidecar/verge-mihomo","sidecar/verge-mihomo-alpha"]}}' \
		cargo build --locked --release --jobs $(PARALLEL_JOBS) \
			--package clash-verge --bin clash-verge --target $(PLANUX_CLASH_VERGE_TRIPLE)
endef

define PLANUX_CLASH_VERGE_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(PLANUX_CLASH_VERGE_PKGDIR)/planux-clash-verge $(TARGET_DIR)/usr/libexec/planux-clash-verge
	$(INSTALL) -D -m 0755 $(@D)/source/target/$(PLANUX_CLASH_VERGE_TRIPLE)/release/clash-verge \
		$(TARGET_DIR)/usr/bin/clash-verge
	$(INSTALL) -m 0755 $(@D)/upstream/usr/bin/verge-mihomo \
		$(@D)/upstream/usr/bin/verge-mihomo-alpha $(TARGET_DIR)/usr/bin/
	$(INSTALL) -d "$(TARGET_DIR)/usr/lib/Clash Verge/resources"
	cp -a "$(@D)/upstream/usr/lib/Clash Verge/resources/." "$(TARGET_DIR)/usr/lib/Clash Verge/resources/"
	for size in 32 128 256 512; do \
		case $$size in \
			256) icon=128x128@2x ;; \
			512) icon=icon ;; \
			*) icon=$${size}x$$size ;; \
		esac; \
		$(INSTALL) -D -m 0644 $(PLANUX_CLASH_VERGE_PKGDIR)/icons/$$icon.png \
			$(TARGET_DIR)/usr/share/icons/hicolor/$${size}x$$size/apps/clash-verge.png || exit 1; \
	done
	$(INSTALL) -D -m 0644 $(PLANUX_CLASH_VERGE_PKGDIR)/clash-verge.desktop \
		$(TARGET_DIR)/usr/share/applications/clash-verge.desktop
endef

$(eval $(generic-package))

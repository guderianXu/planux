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
PLANUX_CLASH_VERGE_DEPENDENCIES = host-pkgconf dbus libgtk3 webkitgtk gsettings-desktop-schemas procps-ng libcap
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
	cp $(PLANUX_CLASH_VERGE_PKGDIR)/plaverge.svg $(@D)/source/src/assets/image/logo.svg
	sed -i 's/Clash Verge Rev/plaverge/g; s/Clash Verge/plaverge/g' \
		$(@D)/source/src/locales/*/*.json $(@D)/source/crates/clash-verge-i18n/locales/*.yml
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
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) $(PLANUX_CLASH_VERGE_PKGDIR)/plaverge-tun.c -lcap -o $(@D)/plaverge-tun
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
	$(INSTALL) -D -m 0755 $(@D)/plaverge-tun $(TARGET_DIR)/usr/libexec/plaverge-tun
	$(INSTALL) -D -m 0755 $(PLANUX_CLASH_VERGE_PKGDIR)/planux-clash-verge $(TARGET_DIR)/usr/libexec/planux-clash-verge
	$(INSTALL) -D -m 0755 $(@D)/source/target/$(PLANUX_CLASH_VERGE_TRIPLE)/release/clash-verge \
		$(TARGET_DIR)/usr/bin/clash-verge
	ln -sfn ../libexec/planux-clash-verge $(TARGET_DIR)/usr/bin/plaverge
	$(INSTALL) -m 0755 $(@D)/upstream/usr/bin/verge-mihomo \
		$(@D)/upstream/usr/bin/verge-mihomo-alpha $(TARGET_DIR)/usr/bin/
	$(INSTALL) -d $(TARGET_DIR)/usr/lib/plaverge/resources
	cp -a "$(@D)/upstream/usr/lib/Clash Verge/resources/." $(TARGET_DIR)/usr/lib/plaverge/resources/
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

# Refresh the optional private input even when the binary is cached. Set the
# override to an empty string for a shareable build without a subscription.
PLANUX_PLAVERGE_SUBSCRIPTION_FILE ?= $(BR2_EXTERNAL_PLANUX_PATH)/../.private/plaverge.url
define PLANUX_CLASH_VERGE_INSTALL_SUBSCRIPTION
	$(INSTALL) -D -m 0600 /dev/null $(TARGET_DIR)/etc/plaverge/subscription.url
	if test -f "$(PLANUX_PLAVERGE_SUBSCRIPTION_FILE)"; then \
		$(INSTALL) -m 0600 "$(PLANUX_PLAVERGE_SUBSCRIPTION_FILE)" $(TARGET_DIR)/etc/plaverge/subscription.url; \
	fi
endef
PLANUX_CLASH_VERGE_TARGET_FINALIZE_HOOKS += PLANUX_CLASH_VERGE_INSTALL_SUBSCRIPTION
define PLANUX_CLASH_VERGE_PERMISSIONS
	/etc/plaverge/subscription.url f 0640 root planux - - - - -
	/usr/bin/verge-mihomo f 0750 root planux - - - - -
	/usr/bin/verge-mihomo-alpha f 0750 root planux - - - - -
endef

$(eval $(generic-package))

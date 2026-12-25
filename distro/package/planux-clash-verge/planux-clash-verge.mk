################################################################################
#
# planux-clash-verge
#
################################################################################

PLANUX_CLASH_VERGE_VERSION = 2.5.10
PLANUX_CLASH_VERGE_SITE = https://github.com/clash-verge-rev/clash-verge-rev/releases/download/v$(PLANUX_CLASH_VERGE_VERSION)
PLANUX_CLASH_VERGE_SOURCE = Clash.Verge_$(PLANUX_CLASH_VERGE_VERSION)_amd64.deb
PLANUX_CLASH_VERGE_LICENSE = GPL-3.0-only
PLANUX_CLASH_VERGE_LICENSE_FILES = LICENSE
PLANUX_CLASH_VERGE_DEPENDENCIES = host-cmake host-ninja host-pkgconf qt6base qt6declarative qt6wayland yaml-cpp libcap ca-certificates libglib2 gsettings-desktop-schemas
PLANUX_CLASH_VERGE_PKGDIR := $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-clash-verge
PLANUX_CLASH_VERGE_UI := $(BR2_EXTERNAL_PLANUX_PATH)/src/plaverge

# Only the stable Mihomo core and data files are installed from the pinned deb.
define PLANUX_CLASH_VERGE_EXTRACT_CMDS
	dpkg-deb -x $(PLANUX_CLASH_VERGE_DL_DIR)/$(PLANUX_CLASH_VERGE_SOURCE) $(@D)/upstream
	cp $(PLANUX_CLASH_VERGE_UI)/LICENSE $(@D)/LICENSE
endef

define PLANUX_CLASH_VERGE_CONFIGURE_CMDS
	$(TARGET_MAKE_ENV) $(HOST_DIR)/bin/cmake -G Ninja -S $(PLANUX_CLASH_VERGE_UI) -B $(@D)/ui \
		-DCMAKE_TOOLCHAIN_FILE=$(HOST_DIR)/share/buildroot/toolchainfile.cmake \
		-DQT_HOST_PATH=$(HOST_DIR) -DCMAKE_BUILD_TYPE=Release \
		-DPLANUX_QT_COMMON_DIR=$(BR2_EXTERNAL_PLANUX_PATH)/qt-common
endef

define PLANUX_CLASH_VERGE_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) $(PLANUX_CLASH_VERGE_PKGDIR)/plaverge-tun.c -lcap -o $(@D)/plaverge-tun
	$(TARGET_MAKE_ENV) $(HOST_DIR)/bin/cmake --build $(@D)/ui --target plaverge -j $(PARALLEL_JOBS)
endef

define PLANUX_CLASH_VERGE_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/plaverge-tun $(TARGET_DIR)/usr/libexec/plaverge-tun
	$(INSTALL) -D -m 0755 $(PLANUX_CLASH_VERGE_PKGDIR)/planux-clash-verge $(TARGET_DIR)/usr/libexec/planux-clash-verge
	$(INSTALL) -D -m 0755 $(@D)/ui/plaverge \
		$(TARGET_DIR)/usr/libexec/plaverge
	$(INSTALL) -d $(TARGET_DIR)/usr/bin
	ln -sfn ../libexec/planux-clash-verge $(TARGET_DIR)/usr/bin/clash-verge
	ln -sfn ../libexec/planux-clash-verge $(TARGET_DIR)/usr/bin/plaverge
	$(INSTALL) -m 0750 $(@D)/upstream/usr/bin/verge-mihomo $(TARGET_DIR)/usr/bin/verge-mihomo
	# An incremental build may still contain the previously bundled alpha core.
	$(RM) $(TARGET_DIR)/usr/bin/verge-mihomo-alpha
	$(INSTALL) -d $(TARGET_DIR)/usr/lib/plaverge/resources
	cp -a "$(@D)/upstream/usr/lib/Clash Verge/resources/." $(TARGET_DIR)/usr/lib/plaverge/resources/
	for size in 32 128 256 512; do \
		case $$size in \
			256) icon=128x128@2x ;; \
			512) icon=icon ;; \
			*) icon=$${size}x$$size ;; \
		esac; \
		$(INSTALL) -D -m 0644 $(PLANUX_CLASH_VERGE_PKGDIR)/icons/$$icon.png \
			$(TARGET_DIR)/usr/share/icons/hicolor/$${size}x$$size/apps/plaverge.png || exit 1; \
	done
	$(INSTALL) -D -m 0644 $(PLANUX_CLASH_VERGE_PKGDIR)/plaverge.desktop \
		$(TARGET_DIR)/usr/share/applications/plaverge.desktop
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
endef

$(eval $(generic-package))

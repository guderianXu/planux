################################################################################
# Sway for the musl-based Planux desktop
################################################################################

PLANUX_SWAY_VERSION = 1.12
PLANUX_SWAY_SOURCE = sway-$(PLANUX_SWAY_VERSION).tar.gz
PLANUX_SWAY_SITE = https://github.com/swaywm/sway/releases/download/$(PLANUX_SWAY_VERSION)
PLANUX_SWAY_LICENSE = MIT
PLANUX_SWAY_LICENSE_FILES = LICENSE
PLANUX_SWAY_DEPENDENCIES = basu host-pkgconf wlroots json-c pcre2 cairo pango linux-pam
PLANUX_SWAY_CONF_OPTS = \
	-Dwerror=false \
	-Dzsh-completions=false \
	-Dfish-completions=false \
	-Dman-pages=disabled \
	-Dsd-bus-provider=basu \
	-Dgdk-pixbuf=disabled \
	-Dbash-completions=false \
	-Ddefault-wallpaper=false \
	-Dswaybar=false \
	-Dswaynag=false \
	-Dtray=disabled

define PLANUX_SWAY_USERS
	planux -1 planux -1 * /home/planux /bin/dash - Planux desktop user
endef

define PLANUX_SWAY_COPY_SLEEP_LEASE
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/sleep-lock.c \
		$(@D)/sway/sleep-lock.c
endef
PLANUX_SWAY_POST_PATCH_HOOKS += PLANUX_SWAY_COPY_SLEEP_LEASE

define PLANUX_SWAY_BUILD_LAUNCHER
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		$(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/start-sway.c -o $(@D)/planux-start-sway
endef
PLANUX_SWAY_POST_BUILD_HOOKS += PLANUX_SWAY_BUILD_LAUNCHER

define PLANUX_SWAY_INSTALL_SESSION
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/planux-sway-session \
		$(TARGET_DIR)/usr/bin/planux-sway-session
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/sway.config \
		$(TARGET_DIR)/etc/planux-sway.conf
	$(INSTALL) -D -m 0755 $(@D)/planux-start-sway $(TARGET_DIR)/usr/libexec/planux-start-sway
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/planux-run-sway \
		$(TARGET_DIR)/usr/libexec/planux-run-sway
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/planux-run-desktop-shell \
		$(TARGET_DIR)/usr/libexec/planux-run-desktop-shell
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/lock-setup \
		$(TARGET_DIR)/usr/sbin/lock-setup
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/passwd.pam \
		$(TARGET_DIR)/etc/pam.d/passwd
endef
PLANUX_SWAY_POST_INSTALL_TARGET_HOOKS += PLANUX_SWAY_INSTALL_SESSION

$(eval $(meson-package))

################################################################################
# Sway for the Planux desktop
################################################################################

PLANUX_SWAY_VERSION = 1.12
PLANUX_SWAY_SOURCE = sway-$(PLANUX_SWAY_VERSION).tar.gz
PLANUX_SWAY_SITE = https://github.com/swaywm/sway/releases/download/$(PLANUX_SWAY_VERSION)
PLANUX_SWAY_LICENSE = MIT
PLANUX_SWAY_LICENSE_FILES = LICENSE
PLANUX_SWAY_DEPENDENCIES = basu host-pkgconf wlroots json-c pcre2 cairo pango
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

define PLANUX_SWAY_COPY_SLEEP_LEASE
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/sleep-lock.c \
		$(@D)/sway/sleep-lock.c
endef
PLANUX_SWAY_POST_PATCH_HOOKS += PLANUX_SWAY_COPY_SLEEP_LEASE

define PLANUX_SWAY_INSTALL_SESSION
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/sway.config \
		$(TARGET_DIR)/etc/planux-sway.conf
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-sway/planux-run-sway \
		$(TARGET_DIR)/usr/libexec/planux-run-sway
endef
PLANUX_SWAY_POST_INSTALL_TARGET_HOOKS += PLANUX_SWAY_INSTALL_SESSION

$(eval $(meson-package))

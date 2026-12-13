################################################################################
# Planux C base commands
################################################################################

PLANUX_BASE_VERSION = 0.2
PLANUX_BASE_SITE = $(BR2_EXTERNAL_PLANUX_PATH)/src
PLANUX_BASE_SITE_METHOD = local
PLANUX_BASE_LICENSE = MIT
PLANUX_BASE_LICENSE_FILES = LICENSE
PLANUX_BASE_DEPENDENCIES = openssl
PLANUX_BASE_CFLAGS = $(TARGET_CFLAGS)

ifeq ($(BR2_PACKAGE_COREUTILS),y)
PLANUX_BASE_DEPENDENCIES += coreutils
PLANUX_BASE_CFLAGS += -DPLANUX_COREUTILS
endif

ifeq ($(BR2_PACKAGE_PLANUX_DESKTOP_PREVIEW),y)
PLANUX_BASE_DEPENDENCIES += libglib2 host-pkgconf
define PLANUX_BASE_BUILD_DESKTOP_COMMANDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) CC="$(TARGET_CC)" \
		CFLAGS="$(TARGET_CFLAGS)" LDFLAGS="$(TARGET_LDFLAGS)" \
		PKG_CONFIG="$(PKG_CONFIG_HOST_BINARY)" planux-xdg
endef
define PLANUX_BASE_INSTALL_DESKTOP_COMMANDS
	$(INSTALL) -D -m 0755 $(@D)/planux-xdg $(TARGET_DIR)/usr/bin/xdg-open
	ln -sf xdg-open $(TARGET_DIR)/usr/bin/xdg-mime
endef
PLANUX_BASE_POST_BUILD_HOOKS += PLANUX_BASE_BUILD_DESKTOP_COMMANDS
PLANUX_BASE_POST_INSTALL_TARGET_HOOKS += PLANUX_BASE_INSTALL_DESKTOP_COMMANDS
endif

define PLANUX_BASE_BUILD_CMDS
	# Local source synchronization may include binaries from host-side tests.
	$(MAKE) -C $(@D) clean
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) CC="$(TARGET_CC)" \
		CFLAGS="$(PLANUX_BASE_CFLAGS)" LDFLAGS="$(TARGET_LDFLAGS)" all
endef

define PLANUX_BASE_INSTALL_TARGET_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) CC="$(TARGET_CC)" \
		CFLAGS="$(TARGET_CFLAGS)" LDFLAGS="$(TARGET_LDFLAGS)" \
		DESTDIR="$(TARGET_DIR)" install
endef

$(eval $(generic-package))

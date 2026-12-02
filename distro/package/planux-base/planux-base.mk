################################################################################
# Planux C base commands
################################################################################

PLANUX_BASE_VERSION = 0.2
PLANUX_BASE_SITE = $(BR2_EXTERNAL_PLANUX_PATH)/src
PLANUX_BASE_SITE_METHOD = local
PLANUX_BASE_LICENSE = MIT
PLANUX_BASE_LICENSE_FILES = LICENSE
PLANUX_BASE_DEPENDENCIES = openssl

define PLANUX_BASE_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) CC="$(TARGET_CC)" \
		CFLAGS="$(TARGET_CFLAGS)" LDFLAGS="$(TARGET_LDFLAGS)" all
endef

define PLANUX_BASE_INSTALL_TARGET_CMDS
	$(MAKE) -C $(@D) DESTDIR="$(TARGET_DIR)" install
endef

$(eval $(generic-package))

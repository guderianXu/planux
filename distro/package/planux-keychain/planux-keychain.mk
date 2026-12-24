PLANUX_KEYCHAIN_VERSION = 0.1
PLANUX_KEYCHAIN_SITE = $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-keychain
PLANUX_KEYCHAIN_SITE_METHOD = local
PLANUX_KEYCHAIN_DEPENDENCIES = openssl

define PLANUX_KEYCHAIN_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) $(@D)/keychain.c -o $(@D)/planux-keychain -lcrypto
endef

define PLANUX_KEYCHAIN_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/planux-keychain $(TARGET_DIR)/usr/bin/planux-keychain
endef

$(eval $(generic-package))

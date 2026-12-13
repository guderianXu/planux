################################################################################
# Planux desktop login and session supervision
################################################################################

PLANUX_SESSION_VERSION = 0.2
PLANUX_SESSION_SITE = $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-session
PLANUX_SESSION_SITE_METHOD = local
PLANUX_SESSION_DEPENDENCIES = linux-pam shadow sudo

define PLANUX_SESSION_USERS
	planux -1 planux -1 * /home/planux /bin/dash $(if $(BR2_PACKAGE_PLANUX_NVIDIA),video,-) Planux desktop user
endef

define PLANUX_SESSION_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -I$(BR2_EXTERNAL_PLANUX_PATH)/src \
		$(@D)/start-session.c -o $(@D)/planux-start-session
endef

define PLANUX_SESSION_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/planux-session $(TARGET_DIR)/usr/bin/planux-session
	$(INSTALL) -D -m 0755 $(@D)/planux-start-session $(TARGET_DIR)/usr/libexec/planux-start-session
	$(INSTALL) -D -m 0755 $(@D)/planux-run-desktop-shell $(TARGET_DIR)/usr/libexec/planux-run-desktop-shell
	$(INSTALL) -D -m 0755 $(@D)/lock-setup $(TARGET_DIR)/usr/sbin/lock-setup
	$(INSTALL) -D -m 0644 $(@D)/passwd.pam $(TARGET_DIR)/etc/pam.d/passwd
	$(INSTALL) -D -m 0644 $(@D)/sudo.pam $(TARGET_DIR)/etc/pam.d/sudo
	$(INSTALL) -D -m 0440 $(@D)/sudoers-planux $(TARGET_DIR)/etc/sudoers.d/planux-session
	$(INSTALL) -D -m 0755 $(@D)/planux-admin $(TARGET_DIR)/usr/bin/planux-admin
endef

$(eval $(generic-package))

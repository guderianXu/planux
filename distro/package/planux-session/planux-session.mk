################################################################################
# Planux desktop login and session supervision
################################################################################

PLANUX_SESSION_VERSION = 0.2
PLANUX_SESSION_SITE = $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-session
PLANUX_SESSION_SITE_METHOD = local
PLANUX_SESSION_DEPENDENCIES = linux-pam shadow sudo openssh bash e2fsprogs
PLANUX_SESSION_PKGDIR := $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-session

define PLANUX_SESSION_USERS
	planux -1 planux -1 * /home/planux /bin/bash audio$(if $(BR2_PACKAGE_PLANUX_NVIDIA),$(comma)video) Planux desktop user
endef

define PLANUX_SESSION_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -I$(BR2_EXTERNAL_PLANUX_PATH)/src \
		$(@D)/start-session.c -o $(@D)/planux-start-session
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		$(@D)/update-extract.c -lext2fs -o $(@D)/planux-update-extract
endef

define PLANUX_SESSION_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/planux-session $(TARGET_DIR)/usr/bin/planux-session
	$(INSTALL) -D -m 0755 $(@D)/planux-sshd $(TARGET_DIR)/usr/libexec/planux-sshd
	$(INSTALL) -D -m 0644 $(@D)/sshd_config.desktop $(TARGET_DIR)/etc/ssh/sshd_config.desktop
	$(INSTALL) -D -m 0755 $(@D)/planux-start-session $(TARGET_DIR)/usr/libexec/planux-start-session
	$(INSTALL) -D -m 0755 $(@D)/planux-update-extract $(TARGET_DIR)/usr/libexec/planux-update-extract
	$(INSTALL) -D -m 0755 $(@D)/lock-setup $(TARGET_DIR)/usr/sbin/lock-setup
	$(INSTALL) -D -m 0644 $(@D)/passwd.pam $(TARGET_DIR)/etc/pam.d/passwd
	$(INSTALL) -D -m 0644 $(@D)/chpasswd.pam $(TARGET_DIR)/etc/pam.d/chpasswd
	$(INSTALL) -D -m 0644 $(@D)/sudo.pam $(TARGET_DIR)/etc/pam.d/sudo
	$(INSTALL) -D -m 0440 $(@D)/sudoers-planux $(TARGET_DIR)/etc/sudoers.d/planux-session
	$(INSTALL) -D -m 0755 $(@D)/planux-admin $(TARGET_DIR)/usr/bin/planux-admin
	$(INSTALL) -D -m 0755 $(@D)/planux-agent-policy $(TARGET_DIR)/usr/sbin/planux-agent-policy
	$(INSTALL) -D -m 0755 $(@D)/plaagent-update $(TARGET_DIR)/usr/bin/plaagent-update
endef

# A cached build must also pick up key rotation and opt-out. Only copy the
# public key, never a developer's .ssh directory or a generated host key.
PLANUX_SSH_PUBLIC_KEY_FILE ?= $(BR2_EXTERNAL_PLANUX_PATH)/../.private/planux-ssh.pub
define PLANUX_SESSION_INSTALL_SSH_KEY
	python3 "$(PLANUX_SESSION_PKGDIR)/install-ssh-key.py" "$(PLANUX_SSH_PUBLIC_KEY_FILE)" \
		"$(TARGET_DIR)/etc/ssh/planux_authorized_keys"
endef
PLANUX_SESSION_TARGET_FINALIZE_HOOKS += PLANUX_SESSION_INSTALL_SSH_KEY

$(eval $(generic-package))

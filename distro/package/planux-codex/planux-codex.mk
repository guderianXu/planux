################################################################################
#
# planux-codex
#
################################################################################

PLANUX_CODEX_VERSION = 0.173.0
PLANUX_CODEX_SITE = https://github.com/openai/codex/releases/download/rust-v$(PLANUX_CODEX_VERSION)
PLANUX_CODEX_SOURCE = codex-package-x86_64-unknown-linux-musl.tar.gz
PLANUX_CODEX_DL_SUBDIR = planux-codex-$(PLANUX_CODEX_VERSION)
PLANUX_CODEX_LICENSE = Apache-2.0
PLANUX_CODEX_DEPENDENCIES = dash

# The standalone distribution already has its own directory layout.
define PLANUX_CODEX_EXTRACT_CMDS
	$(TAR) -xzf $(PLANUX_CODEX_DL_DIR)/$(PLANUX_CODEX_SOURCE) -C $(@D)
endef

define PLANUX_CODEX_INSTALL_TARGET_CMDS
	$(INSTALL) -d $(TARGET_DIR)/usr/lib/planux-codex $(TARGET_DIR)/usr/bin
	cp -a $(@D)/bin $(@D)/codex-resources $(@D)/codex-path \
		$(@D)/codex-package.json $(TARGET_DIR)/usr/lib/planux-codex/
	ln -sfn /bin/dash $(TARGET_DIR)/usr/lib/planux-codex/sh
	$(INSTALL) -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex/codex \
		$(TARGET_DIR)/usr/bin/codex
endef

$(eval $(generic-package))

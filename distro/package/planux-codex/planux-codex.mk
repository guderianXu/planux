# The historical package name remains part of existing Planux defconfigs.
PLANUX_CODEX_VERSION = 0.1
PLANUX_CODEX_SITE = $(or $(PLANUX_PLAAGENT_SOURCE_DIR),$(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/plaagent)/plaagent-core
PLANUX_CODEX_SITE_METHOD = local
PLANUX_CODEX_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_CODEX_CMAKE_BACKEND = ninja
PLANUX_CODEX_DEPENDENCIES = qt6base dash ca-certificates bubblewrap
PLANUX_CODEX_CONF_OPTS = -DQT_HOST_PATH=$(HOST_DIR) -DPLAAGENT_PLANUX=ON -DBUILD_TESTING=OFF

# Local sources skip Buildroot's download/patch stage.
define PLANUX_CODEX_ACCOUNT_MODELS
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex/account-models.h $(@D)/account-models.h
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex/account-models.patch
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex/image-steer.patch
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex/model-progress.patch
	patch -d "$(@D)" -p1 --forward --fuzz=0 < $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex/prompt-tools.patch
endef
PLANUX_CODEX_POST_RSYNC_HOOKS += PLANUX_CODEX_ACCOUNT_MODELS

define PLANUX_CODEX_COMPAT
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex/codex $(TARGET_DIR)/usr/bin/codex
endef
PLANUX_CODEX_POST_INSTALL_TARGET_HOOKS += PLANUX_CODEX_COMPAT

$(eval $(cmake-package))

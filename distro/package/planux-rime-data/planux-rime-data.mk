PLANUX_RIME_DATA_VERSION = 0c6861ef7420ee780270ca6d993d18d4101049d0
PLANUX_RIME_DATA_SITE = $(call github,rime,rime-pinyin-simp,$(PLANUX_RIME_DATA_VERSION))
PLANUX_RIME_DATA_SOURCE = rime-pinyin-simp-$(PLANUX_RIME_DATA_VERSION).tar.gz
PLANUX_RIME_DATA_EXTRA_DOWNLOADS = \
	$(call github,rime,rime-essay,d66bbe56e9a48dc54032fc6bbb514fb9a805b603)/rime-essay-d66bbe56e9a48dc54032fc6bbb514fb9a805b603.tar.gz \
	$(call github,rime,rime-prelude,cdda3e9a58eb8e980004c69daecd7692df48c02b)/rime-prelude-cdda3e9a58eb8e980004c69daecd7692df48c02b.tar.gz \
	$(call github,rime,rime-stroke,1e8fff9b9494ddec23b0cbc526bcfd8171a6fd48)/rime-stroke-1e8fff9b9494ddec23b0cbc526bcfd8171a6fd48.tar.gz
PLANUX_RIME_DATA_LICENSE = Apache-2.0 (pinyin-simp), LGPL-3.0-or-later (prelude, stroke, essay)
PLANUX_RIME_DATA_LICENSE_FILES = LICENSE prelude/LICENSE essay/LICENSE stroke/LICENSE

define PLANUX_RIME_DATA_UNPACK
	set -e; for archive in $(notdir $(PLANUX_RIME_DATA_EXTRA_DOWNLOADS)); do \
		component=$${archive#rime-}; component=$${component%%-*}; \
		mkdir -p "$(@D)/$$component"; \
		$(TAR) -xzf "$(PLANUX_RIME_DATA_DL_DIR)/$$archive" -C "$(@D)/$$component" --strip-components=1; \
	done
endef
PLANUX_RIME_DATA_POST_EXTRACT_HOOKS += PLANUX_RIME_DATA_UNPACK

define PLANUX_RIME_DATA_INSTALL_TARGET_CMDS
	$(INSTALL) -d $(TARGET_DIR)/usr/share/rime-data
	$(INSTALL) -m 0644 $(@D)/*.yaml $(@D)/prelude/*.yaml $(@D)/stroke/*.yaml \
		$(@D)/essay/essay.txt $(TARGET_DIR)/usr/share/rime-data/
endef

$(eval $(generic-package))

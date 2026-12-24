PLANUX_GH_VERSION = 2.108.0
PLANUX_GH_SITE = https://github.com/cli/cli/releases/download/v$(PLANUX_GH_VERSION)
PLANUX_GH_SOURCE = gh_$(PLANUX_GH_VERSION)_linux_amd64.tar.gz
PLANUX_GH_LICENSE = MIT
PLANUX_GH_LICENSE_FILES = LICENSE
PLANUX_GH_DEPENDENCIES = git ca-certificates

define PLANUX_GH_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/bin/gh $(TARGET_DIR)/usr/bin/gh
	$(INSTALL) -D -m 0644 $(@D)/LICENSE $(TARGET_DIR)/usr/share/licenses/gh/LICENSE
endef

$(eval $(generic-package))

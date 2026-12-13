################################################################################
#
# planux-inter
#
################################################################################

PLANUX_INTER_VERSION = 4.1
PLANUX_INTER_SITE = https://github.com/rsms/inter/releases/download/v$(PLANUX_INTER_VERSION)
PLANUX_INTER_SOURCE = Inter-$(PLANUX_INTER_VERSION).zip
PLANUX_INTER_LICENSE = OFL-1.1
PLANUX_INTER_LICENSE_FILES = LICENSE.txt
PLANUX_INTER_FACES = $(addprefix Inter-,Regular.ttf Medium.ttf SemiBold.ttf Bold.ttf)

define PLANUX_INTER_EXTRACT_CMDS
	$(UNZIP) -j -d $(@D) $(PLANUX_INTER_DL_DIR)/$(PLANUX_INTER_SOURCE) \
		LICENSE.txt $(addprefix extras/ttf/,$(PLANUX_INTER_FACES))
endef

define PLANUX_INTER_INSTALL_TARGET_CMDS
	$(INSTALL) -d $(TARGET_DIR)/usr/share/fonts/inter
	$(INSTALL) -m 0644 $(addprefix $(@D)/,$(PLANUX_INTER_FACES)) $(TARGET_DIR)/usr/share/fonts/inter/
	$(INSTALL) -D -m 0644 $(@D)/LICENSE.txt $(TARGET_DIR)/usr/share/licenses/inter/LICENSE.txt
endef

$(eval $(generic-package))

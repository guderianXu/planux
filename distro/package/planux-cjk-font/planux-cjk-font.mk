################################################################################
#
# planux-cjk-font
#
################################################################################

PLANUX_CJK_FONT_VERSION = Sans2.004
PLANUX_CJK_FONT_SOURCE = NotoSansCJKsc-Regular.otf
PLANUX_CJK_FONT_REPO = https://raw.githubusercontent.com/notofonts/noto-cjk/$(PLANUX_CJK_FONT_VERSION)
PLANUX_CJK_FONT_SITE = $(PLANUX_CJK_FONT_REPO)/Sans/OTF/SimplifiedChinese
PLANUX_CJK_FONT_EXTRA_DOWNLOADS = $(PLANUX_CJK_FONT_REPO)/LICENSE
PLANUX_CJK_FONT_LICENSE = OFL-1.1
PLANUX_CJK_FONT_LICENSE_FILES = LICENSE

define PLANUX_CJK_FONT_EXTRACT_CMDS
	cp $(PLANUX_CJK_FONT_DL_DIR)/$(PLANUX_CJK_FONT_SOURCE) $(@D)/
	cp $(PLANUX_CJK_FONT_DL_DIR)/LICENSE $(@D)/
endef

define PLANUX_CJK_FONT_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/$(PLANUX_CJK_FONT_SOURCE) \
		$(TARGET_DIR)/usr/share/fonts/noto/$(PLANUX_CJK_FONT_SOURCE)
	$(INSTALL) -D -m 0644 $(@D)/LICENSE $(TARGET_DIR)/usr/share/licenses/noto-cjk/LICENSE
endef

$(eval $(generic-package))

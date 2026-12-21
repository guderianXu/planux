################################################################################
# Installed-system EFI menu. The live USB continues to boot its kernel directly.
################################################################################
PLANUX_REFIND_VERSION = 0.14.2
PLANUX_REFIND_SOURCE = refind_$(PLANUX_REFIND_VERSION).orig.tar.gz
PLANUX_REFIND_SITE = https://deb.debian.org/debian/pool/main/r/refind
PLANUX_REFIND_LICENSE = GPL-3.0+, BSD-3-Clause, CC-BY-SA-3.0 (icons)
PLANUX_REFIND_LICENSE_FILES = LICENSE.txt COPYING.txt
PLANUX_REFIND_DEPENDENCIES = gnu-efi host-librsvg
PLANUX_REFIND_DEST = $(TARGET_DIR)/usr/share/planux/boot-menu
PLANUX_REFIND_MARK = $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/assets/moonveil/Moonveil-OnDark.svg

define PLANUX_REFIND_NORMALIZE_HEADER
	$(SED) 's/\r$$//' $(@D)/EfiLib/GenericBdsLib.h
endef
PLANUX_REFIND_PRE_PATCH_HOOKS += PLANUX_REFIND_NORMALIZE_HEADER

# rEFInd uses the GNU-EFI 3 allocation API and supplies its own AsciiStrLen.
# Build only the manager, without filesystem drivers or GPT editing tools.
define PLANUX_REFIND_BUILD_CMDS
	for dir in libeg mok gzip EfiLib refind; do \
		$(TARGET_MAKE_ENV) $(MAKE) -C "$(@D)/$$dir" MAKEWITH=GNUEFI ARCH=x86_64 \
			prefix="$(TARGET_CROSS)" EFIINC="$(STAGING_DIR)/usr/include/efi" \
			GNUEFILIB="$(STAGING_DIR)/usr/lib" EFILIB="$(STAGING_DIR)/usr/lib" \
			EFICRT0="$(STAGING_DIR)/usr/lib" \
			OPTIMFLAGS="-Os -std=gnu11 -fno-strict-aliasing -fno-tree-loop-distribute-patterns -DGNU_EFI_3_0_COMPAT -DAsciiStrLen=RefindAsciiStrLen -DGNU_EFI_USE_MS_ABI -maccumulate-outgoing-args" || exit 1; \
	done
endef

define PLANUX_REFIND_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/refind/refind_x64.efi $(PLANUX_REFIND_DEST)/refind_x64.efi
	$(INSTALL) -d $(PLANUX_REFIND_DEST)/icons
	$(INSTALL) -m 0644 $(@D)/icons/*.png $(PLANUX_REFIND_DEST)/icons/
	sed 's/viewBox="0 0 320 192"/viewBox="0 -64 320 320"/' $(PLANUX_REFIND_MARK) | \
		$(HOST_DIR)/bin/rsvg-convert -w 128 -h 128 -o $(PLANUX_REFIND_DEST)/icons/os_planux.png
	$(HOST_DIR)/bin/rsvg-convert -o $(PLANUX_REFIND_DEST)/icons/horizon.png \
		$(BR2_EXTERNAL_PLANUX_PATH)/package/planux-refind/horizon.svg
	$(INSTALL) -d $(TARGET_DIR)/usr/share/licenses/planux-refind
	$(INSTALL) -m 0644 $(@D)/LICENSE.txt $(@D)/COPYING.txt $(@D)/CREDITS.txt \
		$(@D)/icons/README $(@D)/icons/licenses/*.txt $(TARGET_DIR)/usr/share/licenses/planux-refind/
endef

$(eval $(generic-package))

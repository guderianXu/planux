PLANUX_WINDOW_STYLE = python3 $(BR2_EXTERNAL_PLANUX_PATH)/window-style/generate.py
# AX201 on Alder/Raptor Lake uses SO + HR. Buildroot's 22000 and 6E
# selections cover Qu/QuZ + HR and SO + GF, but omit this pairing.
ifeq ($(BR2_PACKAGE_LINUX_FIRMWARE_IWLWIFI_22000),y)
LINUX_FIRMWARE_FILES += intel/iwlwifi/iwlwifi-so-a0-hr-b0-89.ucode
endif
include $(BR2_EXTERNAL_PLANUX_PATH)/tools/command-tools.mk

ifeq ($(BR2_PACKAGE_PLANUX_DESKTOP_PREVIEW),y)
include $(BR2_EXTERNAL_PLANUX_PATH)/tools/desktop-development.mk

define PLANUX_QT_WINDOW_STYLE
	$(PLANUX_WINDOW_STYLE) cpp > $(@D)/src/plugins/decorations/adwaita/planuxwindowstyle.h
endef
QT6WAYLAND_POST_PATCH_HOOKS += PLANUX_QT_WINDOW_STYLE
HOST_QT6WAYLAND_POST_PATCH_HOOKS += PLANUX_QT_WINDOW_STYLE
endif

# The renderer selects Mesa ICDs by stable names such as radeon_icd.json.
MESA3D_CONF_OPTS += -Dvulkan-manifest-per-architecture=false

include $(sort $(wildcard $(BR2_EXTERNAL_PLANUX_PATH)/package/*/*.mk))

# Standalone GTK packages can also be selected without the Plaos CMake install.
ifneq ($(BR2_PACKAGE_PLANUX_DESKTOP_PREVIEW),y)
ifneq ($(filter y,$(BR2_PACKAGE_PLANUX_CLASH_VERGE) $(BR2_PACKAGE_PLANUX_PLAFOX)),)
define PLANUX_INSTALL_APP_RUNNER
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-desktop-preview/qt-render/planux-app-run $(TARGET_DIR)/usr/libexec/planux-app-run
endef
TARGET_FINALIZE_HOOKS += PLANUX_INSTALL_APP_RUNNER
endif
endif

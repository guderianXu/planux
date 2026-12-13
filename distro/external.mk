PLANUX_WINDOW_STYLE = python3 $(BR2_EXTERNAL_PLANUX_PATH)/window-style/generate.py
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

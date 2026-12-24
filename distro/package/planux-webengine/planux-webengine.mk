# Qt for Python distributes the matching native Qt modules separately.
# No Python bindings or duplicate Qt Core/Gui libraries enter the target.
PLANUX_WEBENGINE_VERSION = 6.12.0.140
PLANUX_WEBENGINE_SITE = https://files.pythonhosted.org/packages/ce/e0/cb8b68b962afc253709ed61555d0a4f297fd6786c0e77921d2e951504210
PLANUX_WEBENGINE_SOURCE = pyside6_webengine-$(PLANUX_WEBENGINE_VERSION)-cp310-abi3-manylinux_2_34_x86_64.whl
PLANUX_WEBENGINE_ADDONS = pyside6_addons-6.12.0-cp310-abi3-manylinux_2_34_x86_64.whl
PLANUX_WEBENGINE_EXTRA_DOWNLOADS = https://files.pythonhosted.org/packages/ff/3e/0d6c5934de575286ac0699a701d4155048185035b8da0ee78d57a38bc7ef/$(PLANUX_WEBENGINE_ADDONS)
PLANUX_WEBENGINE_LICENSE = LGPL-3.0, BSD-3-Clause, Chromium third-party licenses
PLANUX_WEBENGINE_DEPENDENCIES = host-python3 qt6declarative alsa-lib dbus libnss libgbm \
	libxkbcommon udev xlib_libXcomposite xlib_libXdamage xlib_libXrandr xlib_libXtst xlib_libxkbfile

define PLANUX_WEBENGINE_EXTRACT_CMDS
	$(HOST_DIR)/bin/python3 $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-webengine/extract.py \
		$(PLANUX_WEBENGINE_DL_DIR)/$(PLANUX_WEBENGINE_SOURCE) \
		$(PLANUX_WEBENGINE_DL_DIR)/$(PLANUX_WEBENGINE_ADDONS) $(@D)/runtime
endef

define PLANUX_WEBENGINE_INSTALL_TARGET_CMDS
	$(INSTALL) -d $(TARGET_DIR)/usr/lib/plaagent-webengine
	cp -a $(@D)/runtime/. $(TARGET_DIR)/usr/lib/plaagent-webengine/
endef

$(eval $(generic-package))

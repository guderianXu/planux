# The open modules are compiled separately against the native UEFI kernel.
PLANUX_NVIDIA_PKGDIR := $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-nvidia
PLANUX_NVIDIA_VERSION := $(shell cat $(PLANUX_NVIDIA_PKGDIR)/version)
PLANUX_NVIDIA_SITE = https://developer.nvidia.com/downloads/assets/gameworks/downloads/secure/Vulkan_Beta_Drivers
PLANUX_NVIDIA_SOURCE = NVIDIA-Linux-x86_64-$(PLANUX_NVIDIA_VERSION).run
PLANUX_NVIDIA_LICENSE = NVIDIA Driver License Agreement
PLANUX_NVIDIA_LICENSE_FILES = payload/LICENSE
PLANUX_NVIDIA_REDISTRIBUTE = NO
PLANUX_NVIDIA_DEPENDENCIES = libglvnd mesa3d wayland kmod python3

define PLANUX_NVIDIA_EXTRACT_CMDS
	cd $(@D) && sh $(PLANUX_NVIDIA_DL_DIR)/$(PLANUX_NVIDIA_SOURCE) --extract-only --target $(@D)/payload
endef

define PLANUX_NVIDIA_INSTALL_TARGET_CMDS
	/usr/bin/python3 $(PLANUX_NVIDIA_PKGDIR)/install.py $(@D)/payload $(TARGET_DIR)
endef

$(eval $(generic-package))

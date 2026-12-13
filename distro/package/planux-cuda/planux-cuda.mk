# Linux x86-64 components from NVIDIA's redistrib_13.5.1.json.
PLANUX_CUDA_VERSION = 13.5.1
PLANUX_CUDA_SITE = https://developer.download.nvidia.com/compute/cuda/redist/cuda_cudart/linux-x86_64
PLANUX_CUDA_SOURCE = cuda_cudart-linux-x86_64-13.5.76-archive.tar.xz
PLANUX_CUDA_REDIST = https://developer.download.nvidia.com/compute/cuda/redist
PLANUX_CUDA_EXTRA_DOWNLOADS = \
	$(PLANUX_CUDA_REDIST)/cccl/linux-x86_64/cccl-linux-x86_64-13.3.5.0.6-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/cuda_crt/linux-x86_64/cuda_crt-linux-x86_64-13.5.79-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/cuda_cuobjdump/linux-x86_64/cuda_cuobjdump-linux-x86_64-13.5.76-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/cuda_cupti/linux-x86_64/cuda_cupti-linux-x86_64-13.5.76-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/cuda_culibos/linux-x86_64/cuda_culibos-linux-x86_64-13.5.76-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/cuda_nvcc/linux-x86_64/cuda_nvcc-linux-x86_64-13.5.79-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/cuda_nvdisasm/linux-x86_64/cuda_nvdisasm-linux-x86_64-13.5.76-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/cuda_nvrtc/linux-x86_64/cuda_nvrtc-linux-x86_64-13.5.79-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/cuda_nvtx/linux-x86_64/cuda_nvtx-linux-x86_64-13.5.76-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/cuda_tileiras/linux-x86_64/cuda_tileiras-linux-x86_64-13.5.79-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/libnvjitlink/linux-x86_64/libnvjitlink-linux-x86_64-13.5.79-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/libnvvm/linux-x86_64/libnvvm-linux-x86_64-13.5.79-archive.tar.xz \
	$(PLANUX_CUDA_REDIST)/libcublas/linux-x86_64/libcublas-linux-x86_64-13.11.0.59-archive.tar.xz
PLANUX_CUDA_LICENSE = NVIDIA CUDA Toolkit and CCCL licenses
PLANUX_CUDA_LICENSE_FILES = $(foreach archive,$(PLANUX_CUDA_ARCHIVES),payload/$(archive:.tar.xz=)/LICENSE)
PLANUX_CUDA_REDISTRIBUTE = NO
PLANUX_CUDA_DEPENDENCIES = planux-nvidia clang binutils
PLANUX_CUDA_ARCHIVES = $(PLANUX_CUDA_SOURCE) $(notdir $(PLANUX_CUDA_EXTRA_DOWNLOADS))

define PLANUX_CUDA_EXTRACT_CMDS
	set -e; for archive in $(PLANUX_CUDA_ARCHIVES); do \
		dir="$(@D)/payload/$${archive%.tar.xz}"; \
		mkdir -p "$$dir"; \
		$(TAR) -xJf "$(PLANUX_CUDA_DL_DIR)/$$archive" -C "$$dir" --strip-components=1; \
	done
endef

define PLANUX_CUDA_INSTALL_TARGET_CMDS
	/usr/bin/python3 $(PLANUX_CUDA_PKGDIR)/install.py "$(@D)/payload" "$(TARGET_DIR)" "$(PLANUX_CUDA_VERSION)"
	/usr/bin/python3 $(PLANUX_CUDA_PKGDIR)/install-host-compiler.py \
		"$(STAGING_DIR)" "$(HOST_DIR)" "$(TARGET_DIR)" "$(GNU_TARGET_NAME)" \
		"$$("$(TARGET_CC)" -print-libgcc-file-name)"
endef

$(eval $(generic-package))

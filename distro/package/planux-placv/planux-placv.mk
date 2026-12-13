################################################################################
#
# planux-placv
#
################################################################################

PLANUX_PLACV_SOURCE_REF ?= $(shell git -C "$(BR2_EXTERNAL_PLANUX_PATH)/.." rev-parse --verify :3rdparty/placv 2>/dev/null)
PLANUX_PLACV_SOURCE_DIR ?= $(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/placv
PLANUX_PLACV_VERSION := $(or $(PLANUX_PLACV_SOURCE_REF),local)
PLANUX_PLACV_SITE = $(PLANUX_PLACV_SOURCE_DIR)
PLANUX_PLACV_SITE_METHOD = local
PLANUX_PLACV_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_PLACV_CMAKE_BACKEND = ninja
PLANUX_PLACV_INSTALL_STAGING = YES
PLANUX_PLACV_CONF_OPTS = -DPLACV_WITH_CUDA=OFF -DPLACV_BUILD_TESTS=OFF \
	-DPLACV_BUILD_EXAMPLES=OFF -DPLACV_BUILD_BENCHMARKS=OFF -DCMAKE_INSTALL_LIBDIR=lib

$(eval $(cmake-package))

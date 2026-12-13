# Upstream Buildroot keeps only CTest and deletes *.cmake below /usr/share.
# Keep CMake's modules beside the target executables outside that cleanup.
CMAKE_CONF_OPTS += -DCMAKE_INSTALL_PREFIX=/opt/planux-dev
CMAKE_POST_INSTALL_TARGET_HOOKS := $(filter-out CMAKE_REMOVE_EXTRA_DATA CMAKE_INSTALL_CTEST_CFG_FILE,$(CMAKE_POST_INSTALL_TARGET_HOOKS))

# Cross builds still use the host tools. Also build matching target tools
# and export their native Qt6*Tools CMake packages for desktop developers.
PLANUX_QT_DEV_OPTS = -DQT_FORCE_BUILD_TOOLS=ON -DQT_BUILD_TOOLS_BY_DEFAULT=ON
QT6BASE_CONF_OPTS += $(PLANUX_QT_DEV_OPTS) -DFEATURE_qmake=ON
QT6DECLARATIVE_CONF_OPTS += $(PLANUX_QT_DEV_OPTS)
QT6SHADERTOOLS_CONF_OPTS += $(PLANUX_QT_DEV_OPTS)
QT6WAYLAND_CONF_OPTS += $(PLANUX_QT_DEV_OPTS)
QT6SVG_CONF_OPTS += $(PLANUX_QT_DEV_OPTS)

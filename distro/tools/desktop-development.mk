# Upstream Buildroot keeps only CTest and deletes *.cmake below /usr/share.
# Keep CMake's modules beside the target executables outside that cleanup.
CMAKE_CONF_OPTS += -DCMAKE_INSTALL_PREFIX=/opt/planux-dev
CMAKE_POST_INSTALL_TARGET_HOOKS := $(filter-out CMAKE_REMOVE_EXTRA_DATA CMAKE_INSTALL_CTEST_CFG_FILE,$(CMAKE_POST_INSTALL_TARGET_HOOKS))

# Cross builds still use the host tools. Also build matching target tools
# and export their native Qt6*Tools CMake packages for desktop developers.
PLANUX_QT_DEV_OPTS = -DQT_FORCE_BUILD_TOOLS=ON -DQT_BUILD_TOOLS_BY_DEFAULT=ON
# Plaos uses its own platform theme and portal. The optional GTK3/X11
# theme pulls host-librsvg and host-rustc into Qt Core/Network consumers.
ifeq ($(BR2_PACKAGE_PLANUX_PLAAGENT_CORE),y)
QT6BASE_DEPENDENCIES := $(filter-out libgtk3,$(QT6BASE_DEPENDENCIES))
QT6BASE_CONF_OPTS := $(subst -DFEATURE_gtk3=ON,-DFEATURE_gtk3=OFF,$(QT6BASE_CONF_OPTS))
# Keep libinput itself; only its optional GTK debug viewer needs GTK.
LIBINPUT_DEPENDENCIES := $(filter-out libgtk3,$(LIBINPUT_DEPENDENCIES))
LIBINPUT_CONF_OPTS := $(subst -Ddebug-gui=true,-Ddebug-gui=false,$(LIBINPUT_CONF_OPTS))
endif
QT6BASE_CONF_OPTS += $(PLANUX_QT_DEV_OPTS) -DFEATURE_qmake=ON
QT6DECLARATIVE_CONF_OPTS += $(PLANUX_QT_DEV_OPTS)
QT6SHADERTOOLS_CONF_OPTS += $(PLANUX_QT_DEV_OPTS)
QT6WAYLAND_CONF_OPTS += $(PLANUX_QT_DEV_OPTS)
QT6SVG_CONF_OPTS += $(PLANUX_QT_DEV_OPTS)

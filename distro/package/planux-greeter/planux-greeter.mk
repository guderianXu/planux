################################################################################
# Planux graphical login
################################################################################

PLANUX_GREETER_VERSION = 0.2
PLANUX_GREETER_SITE = $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-greeter
PLANUX_GREETER_SITE_METHOD = local
PLANUX_GREETER_SUPPORTS_IN_SOURCE_BUILD = NO
PLANUX_GREETER_CMAKE_BACKEND = ninja
PLANUX_GREETER_DEPENDENCIES = qt6base qt6declarative qt6wayland linux-pam weston
PLANUX_GREETER_CONF_OPTS = -DQT_HOST_PATH=$(HOST_DIR)

define PLANUX_GREETER_USERS
	planux-greeter -1 planux-greeter -1 * - /bin/false - Planux graphical login user
endef

$(eval $(cmake-package))

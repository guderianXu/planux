# Keep the public portal and document grants in the upstream frontend.
PLANUX_PORTAL_VERSION = 1.22.1
PLANUX_PORTAL_SITE = https://github.com/flatpak/xdg-desktop-portal/releases/download/$(PLANUX_PORTAL_VERSION)
PLANUX_PORTAL_SOURCE = xdg-desktop-portal-$(PLANUX_PORTAL_VERSION).tar.xz
PLANUX_PORTAL_LICENSE = LGPL-2.1+
PLANUX_PORTAL_LICENSE_FILES = COPYING
PLANUX_PORTAL_DEPENDENCIES = host-pkgconf host-libglib2 dbus libglib2 json-glib libfuse3 \
	gdk-pixbuf gst1-plugins-base pipewire bubblewrap
PLANUX_PORTAL_CONF_OPTS = -Dtests=disabled -Ddocumentation=disabled -Dman-pages=disabled \
	-Dgeoclue=disabled -Dgudev=disabled -Dflatpak-interfaces=disabled -Dsystemd=disabled
# The helper path is compiled into both validators. Never embed a host path.
PLANUX_PORTAL_MESON_EXTRA_BINARIES = bwrap='/usr/bin/bwrap'

$(eval $(meson-package))

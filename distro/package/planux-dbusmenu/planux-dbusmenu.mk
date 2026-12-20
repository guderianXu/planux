################################################################################
#
# planux-dbusmenu
#
################################################################################

PLANUX_DBUSMENU_VERSION = 18.10.20180917~bzr492+repack1
PLANUX_DBUSMENU_SOURCE = libdbusmenu_$(PLANUX_DBUSMENU_VERSION).orig.tar.xz
PLANUX_DBUSMENU_SITE = https://deb.debian.org/debian/pool/main/libd/libdbusmenu
PLANUX_DBUSMENU_LICENSE = LGPL-2.1 or LGPL-3.0
PLANUX_DBUSMENU_LICENSE_FILES = COPYING.2.1 COPYING COPYING-GPL3
PLANUX_DBUSMENU_DEPENDENCIES = host-intltool host-libglib2 host-libxslt host-pkgconf libgtk3
PLANUX_DBUSMENU_AUTORECONF = YES
PLANUX_DBUSMENU_CONF_ENV = CFLAGS="$(TARGET_CFLAGS) -std=gnu17"
PLANUX_DBUSMENU_CONF_OPTS = --enable-gtk --with-gtk=3 --disable-tests \
	--disable-dumper --disable-vala --disable-introspection --disable-gtk-doc

# The release expects gtk-doc.make and defines HAVE_VALGRIND only with tests enabled.
define PLANUX_DBUSMENU_PREPARE_AUTOTOOLS
	echo 'EXTRA_DIST =' > $(@D)/gtk-doc.make
	$(SED) '/^AM_CONDITIONAL(\[HAVE_VALGRIND\]/d; /^AC_SUBST(DBUSMENUTESTS_CFLAGS)/i AM_CONDITIONAL([HAVE_VALGRIND], [false])' $(@D)/configure.ac
endef
PLANUX_DBUSMENU_POST_PATCH_HOOKS += PLANUX_DBUSMENU_PREPARE_AUTOTOOLS

define PLANUX_DBUSMENU_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/libdbusmenu-glib
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/libdbusmenu-gtk
endef

define PLANUX_DBUSMENU_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/libdbusmenu-glib/.libs/libdbusmenu-glib.so.4 $(TARGET_DIR)/usr/lib/libdbusmenu-glib.so.4
	$(INSTALL) -D -m 0755 $(@D)/libdbusmenu-gtk/.libs/libdbusmenu-gtk3.so.4 $(TARGET_DIR)/usr/lib/libdbusmenu-gtk3.so.4
endef

$(eval $(autotools-package))

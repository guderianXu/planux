################################################################################
#
# planux-vterm
#
################################################################################

PLANUX_VTERM_VERSION = 0.3.3
PLANUX_VTERM_SOURCE = libvterm-$(PLANUX_VTERM_VERSION).tar.gz
PLANUX_VTERM_SITE = https://www.leonerd.org.uk/code/libvterm
PLANUX_VTERM_DEPENDENCIES = host-libtool
PLANUX_VTERM_LICENSE = MIT
PLANUX_VTERM_LICENSE_FILES = LICENSE
PLANUX_VTERM_INSTALL_STAGING = YES
PLANUX_VTERM_INSTALL_TARGET = NO

define PLANUX_VTERM_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) CC="$(TARGET_CC)" \
		CFLAGS="$(TARGET_CFLAGS)" LDFLAGS="$(TARGET_LDFLAGS)" \
		LIBTOOL="$(HOST_DIR)/bin/libtool" \
		$(patsubst $(@D)/%.c,%.lo,$(wildcard $(@D)/src/*.c))
	$(TARGET_AR) rcs $(@D)/libvterm.a $(@D)/src/.libs/*.o
endef

define PLANUX_VTERM_INSTALL_STAGING_CMDS
	$(INSTALL) -D -m 0644 $(@D)/libvterm.a $(STAGING_DIR)/usr/lib/libvterm.a
	$(INSTALL) -D -m 0644 $(@D)/include/vterm.h $(STAGING_DIR)/usr/include/vterm.h
	$(INSTALL) -D -m 0644 $(@D)/include/vterm_keycodes.h $(STAGING_DIR)/usr/include/vterm_keycodes.h
endef

$(eval $(generic-package))

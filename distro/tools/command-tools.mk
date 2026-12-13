ifeq ($(BR2_PACKAGE_COREUTILS),y)
ifeq ($(BR2_PACKAGE_COREUTILS_INDIVIDUAL_BINARIES),y)
$(error Planux command dispatch requires the single-binary build of GNU coreutils)
endif
COREUTILS_CONF_OPTS := $(filter-out --enable-install-program=%,$(COREUTILS_CONF_OPTS)) --enable-install-program=hostname
COREUTILS_BIN_PROGS := $(filter-out kill uptime,$(COREUTILS_BIN_PROGS))
ifeq ($(BR2_PACKAGE_PLANUX_BASE),y)
PLANUX_NATIVE_PROGRAMS = cat cp echo false ls mkdir printf pwd rm sleep touch true uname
COREUTILS_BIN_PROGS := $(filter-out $(PLANUX_NATIVE_PROGRAMS),$(COREUTILS_BIN_PROGS))
define PLANUX_KEEP_NATIVE_PROGRAMS
	rm -f $(addprefix $(TARGET_DIR)/usr/bin/,$(PLANUX_NATIVE_PROGRAMS))
endef
COREUTILS_POST_INSTALL_TARGET_HOOKS += PLANUX_KEEP_NATIVE_PROGRAMS
endif
endif

ifeq ($(BR2_PACKAGE_P7ZIP_7ZA),y)
define PLANUX_INSTALL_7Z
	ln -sf 7za $(TARGET_DIR)/usr/bin/7z
endef
P7ZIP_POST_INSTALL_TARGET_HOOKS += PLANUX_INSTALL_7Z
endif

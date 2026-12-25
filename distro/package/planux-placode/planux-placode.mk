################################################################################
#
# planux-placode
#
################################################################################

PLANUX_PLACODE_SOURCE_REF ?= $(shell env -u GIT_DIR git -C "$(BR2_EXTERNAL_PLANUX_PATH)/.." rev-parse --verify :3rdparty/placode 2>/dev/null)
PLANUX_PLACODE_SOURCE_DIR = $(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/placode
PLANUX_PLACODE_VERSION := $(or $(PLANUX_PLACODE_SOURCE_REF),local)

# Only the host tools come from npm. The editor and its assets are in the submodule.
PLANUX_PLACODE_SITE = https://registry.npmjs.org/node-linux-x64/-
PLANUX_PLACODE_SOURCE = node-linux-x64-24.22.1.tgz
PLANUX_PLACODE_PNPM = pnpm-12.16.0.tgz
PLANUX_PLACODE_PNPM_EXE = exe.linux-x64-12.16.0.tgz
PLANUX_PLACODE_EXTRA_DOWNLOADS = \
	https://registry.npmjs.org/pnpm/-/$(PLANUX_PLACODE_PNPM) \
	https://registry.npmjs.org/@pnpm/exe.linux-x64/-/$(PLANUX_PLACODE_PNPM_EXE)
PLANUX_PLACODE_LICENSE = MIT, CC-BY-SA-4.0 (file icons), various (bundled dependencies)
PLANUX_PLACODE_LICENSE_FILES = source/LICENSE.txt source/ThirdPartyNotices.txt \
	source/extensions/vscode-language-pack-zh-hans/LICENSE.md \
	source/extensions/vscode-icons/LICENSE.txt source/extensions/vscode-icons/CC-BY-SA-4.0.txt
PLANUX_PLACODE_DEPENDENCIES = alsa-lib cups dash dbus libgtk3 libnss libsecret libxkbcommon \
	libgbm udev wayland xlib_libXcomposite xlib_libXdamage xlib_libxkbfile
PLANUX_PLACODE_ROOT = $(TARGET_DIR)/usr/lib/placode

# Keep the upstream sibling output directory and host tooling inside this package.
define PLANUX_PLACODE_EXTRACT_CMDS
	$(INSTALL) -d $(@D)/source $(@D)/tools/bin $(@D)/tools/pnpm
	# Export the pinned commit, excluding local build outputs and uncommitted edits.
	env -u GIT_DIR git -C "$(PLANUX_PLACODE_SOURCE_DIR)" archive --output="$(@D)/placode.tar" $(PLANUX_PLACODE_SOURCE_REF)
	$(TAR) -xf $(@D)/placode.tar -C $(@D)/source
	# Restrict the conversion to the Linux desktop integration. Keep Apple's OS checks.
	$(SED) 's/MacOSLinux/Plaos/g;s/MACOS_LINUX_GLOBAL_MENU/PLAOS_GLOBAL_MENU/g' \
		$(addprefix $(@D)/source/src/,mainImpl.ts vs/base/common/desktopEnvironmentInfo.ts \
		vs/platform/window/common/window.ts vs/code/electron-main/main.ts \
		vs/workbench/electron-browser/desktop.contribution.ts)
	rm -f $(@D)/placode.tar
	$(TAR) -xzf $(PLANUX_PLACODE_DL_DIR)/$(PLANUX_PLACODE_SOURCE) -C $(@D)/tools --strip-components=1 package/bin/node
	$(TAR) -xzf $(PLANUX_PLACODE_DL_DIR)/$(PLANUX_PLACODE_PNPM) -C $(@D)/tools/pnpm --strip-components=1
	$(TAR) -xzf $(PLANUX_PLACODE_DL_DIR)/$(PLANUX_PLACODE_PNPM_EXE) -C $(@D)/tools/pnpm --strip-components=1 package/pnpm
	ln -sfn ../pnpm/pnpm $(@D)/tools/bin/pnpm
endef

# Native addons use Electron's headers on the x86-64 Linux host. Keep the
# Buildroot cross compiler, staging pkg-config and make jobserver out of pnpm.
PLANUX_PLACODE_ENV = env -u GIT_DIR -u MAKEFLAGS -u MFLAGS \
	PATH="$(@D)/tools/bin:/usr/local/bin:/usr/bin:/bin" \
	BUILD_SOURCEVERSION=$(PLANUX_PLACODE_SOURCE_REF) VSCODE_QUALITY=stable \
	NODE_USE_ENV_PROXY=1 PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1 FOUNDRY_LOCAL_SKIP_INSTALL=1 \
	npm_config_jobs=$(PARALLEL_JOBS)

define PLANUX_PLACODE_BUILD_CMDS
	cd $(@D)/source && $(PLANUX_PLACODE_ENV) pnpm install --frozen-lockfile
	cd $(@D)/source && $(PLANUX_PLACODE_ENV) CI=1 pnpm run gulp vscode-linux-x64-min
endef

define PLANUX_PLACODE_INSTALL_TARGET_CMDS
	$(INSTALL) -d $(PLANUX_PLACODE_ROOT)
	cp -a $(@D)/VSCode-linux-x64/. $(PLANUX_PLACODE_ROOT)/
	$(INSTALL) -m 0644 $(PLANUX_PLACODE_PKGDIR)/plaos-menu.mjs $(PLANUX_PLACODE_ROOT)/resources/app/out/
	$(SED) '1i import "./plaos-menu.mjs";' $(PLANUX_PLACODE_ROOT)/resources/app/out/main.js
	$(if $(filter y,$(BR2_PACKAGE_PLANUX_PLAAGENT_DESKTOP)),$(INSTALL) -d $(PLANUX_PLACODE_ROOT)/resources/app/extensions/plaagent && \
		$(INSTALL) -m 0644 $(PLANUX_PLACODE_PKGDIR)/plaagent/package.json $(PLANUX_PLACODE_PKGDIR)/plaagent/extension.js $(PLANUX_PLACODE_ROOT)/resources/app/extensions/plaagent/)
	$(INSTALL) -D -m 0755 $(PLANUX_PLACODE_PKGDIR)/placode $(TARGET_DIR)/usr/bin/placode
	$(INSTALL) -D -m 0644 $(PLANUX_PLACODE_PKGDIR)/placode.desktop $(TARGET_DIR)/usr/share/applications/placode.desktop
	$(INSTALL) -D -m 0644 $(@D)/source/resources/linux/code.png $(TARGET_DIR)/usr/share/pixmaps/placode.png
endef

$(eval $(generic-package))

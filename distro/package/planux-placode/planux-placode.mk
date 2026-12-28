################################################################################
#
# planux-placode
#
################################################################################

PLANUX_PLACODE_SOURCE_REF ?= $(shell env -u GIT_DIR git -C "$(BR2_EXTERNAL_PLANUX_PATH)/.." rev-parse --verify :3rdparty/placode 2>/dev/null)
PLANUX_PLACODE_SOURCE_DIR = $(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/placode
PLANUX_PLACODE_VERSION := $(or $(PLANUX_PLACODE_SOURCE_REF),local)

# Node is also installed privately for the workbench and its native modules.
PLANUX_PLACODE_SITE = https://registry.npmjs.org/node-linux-x64/-
PLANUX_PLACODE_SOURCE = node-linux-x64-24.22.1.tgz
PLANUX_PLACODE_PNPM = pnpm-12.16.0.tgz
PLANUX_PLACODE_PNPM_EXE = exe.linux-x64-12.16.0.tgz
PLANUX_PLACODE_DEBUGGER = ms-vscode.js-debug.1.140.1.vsix
PLANUX_PLACODE_EXTRA_DOWNLOADS = \
	https://github.com/microsoft/vscode-js-debug/releases/download/v1.140.1/$(PLANUX_PLACODE_DEBUGGER) \
	https://registry.npmjs.org/pnpm/-/$(PLANUX_PLACODE_PNPM) \
	https://registry.npmjs.org/@pnpm/exe.linux-x64/-/$(PLANUX_PLACODE_PNPM_EXE)
PLANUX_PLACODE_LICENSE = MIT, CC-BY-SA-4.0 (file icons), various (bundled dependencies)
PLANUX_PLACODE_LICENSE_FILES = source/LICENSE.txt source/ThirdPartyNotices.txt source/qt/office/NOTICE.md \
	source/extensions/vscode-language-pack-zh-hans/LICENSE.md \
	source/extensions/vscode-icons/LICENSE.txt source/extensions/vscode-icons/CC-BY-SA-4.0.txt
PLANUX_PLACODE_DEPENDENCIES = host-cmake host-ninja qt6base qt6declarative planux-webengine libsecret dash
PLANUX_PLACODE_ROOT = $(TARGET_DIR)/usr/libexec/placode-qt
PLANUX_PLACODE_QT = $(@D)/source/remote/.build/qt
PLANUX_WEBENGINE_HEADERS ?= $(STAGING_DIR)/usr/include/qt6

define PLANUX_PLACODE_EXTRACT_CMDS
	$(INSTALL) -d $(@D)/source $(@D)/tools/bin $(@D)/tools/pnpm
	# Export the pinned commit, excluding local build outputs and uncommitted edits.
	env -u GIT_DIR git -C "$(PLANUX_PLACODE_SOURCE_DIR)" archive --output="$(@D)/placode.tar" $(PLANUX_PLACODE_SOURCE_REF)
	$(TAR) -xf $(@D)/placode.tar -C $(@D)/source
	rm -f $(@D)/placode.tar
	$(TAR) -xzf $(PLANUX_PLACODE_DL_DIR)/$(PLANUX_PLACODE_SOURCE) -C $(@D)/tools --strip-components=1 package/bin/node
	$(TAR) -xzf $(PLANUX_PLACODE_DL_DIR)/$(PLANUX_PLACODE_PNPM) -C $(@D)/tools/pnpm --strip-components=1
	$(TAR) -xzf $(PLANUX_PLACODE_DL_DIR)/$(PLANUX_PLACODE_PNPM_EXE) -C $(@D)/tools/pnpm --strip-components=1 package/pnpm
	ln -sfn ../pnpm/pnpm $(@D)/tools/bin/pnpm
endef

# Build native addons against the bundled Node on the x86-64 Linux host. Keep the
# Buildroot cross compiler, staging pkg-config and make jobserver out of pnpm.
PLANUX_PLACODE_ENV = env -u GIT_DIR -u MAKEFLAGS -u MFLAGS \
	PATH="$(@D)/tools/bin:/usr/local/bin:/usr/bin:/bin" \
	BUILD_SOURCEVERSION=$(PLANUX_PLACODE_SOURCE_REF) VSCODE_QUALITY=stable \
	NODE_USE_ENV_PROXY=1 PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1 FOUNDRY_LOCAL_SKIP_INSTALL=1 \
	npm_config_jobs=$(PARALLEL_JOBS)

define PLANUX_PLACODE_BUILD_CMDS
	test -r "$(PLANUX_WEBENGINE_HEADERS)/QtWebEngineQuick/QQuickWebEngineProfile" || \
		{ echo "Set PLANUX_WEBENGINE_HEADERS to the matching Qt WebEngine SDK include directory"; exit 1; }
	$(INSTALL) -D -m 0644 $(PLANUX_PLACODE_DL_DIR)/$(PLANUX_PLACODE_DEBUGGER) $(@D)/source/.build/$(PLANUX_PLACODE_DEBUGGER)
	cd $(@D)/source && $(PLANUX_PLACODE_ENV) pnpm --filter code-oss-dev --filter vscode-extensions \
		--filter git --filter git-base --filter merge-conflict --filter configuration-editing \
		--filter search-result --filter references-view --filter typescript-language-features \
		--filter json-language-features --filter vscode-json-languageserver --filter css-language-features \
		--filter vscode-css-languageserver --filter html-language-features --filter vscode-html-languageserver \
		--filter debug-server-ready install --frozen-lockfile --ignore-scripts
	cd $(@D)/source && $(PLANUX_PLACODE_ENV) pnpm --dir build install --frozen-lockfile --ignore-scripts
	cd $(@D)/source && $(PLANUX_PLACODE_ENV) pnpm --dir remote --filter vscode-reh --prod install --frozen-lockfile
	cd $(@D)/source/qt/office && $(PLANUX_PLACODE_ENV) pnpm install --frozen-lockfile --ignore-scripts
	cd $(@D)/source && $(PLANUX_PLACODE_ENV) node qt/build.mjs
	$(TARGET_MAKE_ENV) $(HOST_DIR)/bin/cmake -G Ninja -S $(@D)/source/qt -B $(PLANUX_PLACODE_QT) \
		-DCMAKE_TOOLCHAIN_FILE=$(HOST_DIR)/share/buildroot/toolchainfile.cmake \
		-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DQT_HOST_PATH=$(HOST_DIR) \
		-DPLANUX_QT_COMMON_DIR=$(BR2_EXTERNAL_PLANUX_PATH)/qt-common \
		-DPLACODE_WEBENGINE_HEADERS="$(PLANUX_WEBENGINE_HEADERS)" \
		-DCMAKE_EXE_LINKER_FLAGS="-Wl,-rpath-link,$(TARGET_DIR)/usr/lib/plaagent-webengine/lib" \
		-DPLACODE_WEBENGINE_LIBDIR=$(TARGET_DIR)/usr/lib/plaagent-webengine/lib
	$(TARGET_MAKE_ENV) $(HOST_DIR)/bin/cmake --build $(PLANUX_PLACODE_QT) --parallel $(PARALLEL_JOBS)
endef

define PLANUX_PLACODE_INSTALL_TARGET_CMDS
	DESTDIR=$(TARGET_DIR) $(HOST_DIR)/bin/cmake --install $(PLANUX_PLACODE_QT)
	$(INSTALL) -m 0755 $(@D)/tools/bin/node $(PLANUX_PLACODE_ROOT)/node
	# The universal npm package also carries incompatible ELF, Mach-O and PE files.
	for bins in $(PLANUX_PLACODE_ROOT)/node_modules/.pnpm/@vscode+ripgrep-universal@*/node_modules/@vscode/ripgrep-universal/bin; do \
		test -x "$$bins/linux-x64/rg" || exit 1; \
		find "$$bins" -mindepth 1 -maxdepth 1 -type d ! -name linux-x64 -exec rm -rf -- {} +; \
	done
	# Incremental upgrades must not ship the previous Electron runtime.
	$(RM) -r $(TARGET_DIR)/usr/lib/placode
endef

$(eval $(generic-package))

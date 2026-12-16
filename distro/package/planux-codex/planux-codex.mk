################################################################################
#
# planux-codex
#
################################################################################

PLANUX_CODEX_VERSION = 0.177.3
# Keep Buildroot's verified extra downloads. SITE_METHOD=local would bypass
# the download and extract steps, including the V8 and voice setup below.
PLANUX_CODEX_SOURCE =
PLANUX_CODEX_CHECKOUT = $(BR2_EXTERNAL_PLANUX_PATH)/../3rdparty/plaagent/3rdparty/codex
PLANUX_CODEX_DL_SUBDIR = planux-codex-$(PLANUX_CODEX_VERSION)
PLANUX_CODEX_LICENSE = Apache-2.0, LGPL-2.0+ (bubblewrap), various (voice runtime)
PLANUX_CODEX_LICENSE_FILES = LICENSE codex-rs/vendor/bubblewrap/COPYING codex-resources/voice/NOTICE.md
PLANUX_CODEX_DEPENDENCIES = dash host-pkgconf libcap openssl ripgrep
PLANUX_CODEX_PKGDIR := $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-codex
PLANUX_CODEX_ROOT = $(TARGET_DIR)/usr/lib/planux-codex

# Match the V8 fork in Cargo.lock and the GNU artifacts from the same release.
PLANUX_CODEX_V8_REV = 90a65f887a0c0f048f3784afbcb320b373c8a2e0
PLANUX_CODEX_V8_SITE = https://github.com/openai/codex/releases/download/rusty-v8-v152.2.0
PLANUX_CODEX_V8_LIB = librusty_v8_ptrcomp_sandbox_release_$(RUSTC_TARGET_NAME).a.gz
PLANUX_CODEX_V8_BINDING = src_binding_ptrcomp_sandbox_release_$(RUSTC_TARGET_NAME).rs
PLANUX_CODEX_VOICE = codex-$(PLANUX_CODEX_VERSION)-linux-x64.tgz
PLANUX_CODEX_EXTRA_DOWNLOADS = \
	https://github.com/openai-oss-forks/rusty_v8/archive/$(PLANUX_CODEX_V8_REV).tar.gz \
	$(PLANUX_CODEX_V8_SITE)/$(PLANUX_CODEX_V8_LIB) \
	$(PLANUX_CODEX_V8_SITE)/$(PLANUX_CODEX_V8_BINDING) \
	https://registry.npmjs.org/@openai/codex/-/$(PLANUX_CODEX_VOICE)

define PLANUX_CODEX_EXTRACT_CMDS
	$(if $(PLANUX_CODEX_SNAPSHOT),,bash "$(PLANUX_CODEX_PKGDIR)/snapshot.sh" "$(PLANUX_CODEX_CHECKOUT)" "$(@D)/source.tar")
	$(TAR) -xf "$(or $(PLANUX_CODEX_SNAPSHOT),$(@D)/source.tar)" -C "$(@D)"
	version=$$(python3 -c 'import tomllib,sys; print(tomllib.load(sys.stdin.buffer)["workspace"]["package"]["version"])' \
		< "$(@D)/codex-rs/Cargo.toml") && test "$$version" = "$(PLANUX_CODEX_VERSION)" || \
		{ echo "Codex checkout $$version does not match Planux $(PLANUX_CODEX_VERSION)" >&2; exit 1; }
endef

# The prebuilt V8 library needs only the Rust bindings, not Chromium's submodules.
# Only the separately built GNU voice runtime comes from the npm distribution.
define PLANUX_CODEX_PREPARE_SOURCES
	# The tag updates Cargo.toml but leaves workspace crates at 0.0.0 in Cargo.lock.
	sed -i 's/^version = "0\.0\.0"$$/version = "$(PLANUX_CODEX_VERSION)"/' $(@D)/codex-rs/Cargo.lock
	$(INSTALL) -d $(@D)/codex-rs/v8-source/v8
	$(TAR) -xzf $(PLANUX_CODEX_DL_DIR)/$(PLANUX_CODEX_V8_REV).tar.gz \
		-C $(@D)/codex-rs/v8-source/v8 --strip-components=1
	echo '{"files":{},"package":null}' > $(@D)/codex-rs/v8-source/v8/.cargo-checksum.json
	printf '%s\n' '' '[source.rusty-v8]' 'git = "https://github.com/openai-oss-forks/rusty_v8.git"' \
		'rev = "$(PLANUX_CODEX_V8_REV)"' 'replace-with = "v8-source"' \
		'[source.v8-source]' 'directory = "v8-source"' >> $(@D)/codex-rs/.cargo/config.toml
	$(TAR) -xzf $(PLANUX_CODEX_DL_DIR)/$(PLANUX_CODEX_VOICE) -C $(@D) \
		--strip-components=3 --wildcards 'package/vendor/*/codex-resources/voice/*'
endef
PLANUX_CODEX_POST_EXTRACT_HOOKS += PLANUX_CODEX_PREPARE_SOURCES

define PLANUX_CODEX_BUILD_CMDS
	cd $(@D)/codex-rs && $(TARGET_MAKE_ENV) env -u GIT_DIR $(PKG_CARGO_ENV) \
		CC_x86_64_unknown_linux_gnu="$(TARGET_CC)" CXX_x86_64_unknown_linux_gnu="$(TARGET_CXX)" \
		AR_x86_64_unknown_linux_gnu="$(TARGET_AR)" PKG_CONFIG_ALLOW_CROSS=1 \
		PKG_CONFIG_x86_64_unknown_linux_gnu="$(PKG_CONFIG_HOST_BINARY)" \
		RUSTY_V8_ARCHIVE="$(PLANUX_CODEX_DL_DIR)/$(PLANUX_CODEX_V8_LIB)" \
		RUSTY_V8_SRC_BINDING_PATH="$(PLANUX_CODEX_DL_DIR)/$(PLANUX_CODEX_V8_BINDING)" \
		bash $(PLANUX_CODEX_PKGDIR)/build.sh $(PARALLEL_JOBS) "$(TARGET_CROSS)strip"
endef

define PLANUX_CODEX_INSTALL_TARGET_CMDS
	$(INSTALL) -d $(PLANUX_CODEX_ROOT)/bin $(PLANUX_CODEX_ROOT)/codex-path
	$(INSTALL) -m 0755 $(addprefix $(@D)/codex-rs/target/$(RUSTC_TARGET_NAME)/release/,\
		codex codex-exec-server codex-code-mode-host) $(PLANUX_CODEX_ROOT)/bin/
	cp -a $(@D)/codex-resources $(@D)/codex-package.json $(PLANUX_CODEX_ROOT)/
	ln -sfn /usr/bin/rg $(PLANUX_CODEX_ROOT)/codex-path/rg
	ln -sfn /bin/dash $(PLANUX_CODEX_ROOT)/sh
	$(INSTALL) -D -m 0755 $(PLANUX_CODEX_PKGDIR)/codex $(TARGET_DIR)/usr/bin/codex
endef

$(eval $(generic-package))

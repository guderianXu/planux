PLANUX_REMOTE_DESKTOP_VERSION = 1
PLANUX_REMOTE_DESKTOP_SITE = $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-remote-desktop
PLANUX_REMOTE_DESKTOP_SITE_METHOD = local
PLANUX_REMOTE_DESKTOP_DEPENDENCIES = host-pkgconf planux-desktop-preview planux-freerdp3 \
	openssl python3 qt6base qt6declarative libxkbcommon linux-pam
ifeq ($(BR2_PACKAGE_PULSEAUDIO),y)
PLANUX_REMOTE_DESKTOP_DEPENDENCIES += pulseaudio
endif
ifeq ($(BR2_PACKAGE_LIBOPENH264),y)
PLANUX_REMOTE_DESKTOP_DEPENDENCIES += libopenh264 ffmpeg
PLANUX_REMOTE_DESKTOP_AVC = -DPLANUX_RDP_AVC `$(PKG_CONFIG_HOST_BINARY) --cflags --libs openh264 libswscale libavutil`
ifeq ($(BR2_PACKAGE_INTEL_MEDIADRIVER),y)
PLANUX_REMOTE_DESKTOP_DEPENDENCIES += intel-mediadriver libva
PLANUX_REMOTE_DESKTOP_AVC += -DPLANUX_RDP_INTEL `$(PKG_CONFIG_HOST_BINARY) --cflags --libs libva libavcodec`
endif
endif

define PLANUX_REMOTE_DESKTOP_USERS
	planuxrdp -1 planuxrdp -1 ! - /bin/false - Planux RDP worker
endef

define PLANUX_REMOTE_DESKTOP_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu11 -fPIC -shared $(@D)/pam-planux-rdp.c $(TARGET_LDFLAGS) \
		`$(PKG_CONFIG_HOST_BINARY) --cflags --libs winpr3` -lpam -o $(@D)/pam_planux_rdp.so
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu11 $(@D)/system-auth.c $(TARGET_LDFLAGS) \
		`$(PKG_CONFIG_HOST_BINARY) --cflags --libs winpr3` -lpam -o $(@D)/planux-rdp-auth
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu11 $(@D)/peer.c $(TARGET_LDFLAGS) \
		`$(PKG_CONFIG_HOST_BINARY) --cflags --libs freerdp-server3 freerdp3 winpr3 libcrypto` \
		$(PLANUX_REMOTE_DESKTOP_AVC) -pthread -o $(@D)/planux-rdp-peer
	$(TARGET_CC) $(TARGET_CFLAGS) -shared -fPIC $(@D)/session-policy.c $(TARGET_LDFLAGS) \
		-o $(@D)/planux-remote-policy.so
	$(TARGET_CXX) $(TARGET_CXXFLAGS) -std=c++17 -shared -fPIC $(@D)/display.cpp $(TARGET_LDFLAGS) \
		`$(PKG_CONFIG_HOST_BINARY) --cflags --libs Qt6Quick Qt6Network xkbcommon` \
		-o $(@D)/planux-remote-display.so
endef

define PLANUX_REMOTE_DESKTOP_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/pam_planux_rdp.so $(TARGET_DIR)/usr/lib/security/pam_planux_rdp.so
	$(INSTALL) -D -m 0644 $(@D)/planux-rdp.pam $(TARGET_DIR)/etc/pam.d/planux-rdp
	$(INSTALL) -D -m 0700 $(@D)/planux-rdp-auth $(TARGET_DIR)/usr/libexec/planux-rdp-auth
	$(INSTALL) -D -m 0755 $(@D)/broker.py $(TARGET_DIR)/usr/libexec/planux-rdp-broker
	$(INSTALL) -m 0755 $(@D)/planux-rdp-peer $(@D)/planux-remote-shell $(@D)/planux-rdp-audio $(@D)/planux-rdp-mic $(@D)/planux-rdp-files \
		$(@D)/planux-remote-policy.so $(@D)/planux-remote-display.so $(TARGET_DIR)/usr/libexec/
	ln -sf ../bin/plaos-desktop-compositor $(TARGET_DIR)/usr/libexec/planux-remote-compositor
endef

$(eval $(generic-package))

RELOGIO_VERSION = 1.0
RELOGIO_SITE = $(BR2_EXTERNAL_AINOL_PATH)/package/relogio/src
RELOGIO_SITE_METHOD = local
RELOGIO_LICENSE = GPL-3.0+
RELOGIO_DEPENDENCIES = xlib_libX11 cairo
define RELOGIO_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/relogio $(@D)/relogio.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo cairo-xlib x11) -lm $(TARGET_LDFLAGS)
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -o $(@D)/despertador $(@D)/despertador.c $(TARGET_LDFLAGS)
endef
define RELOGIO_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/relogio $(TARGET_DIR)/usr/bin/relogio
	$(INSTALL) -D -m 0755 $(@D)/despertador $(TARGET_DIR)/usr/bin/despertador
	$(INSTALL) -D -m 0644 $(@D)/alarme.wav $(TARGET_DIR)/usr/share/estacao/alarme.wav
endef
$(eval $(generic-package))

GALLA_DISPLAY_VERSION = 2.0
GALLA_DISPLAY_SITE = $(BR2_EXTERNAL_GALLA_PATH)/package/galla/galla-display/src
GALLA_DISPLAY_SITE_METHOD = local

define GALLA_DISPLAY_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -O2 -I$(BR2_EXTERNAL_GALLA_PATH)/package/galla/galla-ui/src $(TARGET_LDFLAGS) \
		-o $(@D)/galla-display $(@D)/galla-display.c -lm
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -o $(@D)/galla-watchdog $(@D)/galla-watchdog.c
endef

define GALLA_DISPLAY_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/galla-display  $(TARGET_DIR)/usr/bin/galla-display
	$(INSTALL) -D -m 0755 $(@D)/galla-watchdog $(TARGET_DIR)/usr/bin/galla-watchdog
endef

$(eval $(generic-package))

GALLA_POWER_VERSION = 1.0
GALLA_POWER_SITE = $(BR2_EXTERNAL_GALLA_PATH)/package/galla/galla-power/src
GALLA_POWER_SITE_METHOD = local

define GALLA_POWER_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -O2 -Wall $(TARGET_LDFLAGS) -o $(@D)/galla-power $(@D)/galla-power.c
endef

define GALLA_POWER_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/galla-power $(TARGET_DIR)/usr/bin/galla-power
endef

$(eval $(generic-package))

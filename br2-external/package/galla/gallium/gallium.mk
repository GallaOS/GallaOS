# Gallium Loader lives in its own repository (GallaOS-Gallium); Buildroot clones it. alsa-lib is listed so SDL2 is built with ALSA; zlib decodes the side-menu overlay PNGs.
GALLIUM_VERSION = main
GALLIUM_SITE = https://github.com/GallaOS/GallaOS-Gallium.git
GALLIUM_SITE_METHOD = git
GALLIUM_LICENSE_FILES = LICENSE
GALLIUM_DEPENDENCIES = sdl2 alsa-lib zlib

define GALLIUM_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -O2 -ffunction-sections -fdata-sections $$($(STAGING_DIR)/usr/bin/sdl2-config --cflags) -I$(@D)/include -o $(@D)/gallium $(@D)/src/gallium.c $$($(STAGING_DIR)/usr/bin/sdl2-config --libs) -ldl -lm -lz -Wl,--gc-sections $(TARGET_LDFLAGS)
endef

define GALLIUM_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/gallium $(TARGET_DIR)/usr/bin/gallium
endef

$(eval $(generic-package))

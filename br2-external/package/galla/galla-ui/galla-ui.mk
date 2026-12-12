# The launcher is maintained in the standalone GallaOS-Frontend repository and fetched from GitHub.
# (A "local" site pointing at ../../GallaOS-Frontend-main only works on a developer machine and
# breaks CI, where that folder does not exist.)
GALLA_UI_VERSION = main
GALLA_UI_SITE = https://github.com/GallaOS/GallaOS-Frontend.git
GALLA_UI_SITE_METHOD = git
GALLA_UI_LICENSE_FILES = LICENSE
GALLA_UI_DEPENDENCIES = sdl2 sdl2_image

# The font header is also consumed by the display and game-menu packages.
# Keep that shared interface in the GallaOS tree while the launcher itself
# is fetched and built from the standalone frontend repository.
define GALLA_UI_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -O2 -ffunction-sections -fdata-sections $$($(STAGING_DIR)/usr/bin/sdl2-config --cflags) $(if $(GALLA_VERSION),-DGALLA_VERSION='"$(GALLA_VERSION)"') -I$(@D)/src -o $(@D)/galla-ui $(@D)/src/galla-ui.c $$($(STAGING_DIR)/usr/bin/sdl2-config --libs) -lSDL2_image -lm -lpthread -Wl,--gc-sections $(TARGET_LDFLAGS)
endef

define GALLA_UI_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/galla-ui $(TARGET_DIR)/usr/bin/galla-ui
endef

$(eval $(generic-package))

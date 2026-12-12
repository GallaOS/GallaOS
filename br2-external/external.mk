include $(sort $(wildcard $(BR2_EXTERNAL_GALLA_PATH)/package/*/*/*.mk) $(wildcard $(BR2_EXTERNAL_GALLA_PATH)/package/*/*/*/*.mk))

# Shared recipe for libretro cores (package/emulators/libretro/galla-core-*). $(1) = makefile name (default Makefile), $(2) = optional extra
# compiler flags appended after Buildroot's (e.g. -O3, which then wins over its -O2). Defined here rather
# than in a package .mk because Buildroot names a package after the directory of
# the .mk that calls generic-package, so such files must stay self-contained.
define GALLA_LIBRETRO_BUILD
	$(TARGET_MAKE_ENV) \
		CFLAGS="$(TARGET_CFLAGS) $(2)" CXXFLAGS="$(TARGET_CXXFLAGS) $(2)" LDFLAGS="$(TARGET_LDFLAGS)" \
		$(MAKE) -C $(@D) -f $(or $(1),Makefile) platform=unix CC="$(TARGET_CC)" CXX="$(TARGET_CXX)"
endef

# $(1) = core file name, e.g. gambatte_libretro.so
define GALLA_LIBRETRO_INSTALL
	$(INSTALL) -D -m 0755 $(@D)/$(1) $(TARGET_DIR)/usr/lib/libretro/$(1)
endef

# Overlay files lose their executable bit when the repo is shipped as a zip
# (or committed from a filesystem without modes), which makes rcS and init fail
# with "Permission denied". Buildroot runs TARGET_FINALIZE_HOOKS *before* it
# rsyncs BR2_ROOTFS_OVERLAY into the target, so fix the modes on the overlay
# source tree itself; rsync -a then carries them into the image.
GALLA_OVERLAY_DIR = $(BR2_EXTERNAL_GALLA_PATH)/board/rg-rotate/overlay

define GALLA_FIX_OVERLAY_PERMS
	chmod 0755 $(GALLA_OVERLAY_DIR)/etc/init.d/S10udev $(GALLA_OVERLAY_DIR)/etc/init.d/S[0-9][0-9]galla-* \
	           $(GALLA_OVERLAY_DIR)/usr/bin/galla-* \
	           $(GALLA_OVERLAY_DIR)/usr/sbin/galla-preinit
endef
TARGET_FINALIZE_HOOKS += GALLA_FIX_OVERLAY_PERMS

# Dropbear's stock init script would start the server on every boot with no password check from the launcher.
# galla-ssh (S38galla-ssh) owns starting and stopping it, driven by Configuration > Connectivity > SSH.
define GALLA_REMOVE_STOCK_DROPBEAR_INIT
	rm -f $(TARGET_DIR)/etc/init.d/S50dropbear
endef
TARGET_FINALIZE_HOOKS += GALLA_REMOVE_STOCK_DROPBEAR_INIT

# Everything (cores, RetroArch, Dolphin, Keisho) ships in the squashfs root. Dolphin and Keisho are only
# rearranged into /opt/<name>, the layout galla-triforce and galla-keisho run from.
GALLA_BOARD_DIR = $(BR2_EXTERNAL_GALLA_PATH)/board/rg-rotate

define GALLA_BUNDLE_DOLPHIN
	READELF="$(TARGET_READELF)" sh $(GALLA_BOARD_DIR)/bundle-dolphin.sh "$(TARGET_DIR)"
endef
TARGET_FINALIZE_HOOKS += GALLA_BUNDLE_DOLPHIN

# Must stay after Dolphin: that script keeps libraries which Keisho (still in usr/bin) needs.
define GALLA_BUNDLE_KEISHO
	READELF="$(TARGET_READELF)" sh $(GALLA_BOARD_DIR)/bundle-keisho.sh "$(TARGET_DIR)"
endef
TARGET_FINALIZE_HOOKS += GALLA_BUNDLE_KEISHO

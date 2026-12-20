# Sony PSP (PPSSPP). Pinned to the upstream v1.20.4 release; upstream builds the libretro core itself (CMake option
# LIBRETRO), the libretro/ppsspp mirror is not needed. Bump the tag here to update the core.
#
# Build notes:
#  - Git submodules are required (ffmpeg, glslang, zstd, libchdr, miniupnp ... live in ext/ as submodules).
#  - USING_GLES2=ON: the OpenGL ES renderer. The core asks RetroArch for an OpenGL ES context, which RetroArch built with
#    --enable-opengles serves (same path as Flycast and Mupen64Plus-Next); Mesa/Panfrost on the Mali-G52 offers ES 3.x.
#  - VULKAN=OFF: RetroArch here has no Vulkan driver, and it saves size and build time.
#  - FFmpeg: PPSSPP decodes PSP video/audio (ATRAC3) through its own pinned FFmpeg, which the ext/ffmpeg submodule ships
#    prebuilt as static arm64 libraries (USE_SYSTEM_FFMPEG=OFF), so the target needs no FFmpeg package.
#  - The arm64 JIT is picked from CMAKE_SYSTEM_PROCESSOR (aarch64), which Buildroot's toolchain file sets.
#  - BUILD_SHARED_LIBS=OFF: see galla-core-flycast; bundled deps are linked statically into ppsspp_libretro.so.
#  - Asset folder: the core needs PPSSPP's assets (on-screen font atlas, replacement flash0 fonts) in <system dir>/PPSSPP.
#    They are installed to /usr/share/galla/ppsspp and galla-session copies them to ROMS:/bios/PPSSPP when missing (the
#    card is FAT, so no symlink).
#  - Out-of-source build; the .so's location in the build tree has moved between releases, so install finds it.
GALLA_CORE_PPSSPP_VERSION = v1.20.4
GALLA_CORE_PPSSPP_SITE = https://github.com/hrydgard/ppsspp.git
GALLA_CORE_PPSSPP_SITE_METHOD = git
GALLA_CORE_PPSSPP_GIT_SUBMODULES = YES
GALLA_CORE_PPSSPP_LICENSE = GPL-2.0+
GALLA_CORE_PPSSPP_LICENSE_FILES = LICENSE.TXT
GALLA_CORE_PPSSPP_SUPPORTS_IN_SOURCE_BUILD = NO
GALLA_CORE_PPSSPP_INSTALL_STAGING = NO
GALLA_CORE_PPSSPP_DEPENDENCIES = libgles zlib

GALLA_CORE_PPSSPP_CONF_OPTS = \
	-DLIBRETRO=ON \
	-DUSING_GLES2=ON \
	-DUSING_EGL=OFF \
	-DVULKAN=OFF \
	-DUSE_FFMPEG=ON \
	-DUSE_SYSTEM_FFMPEG=OFF \
	-DUSE_DISCORD=OFF \
	-DUSE_MINIUPNPC=OFF \
	-DUSE_WAYLAND_WSI=OFF \
	-DUSING_X11_VULKAN=OFF \
	-DUNITTEST=OFF \
	-DHEADLESS=OFF \
	-DBUILD_TESTING=OFF \
	-DBUILD_SHARED_LIBS=OFF \
	-DCMAKE_POSITION_INDEPENDENT_CODE=ON \
	-DCMAKE_C_FLAGS="$(TARGET_CFLAGS) -O3 -fno-plt" \
	-DCMAKE_CXX_FLAGS="$(TARGET_CXXFLAGS) -O3 -fno-plt"

define GALLA_CORE_PPSSPP_INSTALL_TARGET_CMDS
	so=$$(find $(@D)/buildroot-build -type f \( -name ppsspp_libretro.so -o -name libppsspp_libretro.so \) | head -n 1); \
	test -n "$$so" || { echo "ppsspp_libretro.so was not built" >&2; exit 1; }; \
	$(INSTALL) -D -m 0755 "$$so" $(TARGET_DIR)/usr/lib/libretro/ppsspp_libretro.so; \
	test -f $(@D)/assets/ppge_atlas.zim || { echo "PPSSPP assets/ppge_atlas.zim is missing" >&2; exit 1; }; \
	mkdir -p $(TARGET_DIR)/usr/share/galla/ppsspp; \
	cp -a $(@D)/assets/. $(TARGET_DIR)/usr/share/galla/ppsspp/; \
	missing=0; \
	for lib in $$($(TARGET_READELF) -d "$$so" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'); do \
		if [ -z "$$(find $(TARGET_DIR)/lib $(TARGET_DIR)/usr/lib -maxdepth 1 -name "$$lib" 2>/dev/null | head -n 1)" ]; then \
			echo "ppsspp_libretro.so needs $$lib, which is not on the target" >&2; missing=1; \
		fi; \
	done; \
	test $$missing = 0
endef

$(eval $(cmake-package))

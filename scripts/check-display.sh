#!/usr/bin/env bash
# Sanity-check the display side of a finished build, so a missing display driver shows up here and not as a
# garbled "Booting" screen on the handheld.
#
# usage: check-display.sh <buildroot output dir>      (build.sh: out/, CI: out/)
#
# Fatal: no DRM / no fbdev in the kernel config (/dev/fb0 can never appear, galla-display has nothing to draw on).
# Warnings: Unisoc DRM driver, panel driver or panel/DPU/DSI nodes not found, or an Image large enough to be worth a look.
set -u
OUT="${1:?usage: check-display.sh <buildroot output dir>}"
rc=0
warn() { echo "check-display: warning: $*" >&2; }
fail() { echo "check-display: ERROR: $*" >&2; rc=1; }

cfg="$(find "$OUT/build" -maxdepth 2 -name .config -path '*/linux-*' ! -path '*headers*' -print -quit 2>/dev/null)"
if [ -z "$cfg" ]; then
	warn "kernel .config not found under $OUT/build, skipping the kernel checks"
else
	echo "check-display: kernel config $cfg"
	have() { grep -qx "CONFIG_$1=[ym]" "$cfg"; }
	have DRM                  || fail "CONFIG_DRM is not enabled: no display driver, so no /dev/fb0"
	have DRM_FBDEV_EMULATION  || have FB || fail "neither CONFIG_DRM_FBDEV_EMULATION nor CONFIG_FB: no /dev/fb0"
	have DRM_SPRD             || warn "CONFIG_DRM_SPRD is off: the Unisoc display controller (DPU/DSI) has no driver in this kernel"
	grep -E '^CONFIG_(DRM_SPRD|DRM_PANEL[A-Z0-9_]*|DRM_MIPI_DSI|BACKLIGHT_CLASS_DEVICE|PWM_SPRD)=' "$cfg" | sed 's/^/check-display:   /'
	grep -qE '^CONFIG_DRM_PANEL_[A-Z0-9_]+=[ym]' "$cfg" || warn "no CONFIG_DRM_PANEL_* driver enabled: unless the DTB uses panel-simple, the RG Rotate panel is not driven"
fi

dtb="$(find "$OUT/images" -name 'ums512-rg-rotate.dtb' -type f -print -quit 2>/dev/null)"
if [ -n "$dtb" ] && command -v dtc >/dev/null 2>&1; then
	dts="$(dtc -I dtb -O dts "$dtb" 2>/dev/null)"
	for n in dpu dsi panel; do
		echo "$dts" | grep -qi "$n" || warn "DTB has no '$n' node: the display chain is not described"
	done
	echo "$dts" | grep -qi 'simple-framebuffer' && echo "check-display: DTB has a simple-framebuffer node (U-Boot's logo memory is described)"
	echo "$dts" | grep -qi 'reserved-memory' || warn "DTB has no reserved-memory node: nothing stops the kernel reusing U-Boot's framebuffer RAM"
elif [ -n "$dtb" ]; then
	warn "dtc not installed (device-tree-compiler), skipping the DTB checks"
fi

img="$OUT/images/Image"
if [ -f "$img" ]; then
	mb=$(( $(stat -c %s "$img") / 1048576 ))
	echo "check-display: Image is ${mb} MiB"
	[ "$mb" -le 96 ] || warn "Image is ${mb} MiB: big initramfs unpacks over a lot of RAM; move more out of the initramfs (see builtin-cores.txt)"
fi
exit $rc

#!/usr/bin/env bash
# Builds update.tar, the payload for the on-device updater (Configuration > Check for updates, or
# ROMS:/update/update.tar applied at boot by S35galla-update).
#
#   make-update.sh <buildroot images dir> <out update.tar> <version>
#
# Contents (bare file names, regular files only):
#   Image  ums512-rg-rotate.dtb  rootfs.squashfs  VERSION  SHA256SUMS
set -euo pipefail

IMAGES="${1:?usage: make-update.sh <buildroot images dir> <out update.tar> <version>}"
OUT="${2:?usage: make-update.sh <buildroot images dir> <out update.tar> <version>}"
VERSION="${3:?usage: make-update.sh <buildroot images dir> <out update.tar> <version>}"
DTB="${DTB:-ums512-rg-rotate.dtb}"

KERNEL="$IMAGES/Image"
DTBFILE="$(find "$IMAGES" -type f -name "$DTB" -print -quit)"
ROOTFS="$IMAGES/rootfs.squashfs"
[ -f "$KERNEL" ]  || { echo "missing $KERNEL" >&2; exit 1; }
[ -n "$DTBFILE" ] && [ -f "$DTBFILE" ] || { echo "missing $DTB under $IMAGES" >&2; exit 1; }
[ -s "$ROOTFS" ]  || { echo "missing $ROOTFS" >&2; exit 1; }
[ "$(head -c4 "$ROOTFS")" = "hsqs" ] || { echo "$ROOTFS is not a squashfs image" >&2; exit 1; }
# The updater refuses anything that is not an arm64 kernel (magic "ARM\x64" at offset 56).
[ "$(dd if="$KERNEL" bs=1 skip=56 count=4 2>/dev/null)" = "ARMd" ] || { echo "$KERNEL is not an arm64 kernel Image" >&2; exit 1; }

tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
cp "$KERNEL"  "$tmp/Image"
cp "$DTBFILE" "$tmp/$DTB"
cp "$ROOTFS"  "$tmp/rootfs.squashfs"
printf '%s\n' "$VERSION" > "$tmp/VERSION"
(cd "$tmp" && sha256sum Image "$DTB" rootfs.squashfs > SHA256SUMS)

out_abs="$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")"
rm -f "$out_abs"
# ustar, root-owned, explicit file list: no "./" prefixes, no directory entries, nothing else
(cd "$tmp" && tar --format=ustar --owner=0 --group=0 --numeric-owner -cf "$out_abs" \
    Image "$DTB" rootfs.squashfs VERSION SHA256SUMS)
echo "Created $OUT ($(du -h "$OUT" | cut -f1)), version $VERSION"

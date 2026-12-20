#!/usr/bin/env bash
set -euo pipefail

IMAGES="${1:?usage: make-sdcard.sh <buildroot images dir> <out.img>}"
OUT="${2:?usage: make-sdcard.sh <buildroot images dir> <out.img>}"
DTB="${DTB:-ums512-rg-rotate.dtb}"
UBOOT_IMG="${UBOOT_IMG:-}"
# The stock SPL never looks at the SD card, and an SD card without a "uboot"
# partition makes the (patched) SPL fall back to the eMMC, i.e. stock Android.
# So a U-Boot image is required unless you explicitly opt out.
ALLOW_NO_UBOOT="${ALLOW_NO_UBOOT:-0}"
UBOOT_MB="${UBOOT_MB:-16}"
# Size of the GALLA boot partition. Empty = work it out from what goes on it (see below).
BOOT_MB="${BOOT_MB:-}"
# EFI System Partition. U-Boot's extlinux scan only boots a partition that is an ESP or has the GPT
# "legacy BIOS bootable" attribute (bit 2). That attribute is NOT something Windows knows about: as soon as
# the card is mounted on a Windows PC, Windows rewrites the GPT entries of basic-data partitions and drops
# it, and the card stops booting. The partition TYPE survives, so GALLA is an ESP. The side effect is that
# Windows hides GALLA (no drive letter), which is what we want: ROMS is the partition to copy files to.
# Override with the basic-data GUID if you really need GALLA visible on a PC (the card then breaks on Windows):
# BOOT_TYPE=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7
BOOT_TYPE="${BOOT_TYPE:-C12A7328-F81F-11D2-BA4B-00A0C93EC93B}"
CMDLINE="${CMDLINE:-console=tty0 quiet loglevel=0 root=PARTLABEL=GALLASYS rootfstype=squashfs ro rootwait init=/usr/sbin/galla-preinit}"

MiB=$((1024 * 1024))
KERNEL="$IMAGES/Image"
DTBFILE="$(find "$IMAGES" -type f -name "$DTB" -print -quit)"
[ -f "$KERNEL" ]  || { echo "missing $KERNEL" >&2; exit 1; }
[ -f "$DTBFILE" ] || { echo "missing $DTB under $IMAGES" >&2; exit 1; }

ROOTFS="$IMAGES/rootfs.squashfs"
[ -f "$ROOTFS" ] || { echo "missing $ROOTFS" >&2; exit 1; }
[ -n "$BOOT_MB" ] || BOOT_MB=256
# GALLASYS (root filesystem): image size plus 25% and 64 MiB of room.
SYS_MB="${SYS_MB:-$(( $(stat -c %s "$ROOTFS") / MiB * 5 / 4 + 64 ))}"

# Boot chain (RG Rotate, custom SPL flashed once to the eMMC):
#   SPL -> U-Boot from the GPT partition named "uboot" on the SD card
#       -> extlinux scan of the SD card's *second* partition (mmc 1:2) -> kernel
# If the SD card has no "uboot" partition the SPL silently falls back to the
# eMMC U-Boot, which boots stock Android. Hence: uboot is p1, GALLA is p2.
if [ -z "$UBOOT_IMG" ] && [ "$ALLOW_NO_UBOOT" != 1 ]; then
  cat >&2 <<MSG
error: UBOOT_IMG is not set.

The card needs a raw "uboot" partition holding a DHTB-wrapped U-Boot for the
RG Rotate (e.g. uboot_dhtb.img from thwonp/base618, or one built from
beebono/u-boot-ums512). Without it the device falls back to the eMMC and
boots stock Android.

  UBOOT_IMG=/path/to/uboot_dhtb.img $0 $IMAGES $OUT

(ALLOW_NO_UBOOT=1 builds the old layout without it; that only boots if your
device already has a U-Boot on the eMMC that scans the SD card.)
MSG
  exit 1
fi
if [ -n "$UBOOT_IMG" ]; then
  [ -f "$UBOOT_IMG" ] || { echo "UBOOT_IMG not found: $UBOOT_IMG" >&2; exit 1; }
  [ "$(stat -c %s "$UBOOT_IMG")" -le $((UBOOT_MB * MiB)) ] || { echo "UBOOT_IMG too large for ${UBOOT_MB} MiB slot" >&2; exit 1; }
  [ "$(head -c4 "$UBOOT_IMG")" = "DHTB" ] || echo "warning: $UBOOT_IMG does not start with a DHTB header; the SPL will probably reject it" >&2
  # uboot = p1, GALLA = p2 (U-Boot's extlinux scan is hardcoded to mmc 1:2)
  P2=$((1 + UBOOT_MB))
else
  P2=1
fi
SYS_START=$((P2 + BOOT_MB))
TOTAL=$((SYS_START + SYS_MB + 1))
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT

truncate -s "$((BOOT_MB * MiB))" "$tmp/boot.img"
mkfs.vfat -F 32 -n GALLA "$tmp/boot.img" >/dev/null
cat > "$tmp/extlinux.conf" <<CONF
DEFAULT linux
TIMEOUT 0

LABEL linux
    KERNEL /Image
    FDT /$DTB
    APPEND $CMDLINE
CONF
mmd   -i "$tmp/boot.img" ::/extlinux
mcopy -i "$tmp/boot.img" "$KERNEL"             ::/Image
mcopy -i "$tmp/boot.img" "$DTBFILE"            "::/$DTB"
mcopy -i "$tmp/boot.img" "$tmp/extlinux.conf"  ::/extlinux/extlinux.conf

truncate -s "$((TOTAL * MiB))" "$OUT"
{
  echo "label: gpt"
  echo "unit: sectors"
  echo "sector-size: 512"
  if [ -n "$UBOOT_IMG" ]; then
    echo "start=$((1 * MiB / 512)), size=$((UBOOT_MB * MiB / 512)), type=21686148-6449-6E6F-744E-656564454649, name=\"uboot\""
  fi
  echo "start=$((P2 * MiB / 512)), size=$((BOOT_MB * MiB / 512)), type=$BOOT_TYPE, name=\"GALLA\", attrs=\"LegacyBIOSBootable\""
  # (sfdisk silently ignores the plain "bootable" keyword on GPT, so the legacy-BIOS-bootable attribute is set explicitly.
  # It is only a second line of defence: the ESP type is what keeps the card bootable after a Windows PC has touched it.)
  # Linux filesystem type
  echo "start=$((SYS_START * MiB / 512)), size=$((SYS_MB * MiB / 512)), type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name=\"GALLASYS\""
} | sfdisk "$OUT" >/dev/null
if [ -n "$UBOOT_IMG" ]; then
  dd if="$UBOOT_IMG" of="$OUT" bs=1M seek=1 conv=notrunc status=none
fi
# fail the build rather than ship a card U-Boot will not boot from
if command -v sgdisk >/dev/null 2>&1; then
  sgdisk -i 2 "$OUT" | grep -q 'Attribute flags: 0000000000000004' ||
    { echo "error: GALLA (partition 2) is not flagged bootable in $OUT" >&2; exit 1; }
fi
dd if="$tmp/boot.img" of="$OUT" bs=1M seek="$P2" conv=notrunc status=none
dd if="$ROOTFS" of="$OUT" bs=1M seek="$SYS_START" conv=notrunc status=none

echo "Created $OUT ($((TOTAL)) MiB)"

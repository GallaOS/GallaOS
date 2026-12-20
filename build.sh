#!/usr/bin/env bash
# Native Linux / WSL build entry point. Mirrors .github/workflows/build-dev.yml.
set -Eeuo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
cd "$ROOT"

BUILDROOT_VERSION="${BUILDROOT_VERSION:-2025.02.12}"
KERNEL_REPO="${KERNEL_REPO:-https://github.com/beebono/linux-mainline-sprd.git}"
KERNEL_REF="${KERNEL_REF:-rg-rotate}"
UBOOT_URL="${UBOOT_URL:-https://github.com/thwonp/base618/releases/download/v0.1/uboot_dhtb.img}"
GALLA_VERSION="${GALLA_VERSION:-0.4}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || nproc 2>/dev/null || echo 2)}"
DOWNLOAD_DIR="${BR2_DL_DIR:-$ROOT/dl}"
OUTPUT_DIR="$ROOT/out"
CCACHE_DIR="${CCACHE_DIR:-$ROOT/.ccache}"
ARTIFACT_DIR="$ROOT/artifacts"
BUILDROOT_DIR="$ROOT/buildroot"

usage() {
  cat <<USAGE
Usage: ./build.sh [--help]

Build GallaOS natively on Linux or WSL (Ubuntu/Debian recommended).

Environment overrides:
  GALLA_VERSION       Version (default: 0.4); local builds are stamped "<version>-dev"
  GALLA_RELEASE       Set to 1 to omit the "-dev" marker
  BUILDROOT_VERSION   Buildroot release (default: 2025.02.12)
  KERNEL_REPO         Linux kernel git repository
  KERNEL_REF          Kernel branch, tag, or commit (default: rg-rotate)
  UBOOT_URL           DHTB-wrapped RG Rotate U-Boot download URL
  UBOOT_IMG           Use a local U-Boot image instead of downloading it
  JOBS                Parallel build jobs (default: detected CPU count)
  BR2_DL_DIR          Buildroot download cache (default: ./dl)
  CCACHE_DIR          Compiler cache (default: ./.ccache)
  SKIP_UBOOT_DOWNLOAD=1  Skip U-Boot download; image assembly will require
                         UBOOT_IMG or ALLOW_NO_UBOOT=1
  ALLOW_NO_UBOOT=1    Build an SD image without a U-Boot partition (only for
                      devices whose eMMC U-Boot already boots from SD)

Example:
  GALLA_VERSION=0.5 JOBS=8 ./build.sh
  UBOOT_IMG=$HOME/Downloads/uboot_dhtb.img ./build.sh
USAGE
}

if [[ "${1:-}" == "--help" || "${1:-}" == "-h" ]]; then usage; exit 0; fi
if [[ $# -gt 0 ]]; then echo "Unknown argument: $1" >&2; usage >&2; exit 2; fi

if ! [[ "$GALLA_VERSION" =~ ^[0-9]+(\.[0-9]+){1,3}(-[0-9A-Za-z.]+)?$ ]]; then
  echo "error: invalid GALLA_VERSION '$GALLA_VERSION' (example: 0.4 or 1.2.3-beta1)" >&2
  exit 2
fi
# Local builds are development builds: mark the version "-dev" so the on-device updater still offers the matching
# release (0.10-dev is older than 0.10). Set GALLA_RELEASE=1 to build without the marker.
if [[ "${GALLA_RELEASE:-0}" != 1 ]]; then GALLA_VERSION="${GALLA_VERSION%-dev}-dev"; fi
if ! [[ "$BUILDROOT_VERSION" =~ ^[0-9]{4}\.[0-9]{2}(\.[0-9]+)?$ ]]; then
  echo "error: invalid BUILDROOT_VERSION '$BUILDROOT_VERSION'" >&2
  exit 2
fi
if ! [[ "$JOBS" =~ ^[1-9][0-9]*$ ]]; then echo "error: JOBS must be a positive integer" >&2; exit 2; fi

need=(make gcc g++ git wget curl tar gzip xz patch perl python3 rsync cpio unzip file bc bison flex glslc)
missing=()
for cmd in "${need[@]}"; do command -v "$cmd" >/dev/null 2>&1 || missing+=("$cmd"); done
if ((${#missing[@]})); then
  cat >&2 <<DEPS
Missing build tools: ${missing[*]}
On Ubuntu / Debian / WSL, install the host dependencies with:
  sudo apt-get update
  sudo apt-get install -y build-essential bc bison flex libssl-dev libelf-dev \\
    libncurses-dev cpio unzip rsync file wget curl git python3 perl \\
    mtools dosfstools fdisk device-tree-compiler glslc
DEPS
  exit 1
fi
for cmd in mcopy mmd mkfs.vfat sfdisk; do
  command -v "$cmd" >/dev/null 2>&1 || { echo "Missing '$cmd' (install mtools dosfstools fdisk)." >&2; exit 1; }
done

DOWNLOAD_DIR="${BR2_DL_DIR:-$DOWNLOAD_DIR}"
CCACHE_DIR="${CCACHE_DIR:-$ROOT/.ccache}"
mkdir -p "$DOWNLOAD_DIR" "$CCACHE_DIR" "$ARTIFACT_DIR"

say() { printf '\n\033[1;32m==> %s\033[0m\n' "$*"; }

say "Building GallaOS $GALLA_VERSION on $(uname -s) ($(uname -m)); jobs=$JOBS"

if [[ ! -d "$BUILDROOT_DIR" ]]; then
  archive="$ROOT/buildroot-${BUILDROOT_VERSION}.tar.xz"
  say "Downloading Buildroot $BUILDROOT_VERSION"
  curl -fL --retry 3 "https://buildroot.org/downloads/buildroot-${BUILDROOT_VERSION}.tar.xz" -o "$archive"
  tar -xf "$archive" -C "$ROOT"
  mv "$ROOT/buildroot-${BUILDROOT_VERSION}" "$BUILDROOT_DIR"
fi
if [[ ! -f "$BUILDROOT_DIR/Makefile" ]]; then
  echo "error: $BUILDROOT_DIR exists but is not a Buildroot source tree; remove it and rerun" >&2
  exit 1
fi

if [[ -n "${UBOOT_IMG:-}" ]]; then
  [[ -s "$UBOOT_IMG" ]] || { echo "error: UBOOT_IMG does not exist or is empty: $UBOOT_IMG" >&2; exit 1; }
elif [[ "${SKIP_UBOOT_DOWNLOAD:-0}" != 1 && "${ALLOW_NO_UBOOT:-0}" != 1 ]]; then
  UBOOT_IMG="$ROOT/uboot.img"
  if [[ ! -s "$UBOOT_IMG" ]]; then
    say "Downloading RG Rotate U-Boot"
    curl -fL --retry 3 "$UBOOT_URL" -o "$UBOOT_IMG"
  fi
fi

say "Configuring Buildroot"
export BR2_DL_DIR="$DOWNLOAD_DIR"
make -C "$BUILDROOT_DIR" O="$OUTPUT_DIR" BR2_EXTERNAL="$ROOT/br2-external" galla_defconfig
# Use the same kernel source/ref and compiler-cache settings as the CI build.
sed -i '/^BR2_LINUX_KERNEL_CUSTOM_REPO_URL=/d;/^BR2_LINUX_KERNEL_CUSTOM_REPO_VERSION=/d' "$OUTPUT_DIR/.config"
{
  printf 'BR2_LINUX_KERNEL_CUSTOM_REPO_URL="%s"\n' "$KERNEL_REPO"
  printf 'BR2_LINUX_KERNEL_CUSTOM_REPO_VERSION="%s"\n' "$KERNEL_REF"
  echo 'BR2_CCACHE=y'
  printf 'BR2_CCACHE_DIR="%s"\n' "$CCACHE_DIR"
  echo 'BR2_CCACHE_INITIAL_SETUP="--max-size=4G"'
} >> "$OUTPUT_DIR/.config"
make -C "$BUILDROOT_DIR" O="$OUTPUT_DIR" BR2_EXTERNAL="$ROOT/br2-external" olddefconfig

say "Checking requested Buildroot options"
while IFS= read -r line; do
  [[ "$line" == BR2_*=* ]] || continue
  [[ "$line" == BR2_LINUX_KERNEL_CUSTOM_REPO_* ]] && continue
  if ! grep -qxF -- "$line" "$OUTPUT_DIR/.config"; then
    echo "error: Buildroot did not accept: $line" >&2
    exit 1
  fi
done < "$ROOT/br2-external/configs/galla_defconfig"

say "Preparing executable overlay scripts and release metadata"
OVERLAY="$ROOT/br2-external/board/rg-rotate/overlay"
chmod 0755 "$OVERLAY"/etc/init.d/S10udev "$OVERLAY"/etc/init.d/S[0-9][0-9]galla-* "$OVERLAY"/usr/bin/galla-*
printf '%s\n' "${GALLA_VERSION}-$(date -u +%Y%m%d)-$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo local)" \
  | tee "$OVERLAY/etc/galla-release"
printf '%s\n' "$GALLA_VERSION" > "$OVERLAY/etc/galla-version"

say "Compiling GallaOS (this can take a long time on the first build)"
make -C "$BUILDROOT_DIR" O="$OUTPUT_DIR" BR2_EXTERNAL="$ROOT/br2-external" -j"$JOBS"

say "Checking the display driver is in the kernel"
bash "$ROOT/scripts/check-display.sh" "$OUTPUT_DIR"

say "Checking root filesystem script permissions"
"$OUTPUT_DIR/host/bin/unsquashfs" -ll "$OUTPUT_DIR/images/rootfs.squashfs" \
  | grep -E 'etc/init\.d/S[0-9]+|usr/bin/galla-|usr/sbin/galla-' > "$OUTPUT_DIR/galla-permissions.txt" \
  || { echo "error: no GallaOS scripts found in rootfs" >&2; exit 1; }
if grep -v '^[-l]rwx' "$OUTPUT_DIR/galla-permissions.txt"; then
  echo "error: one or more GallaOS scripts are not executable" >&2; exit 1
fi

say "Assembling release artifacts"
mkdir -p "$ARTIFACT_DIR"
cp "$OUTPUT_DIR/images/Image" "$ARTIFACT_DIR/"
DTB_FILE="$(find "$OUTPUT_DIR/images" -name 'ums512-rg-rotate.dtb' -type f -print -quit)"
[[ -n "$DTB_FILE" ]] || { echo "error: ums512-rg-rotate.dtb not found" >&2; exit 1; }
cp "$DTB_FILE" "$ARTIFACT_DIR/"
cp "$OUTPUT_DIR/images/rootfs.squashfs" "$ARTIFACT_DIR/"
UBOOT_IMG="${UBOOT_IMG:-}"
UBOOT_IMG="$UBOOT_IMG" ALLOW_NO_UBOOT="${ALLOW_NO_UBOOT:-0}" \
  bash "$ROOT/scripts/make-sdcard.sh" "$OUTPUT_DIR/images" "$ARTIFACT_DIR/galla-sdcard.img"
gzip -f -9 "$ARTIFACT_DIR/galla-sdcard.img"
bash "$ROOT/scripts/make-update.sh" "$OUTPUT_DIR/images" "$ARTIFACT_DIR/update.tar" "${GALLA_VERSION:?GALLA_VERSION is not set}"
(cd "$ARTIFACT_DIR" && sha256sum Image ums512-rg-rotate.dtb rootfs.squashfs update.tar galla-sdcard.img.gz > SHA256SUMS)

say "Build complete"
printf 'Artifacts: %s\n' "$ARTIFACT_DIR"
ls -lh "$ARTIFACT_DIR"
printf '\nFlash galla-sdcard.img.gz to an SD card.\n'

#!/usr/bin/env bash
# Host-side test of update.tar creation and the RAM rootfs writer (needs busybox).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
command -v busybox >/dev/null || { echo "busybox not found" >&2; exit 1; }
t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT; cd "$t"
mkdir img
head -c 1000 /dev/zero > img/Image; printf 'ARMd' | dd of=img/Image bs=1 seek=56 conv=notrunc 2>/dev/null
echo dtb > img/ums512-rg-rotate.dtb
head -c 3000000 /dev/urandom > img/rootfs.squashfs; printf 'hsqs' | dd of=img/rootfs.squashfs conv=notrunc 2>/dev/null
bash "$ROOT/scripts/make-update.sh" img update.tar 9.9 >/dev/null
mkdir x; tar -xf update.tar -C x; (cd x && sha256sum -c SHA256SUMS >/dev/null)
# C locale so the order is the same everywhere (en_US.UTF-8 sorts case-insensitively), and a variable instead of grep -q in a
# pipeline (under pipefail grep exiting early can make the writer die of SIGPIPE and fail the whole pipeline)
listing="$(tar -tf update.tar | LC_ALL=C sort | tr '\n' ' ')"
[ "$listing" = 'Image SHA256SUMS VERSION rootfs.squashfs ums512-rg-rotate.dtb ' ] || { echo "unexpected tar contents: $listing"; exit 1; }
head -c 8M /dev/urandom > dev.img
cp x/rootfs.squashfs expected.bin
sum="$(sha256sum < x/rootfs.squashfs | cut -d' ' -f1)"
W="$ROOT/br2-external/board/rg-rotate/overlay/usr/bin/galla-apply-rootfs"
BB_PREFIX=busybox NOREBOOT=1 sh "$W" x/rootfs.squashfs dev.img "$sum" log "$t" 2>/dev/null
cmp -n 3000000 expected.bin dev.img
[ ! -e x/rootfs.squashfs ] || { echo "source not removed"; exit 1; }
echo "update tests passed"

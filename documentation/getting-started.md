# Getting started

This guide covers building an image, writing it to an SD card, boot requirements,
and updating an existing installation.

## Build

Builds are started by hand from the **Actions** tab; nothing runs on push or pull request. Run **Build GallaOS Development** for a test build (enter a GallaOS version such as `0.4`; the kernel repo/ref are optional inputs), or **GallaOS - Build and Publish Release** to publish a release (it tags `v<version>` unless you give a `release_tag`, and can mark it as a pre-release). The workflow fails with `Buildroot did not accept: <option>` if `galla_defconfig` contains an option the Buildroot version doesn't know.

Artifacts: `Image`, `ums512-rg-rotate.dtb`, `rootfs.squashfs`, `galla-sdcard.img.gz`, `update.tar`, `SHA256SUMS`. Builds are stamped `<version>-<date>-<commit>` into `/etc/galla-release`.

Native Linux / WSL build (Ubuntu or Debian recommended):

```bash
sudo apt-get update
sudo apt-get install -y build-essential bc bison flex libssl-dev libelf-dev \
  libncurses-dev cpio unzip rsync file wget curl git python3 perl \
  mtools dosfstools fdisk device-tree-compiler

# From the repository root; the first build downloads Buildroot and can take
# a while. Subsequent builds reuse ./dl, ./out and the compiler cache.
GALLA_VERSION=0.4 JOBS="$(nproc)" ./build.sh
```

`build.sh` follows the same Buildroot configuration, kernel repository/ref,
release stamping, checks and artifact assembly as the GitHub Actions workflow.
It downloads the default RG Rotate DHTB U-Boot automatically. To use a local
image or override build inputs:

```bash
UBOOT_IMG=/path/to/uboot_dhtb.img GALLA_VERSION=0.5 ./build.sh
KERNEL_REPO=https://example.com/linux.git KERNEL_REF=my-branch ./build.sh
./build.sh --help
```

The finished files are written to `artifacts/` (`galla-sdcard.img.gz`,
`update.tar`, kernel, DTB, `rootfs.squashfs` and `SHA256SUMS`). The build requires
several GB of free disk space; allow substantially more for Buildroot downloads,
intermediate objects and the compiler cache. WSL2 is supported; build inside
the Linux filesystem (for example `~/src/GallaOS`), not under `/mnt/c`, for
better filesystem performance. Do not run the build with `sudo`.

## Boot it

```bash
gunzip galla-sdcard.img.gz
sudo dd if=galla-sdcard.img of=/dev/sdX bs=4M conv=fsync status=progress
```

GPT layout: p1 = 16 MiB raw `uboot` slot, p2 = 256 MiB FAT32 `GALLA` (an EFI System Partition, so Windows hides it and cannot un-flag it; bootable: `/Image`, DTB, `/extlinux/extlinux.conf`); `ROMS` is created in the free space on first boot. **U-Boot scans `mmc 1:2`, so `GALLA` must stay partition 2.**

The stock SPL never boots from the SD card, so you need a custom SPL on the eMMC (one-time, e.g. beebono's SPL flasher or GammaOS Nano 1.4+) and a `uboot` partition on the card. `make-sdcard.sh` refuses to build without `UBOOT_IMG` (CI downloads one via the `uboot_url` input). An empty `uboot` partition hangs the device. `ALLOW_NO_UBOOT=1` skips it, only useful if your eMMC U-Boot already scans the SD card.

## Updating

Every CI build publishes `update.tar` (`scripts/make-update.sh` makes it locally). It replaces the kernel (`Image`) and DTB on the `GALLA` partition and the OS image (`rootfs.squashfs`) on the `GALLASYS` partition. Two ways to apply it:

- **Over Wi-Fi:** connect in **Configuration > Connectivity**, then pick **Configuration > Check for updates**. The launcher asks GitHub for the newest release (prereleases are included and marked) and offers it if it is newer than the running build. Development builds (CI test builds and local `./build.sh` builds) are stamped `<version>-dev`, for example `0.10-dev`, and the launcher shows them as "(dev build)"; the updater treats them as older than the same release, so a `0.10-dev` build is offered the `0.10` release. Set `GALLA_RELEASE=1` to build locally without the marker. Accepting downloads `update.tar` to `ROMS:/update/`, checks that it holds the expected files, and reboots into the update. This is done by `/usr/bin/galla-update` (`check` / `install`).
- **From a PC:** copy `update.tar` to `ROMS:/update/update.tar` and reboot.

Either way, a progress bar shows under the logo on the next boot, then the device reboots itself.

The tar holds `Image`, `ums512-rg-rotate.dtb`, `rootfs.squashfs`, `VERSION` and `SHA256SUMS`. `S35galla-update` rejects anything else, verifies checksums, needs enough free space and a battery of 25%+ (or charging), and swaps the boot files in atomically. A rejected tar becomes `update.tar.failed`; the reason is in `ROMS:/update/update.log`. The OS image is written last, from RAM (`galla-apply-rootfs`), and read back and checksummed; this is the one step that is not atomic, so do not power off while the progress bar is showing. If a new OS image is ever bigger than the `GALLASYS` partition the update is rejected and that release needs a reflash. U-Boot, the SPL and ROMS are never touched. The running build is shown under Information > Device Details.

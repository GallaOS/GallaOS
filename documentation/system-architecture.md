# System architecture

These notes describe the boot sequence and how large runtime components are kept
off the kernel initramfs.

## How it boots

1. The kernel boots with the OS as an initramfs embedded in `Image`.
2. `/etc/inittab` starts `galla-display` (paints the boot logo once `/dev/fb0` exists), `galla-watchdog` (pauses itself during a sleep) and `galla-power` (the power button; see [Sleep](customization-and-connectivity.md#sleep-power-button)).
3. `S30galla-roms` finds the SD card (the disk whose GPT has a partition named `GALLA`). On first boot it creates and formats a `ROMS` partition (FAT32) and these folders:
   ```
   ROMS:/roms                      (your games, any layout)
   ROMS:/artwork                   (cover art: same layout as roms/, <rom name>.png)
   ROMS:/bios                      (BIOS / boot ROMs)
   ROMS:/galla/{saves,states,covers,apps}
   ```
   Later boots just mount it.
4. `S35galla-update` applies `ROMS:/update/update.tar` if present (boot files, then the `GALLASYS` OS image via `galla-apply-rootfs`), then reboots.
5. `galla-session` runs the launcher `galla-ui`. Picking a game starts RetroArch with that game's core; **Menu + Select** returns to the launcher.


### Keeping the kernel Image small

The whole OS is an initramfs inside the kernel `Image`, and U-Boot loads that entire `Image` into RAM. **Every libretro core is moved out of the initramfs at build time** (`board/rg-rotate/offload-cores.sh`, a Buildroot finalize hook); no cores are embedded in the kernel `Image`. All cores are shipped on the writable `ROMS` partition under `ROMS:/galla/cores/`. RetroArch itself and its emulator configuration catalogs (`retroarch.cfg`, `cores.conf`, `coreopts.conf`) are also offloaded into `ROMS:/galla/runtime/` and `ROMS:/galla/config/`; only a runtime symlink remains at `/usr/bin/retroarch` after ROMS mounts.

- `scripts/make-sdcard.sh` stages them temporarily in the boot image; first boot migrates them into `ROMS:/galla/cores/`.
- `scripts/make-update.sh` puts them in `update.tar` as `cores.tar`; the on-device updater installs them directly into `ROMS:/galla/cores/`, checking ROMS free space before writing.
- At boot `S30galla-roms` mounts the boot partition temporarily read-write, migrates the staged assets into `ROMS:/galla/`, removes the staging copy, then remounts the boot partition read-only. `galla-coreinst` and the launcher load every offloaded core from `ROMS:/galla/cores`.

So adding a core needs no extra step: add its package and `cores.conf` line as described above and it lands in `ROMS:/galla/cores` automatically. `builtin-cores.txt` is intentionally empty; do not add core names there unless you explicitly want a core embedded in the kernel. After removing a core package, delete `out/images/galla/cores/` so the stale file is not shipped. `make-sdcard.sh` prints the `Image` size on every build.

### Runtime payload offloading

RetroArch and the emulator configuration catalogs are not embedded in the kernel initramfs. The Buildroot finalize hook `board/rg-rotate/offload-runtime.sh` moves the RetroArch executable and stages `retroarch.cfg`, `cores.conf`, and `coreopts.conf` from `board/rg-rotate/runtime-config/` into `output/images/galla/runtime/`. These runtime-only files are deliberately outside the rootfs overlay, so they are never copied into the initramfs. `make-sdcard.sh` stages this payload on the GALLA boot partition for first boot; `S30galla-roms` migrates it to `ROMS:/galla/runtime/` and `ROMS:/galla/config/`, then creates `/usr/bin/retroarch` as a symlink to the ROMS copy. The UI and core installer read the configuration catalogs directly from ROMS. Updates carry the same files in `runtime.tar`. Shared runtime libraries remain in the base system so RetroArch can start reliably and other system tools retain their dependencies.

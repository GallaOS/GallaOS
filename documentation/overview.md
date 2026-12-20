# GallaOS overview

GallaOS is a minimal Buildroot-based Linux emulation CFW for the Anbernic RG Rotate
(Unisoc UMS512/T618). It aims to provide a customisable, feature-filled Linux
emulation experience.

## Frontend

The SDL2 launcher is maintained separately in [GallaOS-Xenon](https://github.com/GallaOS/GallaOS-Xenon) and is fetched by the GallaOS Buildroot package during a clean package build.

## Kernel

[`beebono/linux-mainline-sprd`](https://github.com/beebono/linux-mainline-sprd)
(branch `rg-rotate`, `ums512_defconfig`, DTB `ums512-rg-rotate.dtb`), as used by
[`beebono/rg-rotate-linux`](https://github.com/beebono/rg-rotate-linux).

## Features

- **Fast boot:** the whole OS runs from RAM (initramfs inside the kernel `Image`); the boot logo shows as soon as the display driver is up.
- **Zero-setup SD card:** first boot creates a FAT32 `ROMS` partition in the free space. Disks without a `GALLA` partition are never touched, so the internal eMMC is safe.
- **Drop-in ROMs:** put games anywhere under `roms/`, at any depth. No fixed system folders ([ROMs](#roms)).
- **26 systems out of the box:** NES / Famicom Disk System, Super Nintendo, Nintendo 64, Sega Dreamcast, Neo Geo, PC Engine / CD, Atari 2600, PlayStation, Sony PSP, Game Boy / Color / Advance, Neo Geo Pocket / Color, Mega Drive, Master System, Game Gear, SG-1000, Sega CD, WonderSwan / Color, PICO-8, Sega Saturn ([Cores](#cores)).
- **Pixel-art launcher:** cover art, favourites, history, play counts, sortable lists, and a per-game/folder options menu ([Launcher](#launcher)).
- **Drop-in shaders:** built-in Off / LCD grid / DMG (Game Boy) screen shaders, and any `.glsl` you put in `ROMS:/galla/shaders/` shows up in the shader list automatically ([Shaders](#shaders)).
- **BIOS checks:** the launcher names the BIOS file a system needs instead of failing silently ([BIOS files](#bios-files)).
- **Sleep:** tap the power button and the device suspends with your game frozen exactly where it was; tap again and it carries on, or let it sleep by itself after a set idle time ([Sleep](customization-and-connectivity.md#sleep-power-button)).
- **On-device settings:** timezone, clock format, battery percentage, hide empty systems, sort, brightness, volume, screen timeout, show FPS; color scheme, font size, list density, artwork mode, shader and boot logo; Wi-Fi and Bluetooth; and the core each system uses, with that core's own settings ([Configuration](#launcher)). Left/Right nudge a value by one, A cycles or toggles it.
- **Core Installer and per-core settings:** install alternative cores over Wi-Fi (or from the SD card), pick the default core per system, and tune every core (built-in or installed) from the launcher ([Core Installer](#core-installer), [Core settings](#core-settings)).
- **Safe updates without reflashing:** **Configuration > Check for updates** downloads the latest release over Wi-Fi, or drop `update.tar` into `ROMS:/update/` and reboot ([Updating](#updating)).
- **Hackable from a PC:** boot logo, `retroarch-user.cfg`, `env.sh`, launcher scripts in `galla/apps`, and a `retroarch-last.log` that explains slow games.

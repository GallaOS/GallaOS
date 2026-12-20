<img src="https://raw.githubusercontent.com/GallaOS/GallaOS/main/distribution/GallaOS/logos/gallaos-logo.png" width=292>

---

GallaOS is a minimal Buildroot-based Linux emulation CFW for the Anbernic RG Rotate (Unisoc UMS512/T618). GallaOS is a community driven project that aims for the best Linux emulation experience possible on the Anbernic RG Rotate while remaining customisable, feature filled and easy to use.

Kernel: [`beebono/linux-mainline-sprd`](https://github.com/beebono/linux-mainline-sprd) (branch `rg-rotate`,
`ums512_defconfig`, DTB `ums512-rg-rotate.dtb`), as used by [`beebono/rg-rotate-linux`](https://github.com/beebono/rg-rotate-linux).

## Features

- **Squashfs root:** the OS, RetroArch and the cores live on the `GALLASYS` partition, not in the kernel `Image`. Updates ship as `update.tar` (kernel, DTB and the OS image) and keep your `ROMS` intact; reflashing is only needed if a release says so.
- **Zero-setup SD card:** first boot creates a FAT32 `ROMS` partition in the free space. Disks without a `GALLA` partition are never touched, so the internal eMMC is safe.
- **Drop-in ROMs:** put games anywhere under `roms/`, at any depth. No fixed system folders ([ROMs](#roms)).
- **26 systems out of the box:** NES / Famicom Disk System, Super Nintendo, Nintendo 64, Sega Dreamcast, Neo Geo, PC Engine / CD, Atari 2600, PlayStation, Sony PSP, Game Boy / Color / Advance, Neo Geo Pocket / Color, Mega Drive, Master System, Game Gear, SG-1000, Sega CD, WonderSwan / Color, PICO-8, Sega Saturn ([Cores](#cores)).
- **Pixel-art launcher:** cover art, favourites, history, play counts, sortable lists, and a per-game/folder options menu ([Launcher](#launcher)).
- **Drop-in shaders:** built-in Off / LCD grid / DMG (Game Boy) screen shaders, and any `.glsl` you put in `ROMS:/galla/shaders/` shows up in the shader list automatically ([Shaders](#shaders)).
- **BIOS checks:** the launcher names the BIOS file a system needs instead of failing silently ([BIOS files](#bios-files)).
- **On-device settings:** timezone, clock format, battery percentage, hide empty systems, sort, brightness, volume, screen timeout, show FPS; colour scheme, font size, list density, shader and boot logo; Wi-Fi and an SSH server (ssh/scp as root, password set on the device); and the core each system uses, with that core's own settings ([Configuration](#launcher)). Left/Right nudge a value by one, A cycles or toggles it.
- **Performance HUD:** RetroArch supports FPS, frame count, statistics, memory use and core-status OSD counters. Set `ROMS:/galla/overlay.conf` (`fps_show=1`, `framecount_show=1`, `statistics_show=1`, `memory_show=1`, `core_status_enable=1`) to enable the counters you want. The existing `ROMS:/galla/showfps` switch remains compatible. Gallium reads the same FPS/frame-count/statistics options and draws a lightweight HUD over its game output.
- **Core Installer and per-core settings:** install alternative cores over Wi-Fi (or from the SD card), pick the default core per system, and tune every core (built-in or installed) from the launcher ([Core Installer](#core-installer), [Core settings](#core-settings)).
- **Safe updates without reflashing:** **Configuration > Check for updates** downloads the latest release over Wi-Fi, or drop `update.tar` into `ROMS:/update/` and reboot ([Updating](#updating)).
- **Hackable from a PC:** boot logo, `retroarch-user.cfg`, `env.sh`, launcher scripts in `galla/apps`, and a `retroarch-last.log` that explains slow games.

# Join the Discord!
By joining our [Discord Server](https://discord.gg/PmQeRvpGa), you can help grow our community as well as chat with us, get support and much more.

## Documentation

Read the full [GallaOS documentation](https://gallaos.github.io/docs/) on the project website.

- [Overview and features](https://gallaos.github.io/docs/overview.html)
- [Build, install, and update](https://gallaos.github.io/docs/getting-started.html)
- [ROMs and launcher](https://gallaos.github.io/docs/roms-and-launcher.html)
- [Emulators, cores, and BIOS](https://gallaos.github.io/docs/emulation.html)
- [Customization and connectivity](https://gallaos.github.io/docs/customization-and-connectivity.html)
- [Boot and runtime architecture](https://gallaos.github.io/docs/system-architecture.html)
- [Troubleshooting and development](https://gallaos.github.io/docs/troubleshooting-and-development.html)

## Important boot requirements

- The SD card's **GALLA partition must remain partition 2**; U-Boot scans `mmc 1:2`.
- The stock SPL does not boot from the SD card. [A custom SPL](https://github.com/beebono/rg-rotate-linux) on the
  eMMC is required unless one is already installed and configured to scan the SD card.
- Do not use an empty `uboot` partition. See the [boot guide](https://gallaos.github.io/docs/getting-started.html)
  before writing an image.

## License

GallaOS's own code is released under the [MIT License](LICENSE).

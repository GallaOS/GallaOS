# ROMs and launcher

## ROMs

Copy games to `ROMS:/roms/` from a PC. Put them in the root, in a folder, or in folders inside folders; every level is scanned.

- **System** is guessed from a folder in the path named after a system (`gba`, `GBA`, ...), otherwise from the file extension. A `.zip` fits every system, so a `.zip` outside a system folder (or any file nobody recognises) lands under **Unknown** until you set a system or core on it.
- A `.bin` next to a `.cue` is treated as a CD track and hidden. Sega CD games: `.cue` (+ `.bin` tracks), `.chd` or `.iso`.
- **Options menu:** press **Select** on a game or folder in the launcher for **Rename**, **System**, **Core** and **Reset**. A system or core set on a folder applies to everything inside it, unless a deeper folder or the game has its own. Setting a system on an item also drops a core inherited from a parent.
- Choices are saved by path in `ROMS:/galla/overrides` (tab-separated: path, name, system, core), so ROM files are never modified. Moving or renaming a file on the card loses its overrides.

## Launcher

Xenon is the pixel-art SDL2 frontend, maintained in the separate [Xenon frontend repository](https://github.com/GallaOS/GallaOS-Xenon). The interface is drawn with SDL's software renderer on a logical 240x240 canvas and integer-scaled for the display. It normally presents directly to `/dev/fb0`; if framebuffer access is unavailable, it falls back to an SDL texture. Set `XENON_UI_VIDEO=sdl` to force that fallback. The pixel font and icon artwork are compiled into the frontend.

| Tile | Opens |
| --- | --- |
| Games | The folders in the root of `ROMS:/roms/`, then any games sitting there. Open a folder to browse into it; B goes up one level |
| Collection | favourites |
| History | recently played |
| Applications | **Core Installer**, **RetroArch** (its own menu, no game loaded; Quit RetroArch returns here), then `ROMS:/galla/apps/*.sh` scripts, including **Galla Xplorer** (see [Apps](#apps)) |
| Information | Activity Tracker, Screenshots, Storage Space, Input Tester, Device Details, BIOS Files, Credits, Reload Frontend, Third Party |
| Configuration | General Settings, Customisation, Connectivity, Bluetooth, Emulators, Power, Storage, Backup, and Check for updates |
| Reboot / Shutdown | confirmation dialog |

Controls: D-pad moves, **A** selects/opens, **B** goes back (up one folder when browsing), **X** toggles favourite, **Select** opens the options menu for the highlighted game or folder. In the rename keyboard: A types, X deletes, Select toggles shift, Start saves, B cancels.

**Configuration pages:**

- **General Settings:** Timezone, Clock format, Battery percentage, Hide empty systems, Game list sort, Brightness, Volume, Screen timeout, Show FPS.
- **Customisation:** Color scheme (Crimson, Orange, Gold, Green, Teal, Blue, Purple, Pink, Mono), Font size, List density, Artwork (Pixelated or Full resolution), Game sort, Shader, and Boot logo (Default or Custom).
- **Connectivity:** Wi-Fi network controls; see [Wi-Fi](customization-and-connectivity.md#wi-fi).
- **Bluetooth:** enable/disable Bluetooth, view paired devices, connect/disconnect, forget devices, and scan/pair new devices.
- **Scraper:** source (SteamGridDB, Libretro or LaunchBox), SteamGridDB API key, which systems to scrape and a Start scraping button that downloads cover art into `ROMS:/artwork/`; see [Scraper](customization-and-connectivity.md#scraper-artwork).
- **Emulators:** one row per system with the core it runs; see [Core settings](emulation.md#core-settings).
- **Power:** **Power button**, Sleep (default) or Off; **Auto-sleep after idle**, Never (default) or 1 / 2 / 5 / 10 / 15 / 30 minutes; see [Sleep](customization-and-connectivity.md#sleep-power-button).
- **Storage, Backup:** these sections are present in the frontend navigation; their actual actions depend on the GallaOS system-side implementation.
- **Check for updates:** see [Updating](getting-started.md#updating).

Optional cover art: put it in `ROMS:/artwork/` using the same path as the ROM, with `.png` (or `.jpg`/`.jpeg`) added after the full ROM file name, extension included. The Customisation > Artwork setting switches between Pixelated (scaled to the launcher's logical canvas) and Full resolution presentation. For example `ROMS:/roms/gb/gigidy/mario.gb` gets `ROMS:/artwork/gb/gigidy/mario.gb.png`. Because the ROM's own extension is kept, `mario.gb`, `mario.nes` and `mario.sfc` in the same folder can each have their own art. It is shown beside the selected game. The older flat `ROMS:/galla/covers/<rom file name without extension>.png` still works as a fallback; games without art get a generated card. Favourites, history, play counts, settings and overrides live in `ROMS:/galla/`.

Font and icon art are maintained in the separate frontend repository. Edit `tools/gen-pixel-assets.py` there and run it to regenerate `src/xenon-pixel.h`.

## Apps

Extra apps live in the separate [GallaOS-Argon repository](https://github.com/GallaOS/GallaOS-Argon), each in its own folder. Buildroot clones the `main` branch and builds them into the image (`BR2_PACKAGE_GALLA_XPLORER=y` in `galla_defconfig`). Each app installs its binary under `/usr/bin` and a launcher script under `/usr/share/galla/apps/`; at boot `S30galla-roms` copies any launcher that is not on the card yet into `ROMS:/galla/apps/`, so it shows up under **Applications**. An existing launcher on the card is never overwritten, so your edits survive; delete it to get the shipped one back.

**Galla Xplorer** is a file explorer for the GALLA and ROMS partitions: browse, view text files, copy, cut, paste, delete, rename, make folders, mark several files, and open or extract `.zip` files. Buttons: D-pad moves, **A** opens, **B** goes up a folder, **Y** marks, **X** opens the action menu, **Start** selects all. GALLA is mounted read-only; the first change there asks for confirmation, unlocks it, and locks it again when you leave the drive list. Settings are kept in `ROMS:/galla/xplorer.cfg`.

## Core loader (RetroArch or Gallium)

**Configuration > Emulators** starts with a **Core loader** row; Left/Right (or A) switches it between **RetroArch** (default) and **Gallium**. The choice is saved as one word (`retroarch` or `gallium`) in `ROMS:/galla/loader`, and `galla-session` reads it at every launch.

Gallium is GallaOS' own small libretro loader, kept in the separate [GallaOS-Gallium repository](https://github.com/GallaOS/GallaOS-Gallium) (package `gallium`, binary `/usr/bin/gallium`). It runs the same cores with SDL2 video, ALSA audio and the same button map, keeps the same `.srm` saves in `ROMS:/galla/saves`, and applies the core settings chosen under Emulators. It has no save states. The in-game side menu is the same one RetroArch gets (a tap of **Menu**: Resume / Restart / Shader / Quit, drawn by `galla-gamemenu` as an overlay on top of the game, which Gallium reads from the same overlay screens and stdin command FIFO); **Menu + Select** returns to the launcher. Cores that need a GL context (Nintendo 64, Dolphin, Flycast, ...) and zipped content for cores that want a plain file make Gallium exit with status 3, and that game starts in RetroArch instead, so the switch is safe to leave on. Gallium's log is `ROMS:/galla/gallium-last.log`.

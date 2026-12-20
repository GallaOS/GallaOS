# Emulation

This document covers supported cores, standalone arcade emulators, BIOS files,
core installation, and per-core configuration.

## Cores

Libretro cores are in `br2-external/package/emulators/libretro/galla-core-<name>/`, listed in `package/emulators/libretro/galla-cores/Config.in`; shared build macros are in `br2-external/external.mk`.

| System | Extensions | Core | Package |
| --- | --- | --- | --- |
| Neo Geo Pocket (Color) | `.ngp` `.ngc` `.ngpc` `.npc` | `mednafen_ngp_libretro.so` | `galla-core-ngp` |
| NES / Famicom, Famicom Disk System | `.nes` `.unf` `.unif` `.fds` `.qd` | `fceumm_libretro.so` | `galla-core-fceumm` |
| Super Nintendo | `.sfc` `.smc` `.swc` `.fig` | `snes9x_libretro.so` | `galla-core-snes9x` |
| PC Engine / TurboGrafx-16, PC Engine CD | `.pce` `.sgx` `.cue` `.chd` | `mednafen_pce_fast_libretro.so` | `galla-core-pce` |
| Atari 2600 | `.a26` `.bin` | `stella2014_libretro.so` | `galla-core-stella` |
| PICO-8 (FAKE-08) | `.p8` `.png` | `fake08_libretro.so` | `galla-core-fake08` |
| PlayStation | `.cue` `.chd` `.pbp` `.iso` `.m3u` | `pcsx_rearmed_libretro.so` | `galla-core-pcsx-rearmed` |
| Sega Saturn | `.cue` `.chd` `.iso` `.ccd` `.mds` `.bin` `.m3u` `.zip` | `yabause_libretro.so` | `galla-core-yabause` |
| Nintendo 64 | `.z64` `.n64` `.v64` `.zip` | `mupen64plus_next_libretro.so` | `galla-core-mupen64plus-next` |
| Sega Dreamcast | `.gdi` `.cdi` `.chd` `.cue` `.m3u` | `flycast_libretro.so` | `galla-core-flycast` |
| Sony PSP | `.iso` `.cso` `.pbp` `.chd` `.elf` | `ppsspp_libretro.so` | `galla-core-ppsspp` |
| Neo Geo AES / MVS | `.neo` | `geolith_libretro.so` | `galla-core-geolith` |
| Sega / Nintendo Triforce | `.iso` `.gcm` | `dolphin_libretro.so` | `galla-core-dolphin` |
| Sega Model 1, Model 2 | `.zip` `.7z` | `mame_libretro.so` | `galla-core-mame` |
| Sega Model 3 | `.zip` | `supermodel_libretro.so` | `galla-core-supermodel` |
| Game Boy / Color | `.gb` `.gbc` | `gambatte_libretro.so` | `galla-core-gambatte` |
| Game Boy Advance | `.gba` | `mgba_libretro.so` | `galla-core-mgba` |
| Mega Drive, Master System, Game Gear, SG-1000, Sega CD | `.md` `.gen` `.smd` `.bin` `.sms` `.gg` `.sg` `.cue` `.chd` `.iso` | `genesis_plus_gx_libretro.so` | `galla-core-genesis-plus-gx` |
| WonderSwan / Color | `.ws` `.pc2` `.wsc` | `mednafen_wswan_libretro.so` | `galla-core-wswan` |

`board/rg-rotate/overlay/etc/galla/cores.conf` is the single map the launcher and `galla-session` read, one system per line:
`system folder name | menu name | tag | core | extensions`. The folder name is what the launcher matches against folders in a path.
To add a system: copy a `galla-core-*` directory, source its `Config.in` from `galla-cores/Config.in`, set `BR2_PACKAGE_GALLA_CORE_<NAME>=y` in `galla_defconfig`, add a line to `cores.conf`, and add its settings to `coreopts.conf` (the coreinst test fails if a core has none).

The Core choice in the options menu lists every core named in `cores.conf`, whatever the system.
Core source revisions are pinned in each `galla-core-*.mk`; bump the revision there to update a core. Yabause is software-rendered and Saturn performance varies substantially by game and device. PICO-8 cartridges go in `ROMS:/roms/pico8/` (or any folder named `pico8`); FAKE-08 supports `.p8` and cartridge `.png` files. FAKE-08 is a compatibility implementation, not the official PICO-8 runtime.
Nintendo 64 uses Mupen64Plus-Next (GLideN64, GLES3 build, aarch64 dynarec); performance varies by game. The pad has no analog sticks, so for N64 cores the D-pad also drives the left stick; the C buttons default to the right stick and can be remapped in RetroArch's Quick Menu > Controls. Core options are written once to `ROMS:/galla/n64-core-options.cfg` (edit from a PC; delete to restore the defaults). ParaLLEl N64 is offered in the Core Installer as an alternative; it must be a GLES (or GL-free) aarch64 build to load.
Sony PSP uses PPSSPP (upstream release, built with CMake `LIBRETRO=ON`, OpenGL ES renderer, arm64 JIT, no Vulkan). Put games in `ROMS:/roms/psp/`. No BIOS is needed; PPSSPP's asset folder is copied to `ROMS:/bios/PPSSPP` on first launch. The D-pad also drives the analog stick and RetroArch is pinned to the two fast cores. Core options are in `ROMS:/galla/psp-core-options.cfg`. Expect lighter 2D and early 3D titles to run well; heavy games may need frameskip.

Sega Dreamcast uses Flycast (upstream release, built with CMake `LIBRETRO=ON`, GLES 3 renderer, arm64 dynarec, no Vulkan). Put games in `ROMS:/roms/dreamcast/` (or any folder named `dreamcast`); `.gdi` and `.cdi` are recognised anywhere, while `.chd` / `.cue` need the folder because other CD systems share them. The `.bin` / `.raw` tracks next to a `.gdi` are hidden. As on N64 the D-pad also drives the left stick. Core options (640x480, threaded rendering, automatic frame skip, audio DSP off) are written once to `ROMS:/galla/dreamcast-core-options.cfg`. Naomi / Atomiswave arcade sets are not set up as a system.
Neo Geo uses Geolith, which loads `.neo` files (one file per game, converted from MAME sets with the tools in the Geolith project), not MAME `.zip` sets; put them in `ROMS:/roms/neogeo/` (`.neo` is recognised anywhere). It needs `neogeo.zip` in `ROMS:/bios/`. Core options (MVS hardware) are written once to `ROMS:/galla/neogeo-core-options.cfg`; set `geolith_system_type` to `aes` or `uni` from a PC. Neo Geo CD discs (`.cue` / `.chd`) work if you set the Geolith core on them in the options menu and add `neocd.zip` / `neocdz.zip` to `bios`. FinalBurn Neo is offered in the Core Installer for `.zip` sets.


### Sega / Nintendo Triforce (Dolphin core)

Triforce arcade games run in RetroArch with the **Dolphin libretro core** (`dolphin_libretro.so`, package `galla-core-dolphin`), which carries Triforce support and switches to Triforce mode by itself when it detects a Triforce game. Only Triforce is set up: there is no GameCube or Wii system. It is an ordinary core like the others: it lives in the root filesystem, uses RetroArch's controls, in-game menu, saves and states, and is listed under Configuration > Emulators.

- Games go in `ROMS:/roms/triforce/` (the folder name is required: `.iso` is shared with other systems). Use one **decrypted `.iso` per game**, not MAME archives.
- **Firmware:** Triforce needs `segaboot.gcm`, which you supply. Put it in `ROMS:/bios/` (or `ROMS:/bios/triforce/`); it is copied to the core's user folder, `ROMS:/galla/saves/dolphin-emu/User/Triforce/`, the first time a Triforce game starts. A copy already there is kept. If you used the old standalone Dolphin, the copy in `ROMS:/galla/dolphin/Triforce/` is picked up the same way.
- **Dolphin's data:** the core needs Dolphin's `Sys` folder. It ships inside the root filesystem (`/usr/share/galla/dolphin-emu/Sys`) and `galla-session` points the core's system directory at it for Triforce launches, so nothing has to be copied to `ROMS:/bios`.
- **Pad:** map the Triforce controls (Coin, Service, Test) with RetroArch's own controls menu (in-game menu, or Applications > RetroArch). There is no separate Dolphin Setup any more. The D-pad also drives the left analog stick, as for N64 and Dreamcast.
- **Core options:** a profile is written once to `ROMS:/galla/triforce-core-options.cfg` (hardware renderer, native resolution, **separate CPU thread off**: on aarch64 the core's default of the ARM64 JIT plus a separate CPU thread is reported to hang on start). Edit it from a PC, or use Configuration > Emulators. Delete it to get the defaults back. RetroArch is pinned to the two fast cores for this core, like Dreamcast.
- The Mali-G52 and two Cortex-A75 cores are well below what Dolphin is normally run on: some games may not reach full speed.
- **Upgrading from the standalone Dolphin:** `ROMS:/galla/dolphin.sqfs` is deleted by the next update, the Dolphin Setup entry in Applications is removed, and a game or folder that had Dolphin picked as its core now uses this core. The old `ROMS:/galla/dolphin/` folder is no longer used and can be deleted.

### Sega Model 1 / 2 / 3 (MAME and Supermodel)

Sega Model 1 and 2 run in the **MAME libretro core** (`mame_libretro.so`, package `galla-core-mame`); Model 3 runs in the **Supermodel libretro core** (`supermodel_libretro.so`, package `galla-core-supermodel`). Both are launched by RetroArch like every other system, so save states, shaders, the quit combo and the volume keys work as usual. They replace the old standalone Keisho emulator.

- **Games** are MAME-format `.zip` sets in `ROMS:/roms/model1/`, `model2/` and `model3/`. Leave them zipped and un-renamed. For Model 1 and 2, a game's parent set and the BIOS set go in the same folder as the game. Model 3 needs no BIOS: everything is in the game's zips.
- **MAME core:** current MAME (libretro/mame) built with only `src/mame/sega/model1.cpp` and `model2.cpp` (the `SOURCES=` filter), so it is small and quick to build. It is software rendered, and it needs a recent ROM set (the same era as the pinned MAME), so an old set can report missing or bad files. Model 2 is heavy: some games will not reach full speed on the two Cortex-A75 cores.
- **Supermodel core:** GLES 3 (New3D renderer). `galla-session` gives it a system folder in `/run/galla` that links to `supermodel/Config/Games.xml` (its ROM database, shipped at `/usr/share/galla/supermodel`). A profile is written once to `ROMS:/galla/model3-core-options.cfg`: the **ARM64 PowerPC recompiler on** (it is marked experimental upstream, but the interpreter is far too slow here; turn it off in Configuration > Emulators if a game misbehaves) and native 496x384. Delete the file to get the defaults back.
- RetroArch is pinned to the two fast Cortex-A75 cores for both cores, and the D-pad also drives the left stick (like N64 and Dreamcast), so driving games can steer.
- **Upgrading from Keisho:** a `ROMS:/galla/keisho.sqfs` on the card is deleted by the next update, the *Keisho Setup* entry in Applications is removed, and a game or folder that had Keisho picked as its Core uses the system's default core instead. The old `ROMS:/galla/keisho/` folder (settings, NVRAM, save states) is no longer used and can be deleted; Keisho's NVRAM and states do not carry over to the new cores.

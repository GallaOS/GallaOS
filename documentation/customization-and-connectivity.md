# Customization and connectivity

## Frontend appearance

The frontend's **Configuration > Customisation** page includes:

- **Color scheme:** Crimson, Orange, Gold, Green, Teal, Blue, Purple, Pink, or Mono.
- **Font size:** Normal or Large.
- **List density:** Comfortable or Compact.
- **Artwork:** Pixelated or Full resolution cover-art presentation.
- **Game sort:** A-Z, Most played, Recently played, or Favourites first.
- **Shader** and **Boot logo**.

The **Configuration > General Settings** page includes timezone, 12-/24-hour clock, battery percentage, hiding empty systems, game-list sort, brightness, volume, screen timeout, and the Show FPS toggle. Brightness is shown as unavailable when the device does not expose a supported control.

## Shaders

Pick one under **Configuration > Customisation > Shader** (Left/Right or A), or cycle them from the in-game menu. Built in: Off, LCD grid, LCD 3x and DMG (Game Boy).

Shaders are found automatically, with nothing to register:

- **On the SD card:** drop a single-pass `.glsl`, plus any files it uses, into `ROMS:/galla/shaders/`. A bare `.glsl` gets a single-pass preset generated for it. A card shader with the same name as a built-in one replaces it.
- **In the source tree:** put the same files in `the [GallaOS-Radon repository](https://github.com/GallaOS/GallaOS-Radon)`.

The menu name is the file name (`my-shader.glsl` shows as "My shader"). To set a nicer one, put `// galla-name: My Shader` in the first lines of the `.glsl`. Shaders must be GLSL ES 1.00 (see `lcd-grid.glsl` for the layout). They apply to hardware-rendered cores (N64, Dreamcast) too, because RetroArch is built with GLES3 support (`--enable-opengles3`). The built-in files are installed from the standalone GallaOS-Radon repository to `/usr/share/galla/shaders`. At game start `galla-session` copies both folders into `/run/galla/shaders`, which RetroArch cycles through.

## Boot logo

`galla-display` draws the default logo (the launcher's red/black gradient with **GALLA**). It follows the **Color scheme** chosen in Settings > Customisation: the first paint is always the original crimson (the SD card is not mounted yet), then once the card is up `S30galla-roms` runs `galla-display theme`, which repaints the logo in the saved scheme; the update progress bar uses the scheme too. A custom picture or a `bootlogo.ppm` shipped in the overlay is shown as is, never recolored. To use your own, add a binary PPM (`P6`, 8-bit, ideally 240x240 or 720x720, under ~1.7 MB) at `br2-external/board/rg-rotate/overlay/usr/share/galla/bootlogo.ppm`. Keep the bottom edge free for the update progress bar. Preview the default with `br2-external/package/galla/galla-display/tests/preview.sh <outdir>`.

## Wi-Fi

**Configuration > Connectivity** has the Wi-Fi controls: **Wi-Fi** (on/off, remembered across boots), **Network** and **IP address** (live status), **Join network** (scans, pick a network with A, type the password on the on-screen keyboard; X rescans) **Forget network** and **Test connection**. Open networks join without a password. In the password keyboard Select = shift, **Y = symbols page**, X = delete, Start = join.

It is a thin layer over `wpa_supplicant` + `udhcpc`, driven by `/usr/bin/galla-wifi` (`status|on|off|scan|connect|forget|test`) and started at boot by `S36galla-wifi`. The saved network and the on/off flag live on the card in `ROMS:/galla/wpa_supplicant.conf` and `ROMS:/galla/wifi`. The interface is assumed to be `wlan0`; it needs the Unisoc WCN Wi-Fi driver from the kernel tree plus the firmware already in the overlay (`wcnmodem.bin`, `sprd/wifi_board_config*.ini`). **Test connection** (`galla-wifi test`) checks the link in three steps and reports the first one that fails: the router (gateway ping), the internet (ping 1.1.1.1, then 8.8.8.8) and DNS (resolving github.com). Exit codes: 0 ok, 1 Wi-Fi off, 2 not connected, 3 router unreachable, 4 no internet, 5 DNS failed. If the driver does not create `wlan0` the page shows "No chip found".

### Bluetooth

Configuration > Bluetooth has an on/off switch, the connected device, **Paired devices** (A connects / disconnects, X forgets) and **Add device** (scans for a few seconds, A pairs; no PIN, so game pads, most keyboards and mice). It is a thin layer over BlueZ, driven by `/usr/bin/galla-bluetooth` (`status|on|off|boot|restore|save|scan|list|pair|connect|disconnect|forget`) and started at boot by `S37galla-bluetooth`. The on/off flag is `ROMS:/galla/bluetooth` and the pairings are kept in `ROMS:/galla/bluetooth.tar` (FAT cannot hold BlueZ's `AA:BB:...` folder names). The kernel tree's Unisoc WCN Bluetooth driver must register `hci0`; if the chip is a UART instead, put the `hciattach` arguments in `ROMS:/galla/bt-hciattach`. With no adapter the page shows "No adapter found".


## Bluetooth

The frontend exposes Bluetooth under **Configuration > Bluetooth**. It provides an on/off control, connected-device status, a **Paired Devices** list (A connects or disconnects; X forgets), and **Add Device** to scan and pair nearby devices. Pairing is intended for devices that do not require a PIN, such as many gamepads, keyboards, and mice.

The frontend calls `/usr/bin/galla-bluetooth`; the system-side service and BlueZ configuration must be present for these controls to work. Pairing runs a temporary `NoInputNoOutput` agent in the same `bluetoothctl` session as the pair request, which supports Just Works devices without a PIN prompt. Bluetooth service and BlueZ command diagnostics are written to `ROMS:/logs/bluetooth.log`. The on/off flag and saved pairing data are stored on the ROMS partition as described by the GallaOS runtime implementation.

## Play time

**Information > Activity Tracker** shows each game's play count and total play time, with the total for all games on the first row. Time is recorded in `ROMS:/galla/playtime` when you exit a game; sessions under 10 seconds are ignored, and a session ended by powering off from inside the game is not counted.

## Scraper (artwork)

**Configuration > Scraper** downloads cover art for your games:

- **Source:** Left/Right or A switches between **SteamGridDB**, **Libretro** and **LaunchBox**.
- **LaunchBox box art:** the 3D box is used first, and the front cover only when there is no 3D box. Games that already have art are skipped, so add `overwrite=1` to replace existing covers.
- **SteamGridDB key:** (SteamGridDB only) press A and type your API key on the on-screen keyboard (create one under *Preferences > API* on steamgriddb.com). Libretro and LaunchBox need no key or account.
- **Systems:** A opens a list; A toggles **All systems** or individual systems.
- **Start scraping:** needs Wi-Fi (see above). It runs in the background, the page shows progress, and the same row turns into **Stop scraping**. Games that already have art are skipped.

Everything is stored in `ROMS:/galla/scraper.cfg`. Art is saved to `ROMS:/artwork/<same path as the ROM>.png`, e.g. `ROMS:/roms/n64/Super Mario 64.z64` gets `ROMS:/artwork/n64/Super Mario 64.z64.png`.

The work is done by `/usr/bin/galla-scraper` (`run|status`; needs `curl`, `jq` and `unzip`, all in the image).

- **LaunchBox:** the first run downloads the [LaunchBox Games Database](https://gamesdb.launchbox-app.com/) (about 110 MB) and builds an index in `ROMS:/galla/launchbox/`, reused for 7 days. Games are matched by title or alternate title. Arcade-style file names such as `sfa2.zip` need Select > Rename first.

- **SteamGridDB:** each game is searched by its cleaned file name (or the name from Select > Rename) and the best-scored grid is saved, PNG preferred. SteamGridDB has no dedicated "3D box" category, so the result is whatever the community uploaded. Optional hand-added lines in `scraper.cfg`: `styles=alternate,material`, `dimensions=600x900,512x512`, `overwrite=1`.
- **Libretro** (`thumbnails.libretro.com`): flat 2D box art, matched by exact No-Intro file name. The ROM's own name is tried first, then the cleaned name with a region tag (USA, Europe, World, Japan ...). Games whose names do not match are counted as not found. Systems without a libretro folder (arcade, PICO-8 ...) are skipped.

## Sleep (power button)

A tap on the power button puts the device to sleep and the next tap wakes it, with the game or launcher exactly where it was (like suspend on the Steam Deck). Shutdown and Reboot stay in the launcher's main menu. **Configuration > Power > Power button** switches the button to Off (it then does nothing); the setting is the file `ROMS:/galla/powerbtn` (`Sleep` or `Off`) and applies at once.

**Auto-sleep after idle.** **Configuration > Power > Auto-sleep after idle** (Never, 1, 2, 5, 10, 15 or 30 minutes; Never by default) puts the device to sleep by itself, with the same sequence as a power tap, once no button has been pressed for that long, in the launcher or inside a game. `galla-power` watches every input device that can send keys (built-in buttons and Bluetooth pads), so any press restarts the timer, and so does waking the device. Analog-stick movement alone does not count as activity. The setting is the file `ROMS:/galla/autosleep` (seconds; missing, `0` or under 10 means Never) and takes effect at once or within about 10 seconds. It works even when the power button is set to Off. If an update is running the sleep is skipped and the timer starts over; the timer also waits while the scraper or a core install is running (a power tap still sleeps then). The launcher's own **Screen timeout** is separate: it only blanks the screen and does not suspend.

What happens on a tap, run by `galla-power` (watches the key, started by `/etc/inittab`) and `/usr/bin/galla-suspend`:

1. **pre:** the running emulator (RetroArch) or the launcher is frozen with SIGSTOP, the backlight goes off at once (so the device looks asleep right away) and then the card is synced. Nothing is saved or closed, so nothing can be lost or half-loaded. No sleep starts while an update is installing.
2. **deep:** `mem` is written to `/sys/power/state` (suspend-to-RAM, `deep` mode if the kernel offers it). The kernel freezes everything, the hardware watchdog is paused around it, and the call returns when the device wakes.
3. **post:** backlight and CPU governors are restored, the frozen process continues, the launcher is told it was woken (so its screen timeout restarts), and Wi-Fi is asked to rejoin.

If the kernel cannot suspend (no `mem` in `/sys/power/state`, or a driver refuses), the device falls back to a **soft sleep**: same freeze, screen off and the CPU at `powersave`, but the SoC keeps running, so the battery drains faster than in a real suspend. The next tap runs step 3. The time spent asleep is not counted as play time in the Activity Tracker.

**Power off after a long sleep.** A suspended device still draws a little, and one left in a bag for days can end up deeply discharged. Set `SLEEP_SHUTDOWN_MIN=<minutes>` in `ROMS:/galla/power.conf` (default 0 = never) and `galla-suspend` sets the RTC wake alarm (`/sys/class/rtc/rtc*/wakealarm`) before suspending. If the device is still asleep when the alarm fires, it lets the frozen game run just long enough to handle SIGTERM (so it writes its save), keeps the screen dark and powers off; the game's in-memory state is lost, saves on the card are not. A normal wake clears the alarm. Without an RTC wake alarm the option does nothing (the log says so).

`ROMS:/galla/power-last.log` (also `/run/galla/power.log`) records the last sleep: which processes were frozen, which mode was used, how long the kernel slept, which interrupt woke it, the driver that vetoed a refused suspend, and the kernel's PM messages. If a tap only ever gives a soft sleep, that log says why.

Options, all optional, in `/etc/galla/power.conf` or `ROMS:/galla/power.conf`: `STOP_PROCS` (the processes to freeze), `BUSY_PROCS` (block every sleep while they run), `BUSY_AUTO_PROCS` (block only the idle timer), `HOOK_TIMEOUT` (seconds before a stuck hook is killed, default 5), `SLEEP_SHUTDOWN_MIN` (see below); `*.sh` hooks in `ROMS:/galla/suspend.d/` and `ROMS:/galla/resume.d/` run before sleeping and after waking (for example to switch a radio off and on again).

For a real suspend the board needs a kernel with `CONFIG_SUSPEND` (the build's `linux.fragment` asks for it), drivers that implement suspend/resume (display, Wi-Fi, Bluetooth, audio, storage), and a power key that is a wakeup source (`wakeup-source` on its node in the device tree). `galla-power` enables `power/wakeup` on the key's device at start. `galla-suspend now`, run from a shell, does one full cycle for testing.

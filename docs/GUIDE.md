# High FPS guide

Everything that does not fit in the [README](../README.md). New here? Start with [Installation](../README.md#installation) and [Quick start](../README.md#quick-start).

**Use it:** [Settings](#settings) · [REPENTOGON](#repentogon-and-project-babylon) · [Steam Deck and Linux](#steam-deck-and-linux) · [Troubleshooting](#troubleshooting)<br>
**Go deeper:** [What's different](#whats-different-from-the-original) · [What was tested](#what-was-tested) · [How it works](#how-it-works) · [Development](#development) · [Credits](#credits)

## What's different from the original

The original proved the idea; this fork keeps its engine and builds on it. The full list is in the [changelog](../CHANGELOG.md).

**New**
- **Settings in the game.** A Mod Config Menu page (frame limit, G-Sync / FreeSync / VRR, FPS counter, mod graphics, update notices) instead of an ini file, stored once for every save slot.
- **REPENTOGON.** A released DLL that works inside the REPENTOGON launcher's copy of the game: stable 1.1.x, and Project Babylon as a preview.
- **Update notice.** The settings page tells you when a newer DLL is out.

**Smoother**
- **Shorter hitches** entering a room: a file cache that never loses entries, and no burst of catch-up updates after a stall.
- **Beams, Mom's Knife and the Forgotten's club** move with the player instead of trailing a tick behind.
- **Big-room backgrounds and co-op scrolling** no longer bounce or judder.
- **Entities a mod moves** from a render callback stay where the mod put them.

**Fixed**
- Text in mod menus was see-through.
- Mod Config Menu and Dead Sea Scrolls menus scrolled several entries per key press.
- A frame cap below 60 slowed the game itself, for example the 60 limit with VRR on.
- A rare crash on startup, a Lua panic with mods that make `_G` strict, settings lost when the game folder had non-ASCII characters, and a second game process stopping the DLL from starting.

## Features

| Feature | What you get |
|---|---|
| **Smooth at any refresh rate** | Real in-between frames at your refresh rate or a limit you choose; logic stays at 60 updates a second, so timing and seeds do not change |
| **Settings in the game** | A Mod Config Menu page: frame limit, G-Sync / FreeSync / VRR, FPS counter, mod graphics mode. Stored once for every save slot |
| **Shorter hitches** | A file cache that never loses entries, and no burst of catch-up updates after a room load |
| **Menus that behave** | Mod Config Menu and every Dead Sea Scrolls menu scroll one entry per key press at any frame rate |
| **REPENTOGON** | Works with the stable 1.1.x and, as a preview, with Project Babylon (REPENTOGON 2.x) |

### Requirements in detail

| Requirement | Details |
|---|---|
| Game | The Binding of Isaac: Repentance+ on Steam, up to date (v1.9.7.22); v1.9.7.20, v1.9.7.19 and v1.9.7.17 work too. On an unknown newer version the DLL does nothing if the game's code changed |
| REPENTOGON (optional) | Stable 1.1.x, or Project Babylon as a preview, started through the REPENTOGON launcher |
| System | Windows, or Steam Deck / Linux with Proton |
| Display | One that runs above 60 Hz |
| Settings page | [Mod Config Menu - Impure](https://steamcommunity.com/sharedfiles/filedetails/?id=3701683951) |

## Settings

Mod Config Menu, page **High FPS**. Changes apply at once and are stored in `isaac-highfps.ini` next to the DLL.

| Setting | What it does |
|---|---|
| FPS limit | No limit, 60, 90, 120, 144, 240 or 280 |
| G-Sync / FreeSync / VRR | Enable it for a variable refresh rate monitor. The game then stays a few frames under the limit, so use a limit at your refresh rate. With the 60 limit or no limit it changes nothing |
| FPS counter | Shows the frame rate at the top of the screen |
| Mod graphics | *Smooth* (default) or *compatible*. Use compatible only if another mod's HUD flickers or the game crashes while mods draw. Applies after a restart |
| Update notices | On by default: a short note at the first run says when a newer DLL is out. The page always shows it |

Menus and pauses run at 60, as in the original game, and so does the game while Mod Config Menu is open. The status line at the bottom of the page says whether the DLL is running.

## REPENTOGON and Project Babylon

The REPENTOGON launcher does not run the Steam executable. It keeps its own copy of the game in a `Repentogon` subfolder and starts that, so the DLL goes there instead.

1. Start the game once through the REPENTOGON launcher, so that the `Repentogon` folder exists. Close the game.
2. Download `winmm.dll` from [Releases](https://github.com/Rayekkk/isaac-highfps/releases/latest) (1.2.1 or newer) and copy it to `The Binding of Isaac Rebirth\Repentogon\winmm.dll`. Use `winmm.dll`, not the `dbghelp.dll` alternative.
3. Subscribe to the [High FPS - Settings](https://steamcommunity.com/sharedfiles/filedetails/?id=3851316734) Workshop item and start the game through the launcher.

The vanilla and the REPENTOGON copy can both have the DLL. Each keeps its own `isaac-highfps.ini`, so their settings are separate. On the REPENTOGON copy smooth mod graphics are not available, and other mods' drawing code runs at the display rate.

| REPENTOGON | Status |
|---|---|
| 1.1.x (stable) | Supported, checked with 1.1.3a |
| Project Babylon (2.x) | Preview |

> [!WARNING]
> **Project Babylon works now, but there is no guarantee it keeps working.** It replaces the game's Lua with LuaJIT and has not been officially released; this DLL was tried with a development build of 8 December 2026. If a newer Babylon crashes the game, delete `winmm.dll` from the `Repentogon` folder and [open an issue](https://github.com/Rayekkk/isaac-highfps/issues) with the log. The log line `[lua] runtime ABI:` says which kind of REPENTOGON the DLL found.

## Steam Deck and Linux

It works under Proton with one extra step. Wine prefers its own `winmm` over the one in the game folder, so add this launch option (right-click the game, **Properties**, *Launch Options*):

```
WINEDLLOVERRIDES="winmm=n,b" %command%
```

The Deck's LCD runs at 60 Hz, so there is nothing to gain there. It helps on the OLED model at 90 Hz and on an external screen. If the game crashes, set *Mod graphics: compatible*.

## Troubleshooting

| What you see | What to do |
|---|---|
| "High FPS DLL not installed" | Check that `winmm.dll` is in the right folder and that your antivirus has not removed it |
| "High FPS DLL is too old for this menu", or "DLL update available" | Install the latest release from [Releases](https://github.com/Rayekkk/isaac-highfps/releases/latest) |
| "High FPS needs an update for this game" | This release does not know your game version and the game runs at 60. Install the latest release, or open an issue |
| Nothing changes and there is no log file | Windows did not load the DLL. Check the folder, then try [the second file name](#if-windows-does-not-load-the-dll) |
| There is a log file but the game stays at 60 | The display runs at 60 Hz, or vsync is on. Check the refresh rate in Windows and turn vsync off for the game in your GPU driver |
| A mod's HUD flickers or trails behind moving enemies, or the game crashes while mods draw | Settings page: *Mod graphics: compatible*, restart |
| The download is blocked or the file disappears | Your browser or antivirus stepped in, see [Antivirus warnings](#antivirus-warnings) |

**Reporting a problem:** attach the log file, `%TEMP%\isaac-highfps.log` (or next to `winmm.dll` if that fails). Press `Win + R`, paste that and press Enter. On Steam Deck and Linux, `%TEMP%` is `steamapps/compatdata/250900/pfx/drive_c/users/steamuser/AppData/Local/Temp/`. [CHANGELOG.md](../CHANGELOG.md) lists the changes in each version.

### If Windows does not load the DLL

On a few systems `winmm.dll` is not picked up. The zip has the same DLL under a second name, `alternative-name\dbghelp.dll`:

1. Delete `winmm.dll` from the game folder.
2. Rename the game folder's own `dbghelp.dll` to `dbghelp.dll.bak`.
3. Copy `dbghelp.dll` from `alternative-name\` into the game folder.

To undo this, delete the copied file and rename the original back. Use one of the two names, never both. Steam's *Verify integrity of game files*, and some game updates, put the original `dbghelp.dll` back; repeat the steps after one.

### Antivirus warnings

Some browsers block the download, and Microsoft Defender has flagged the zip as `Trojan:Script/Wacatac.H!ml`. That is a false positive: the DLL is named like a Windows system file (that is how the game loads it without an installer), it changes the game's code in memory (removing the 60 FPS lock is not possible otherwise), and it is not signed. The DLL does not go online and does not touch other programs; the full source is here and `build.bat` builds it.

If Defender removed the file: *Windows Security → Virus & threat protection → Protection history*, select the entry, *Restore*, and add an exclusion for the file `winmm.dll` in your game folder.

## Updates

The Workshop item updates itself, the DLL does not. When a newer DLL is out, the settings page says so, and a short
note appears at the first run after starting the game. To update, close the game and replace `winmm.dll` with the one
from the [latest release](https://github.com/Rayekkk/isaac-highfps/releases/latest). Your settings stay.

### Uninstalling

Delete `winmm.dll` from the folder you put it in. If High FPS stops working after you reinstall or repair REPENTOGON, check that the file is still in the `Repentogon` folder.

<details>
<summary><b>Steam Deck and Linux</b></summary>

It works under Proton with one extra step. Wine prefers its own `winmm` over the one in the game folder, so add this launch option (right-click the game, **Properties**, *Launch Options*):

```
WINEDLLOVERRIDES="winmm=n,b" %command%
```

The Deck's LCD runs at 60 Hz, so there is nothing to gain there. It helps on the OLED model at 90 Hz and on an external screen. If the game crashes, set *Mod graphics: compatible*.

</details>

## What was tested

I tested version 1.2.1 in the game on Windows, with the vanilla game v1.9.7.22.

I tested version 1.2.0 in the game on Windows and on Linux with Proton, with the vanilla game, with REPENTOGON
1.1.3a and with a development build of Project Babylon from 8 December 2026.

Not tested by me: co-op.

## How it works

Three changes are made to the running game in memory; no file of the game is modified.

1. The 60 FPS limiter is switched off.
2. The game's logic gets its own clock, so it keeps its original speed.
3. For the frames in between, every moving thing is drawn where it would be at that moment.

Before anything is changed, every place the DLL is about to touch is compared with what it expects to find. If one does not match, that change is not made, and the game runs at 60 as usual. Other mods expect their main render pass to run 60 times a second, so the DLL keeps it there and shows what it drew on every frame in between. Details, and the globals the DLL publishes for mod authors, are in [docs/HOW-IT-WORKS.md](HOW-IT-WORKS.md).

## Development

You need MSVC (x86) and Python 3.

```
build.bat      -> build\winmm.dll and build\dbghelp.dll
package.bat    -> release\isaac-highfps-<version>.zip
```

The Workshop item is in `workshop/`. Its tests run with `python workshop/tests/test_main.py <folder with lupa>`. To upload it, copy `main.lua` and `metadata.xml` into the game's `mods\highfps_mcm_limit` folder and use the game's ModUploader.

## Credits

- [hunchcldev](https://github.com/hunchcldev/isaac-highfps) - the original High FPS mod
- [SachaMarino](https://github.com/MarinoSacha) - smooth room transitions and main menu
- The REPENTOGON team, whose published function signatures helped to put names to functions in the game. No REPENTOGON code is used.

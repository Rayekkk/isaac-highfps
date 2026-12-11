<p><img src="docs/banner.png" alt="isaac-highfps: Repentance+ at your monitor's refresh rate" width="100%"></p>

<div align="center">

[![Release](https://img.shields.io/github/v/release/Rayekkk/isaac-highfps?label=release&style=flat-square&logoColor=white&logo=github&color=C2410C)](https://github.com/Rayekkk/isaac-highfps/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/Rayekkk/isaac-highfps/total?label=downloads&style=flat-square&logoColor=white&color=15803D&logo=data%3Aimage%2Fsvg%2Bxml%3Bbase64%2CPHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHZpZXdCb3g9IjAgMCAyNCAyNCIgZmlsbD0iI2ZmZiI%2BPHBhdGggZD0iTTkgMmg2djhoNWwtOCA4LTgtOGg1ek0zIDIwaDE4djJIM3oiLz48L3N2Zz4%3D)](https://github.com/Rayekkk/isaac-highfps/releases)
[![Last commit](https://img.shields.io/github/last-commit/Rayekkk/isaac-highfps?label=last%20commit&style=flat-square&logoColor=white&logo=git&color=0969DA)](https://github.com/Rayekkk/isaac-highfps/commits/main)
[![License](https://img.shields.io/github/license/Rayekkk/isaac-highfps?label=license&style=flat-square&logoColor=white&logo=opensourceinitiative&color=9A6700)](LICENSE)<br>
[![Game](https://img.shields.io/badge/game-Repentance%2B_v1.9.7.20-6E40C9?style=flat-square&logoColor=white&logo=steam)](#requirements)
[![Platform](https://img.shields.io/badge/platform-Windows_%7C_Proton-0E7490?style=flat-square)](#requirements)

**High FPS for The Binding of Isaac: Repentance+.** The game runs at 120, 144, 240 Hz or more, with real in-between frames. Game speed, timing and seeds stay the same. Works with the vanilla game and with REPENTOGON.

[Features](#features) · [Requirements](#requirements) · [Installation](#installation) · [Quick start](#quick-start) · [Common problems](#common-problems) · **[Full guide](docs/GUIDE.md)**

</div>

> [!IMPORTANT]
> **This is a fork** of [hunchcldev/isaac-highfps](https://github.com/hunchcldev/isaac-highfps), maintained separately by Rayek. The high-FPS engine (the uncapped loop, the interpolation, the Lua gate and overlay) is hunchcldev's work, with the room-transition smoothing contributed by SachaMarino. See [what is different](docs/GUIDE.md#whats-different-from-the-original).

## Features

- **Any refresh rate:** real in-between frames, up to your monitor's rate or a limit you choose. The game's logic keeps its 60 updates a second.
- **[Settings in the game](docs/GUIDE.md#settings):** frame limit, G-Sync / FreeSync / VRR and an FPS counter, on a Mod Config Menu page.
- **[Shorter hitches](docs/GUIDE.md#whats-different-from-the-original):** when you enter a room, also with many mods.
- **Menus at normal speed:** Mod Config Menu and Dead Sea Scrolls menus scroll one entry per key press.
- **[REPENTOGON](docs/GUIDE.md#repentogon-and-project-babylon):** stable 1.1.x, and Project Babylon as a preview.
- **[Update notice](docs/GUIDE.md#updates):** the settings page says when a newer version is out.

No game file is changed. If a game update changes the code the mod relies on, the mod does nothing and the game runs at 60 as usual.

## Requirements

| Requirement | Details |
|---|---|
| **Game** | The Binding of Isaac: Repentance+ on Steam, v1.9.7.20. Versions 1.9.7.19 and 1.9.7.17 work too |
| **System** | Windows, or Steam Deck and Linux with Proton |
| **Display** | One that runs above 60 Hz |
| **Settings page** | [Mod Config Menu - Impure](https://steamcommunity.com/sharedfiles/filedetails/?id=3701683951) |
| **REPENTOGON** | Optional: 1.1.x, tested with 1.1.3a |

Not checked by me: co-op. Project Babylon works now, but it has not been officially released and [may stop working](docs/GUIDE.md#repentogon-and-project-babylon).

## Installation

1. Download the zip from [Releases](https://github.com/Rayekkk/isaac-highfps/releases/latest) and unzip it. You need only `winmm.dll`.
2. In Steam, right-click *The Binding of Isaac: Rebirth*, then choose **Manage → Browse local files**.

   ![Steam: right-click the game, Manage, Browse local files](docs/img/steam-browse-local-files.png)

3. Copy `winmm.dll` next to `isaac-ng.exe`, not into `mods` or a subfolder.

   ![The game folder with winmm.dll next to isaac-ng](docs/img/game-folder.png)

4. Subscribe to the [High FPS - Settings](https://steamcommunity.com/sharedfiles/filedetails/?id=3851316734) Workshop item. It is the settings page; without it the mod runs with no limit.

- **REPENTOGON:** start the game once through its launcher, then copy `winmm.dll` to the `Repentogon` subfolder instead. [More about REPENTOGON](docs/GUIDE.md#repentogon-and-project-babylon).
- **Steam Deck and Linux:** also add `WINEDLLOVERRIDES="winmm=n,b" %command%` to the game's launch options. [More about Proton](docs/GUIDE.md#steam-deck-and-linux).

### Updating and uninstalling

- **Update:** close the game and replace `winmm.dll` with the one from the latest release. The Workshop item updates itself.
- **Uninstall:** delete `winmm.dll` from the folder you put it in.

## Quick start

1. Start the game from Steam, or through the REPENTOGON launcher if you use it.
2. Open Mod Config Menu, page **High FPS**. The status line at the bottom says whether the mod is running.
3. Set **FPS limit** to your monitor's refresh rate. With a variable refresh rate monitor, also turn on **G-Sync / FreeSync / VRR**.

Menus and pauses run at 60, as in the original game.

## Common problems

| What you see | What to do |
|---|---|
| "High FPS DLL not installed" | Check that `winmm.dll` is in the right folder and that your antivirus has not removed it |
| "High FPS needs an update for this game" | Install the latest release. If there is none for your game version, open an issue |
| The game stays at 60 | Check the refresh rate in Windows and turn vsync off for the game in your GPU driver |
| A mod's HUD flickers or the game crashes while mods draw | Set **Mod graphics** to *compatible* and restart the game |
| The download is blocked or the file disappears | Your antivirus stepped in. It is a [false positive](docs/GUIDE.md#antivirus-warnings) |

More answers are in the [full guide](docs/GUIDE.md#troubleshooting). Still stuck? [Open an issue](https://github.com/Rayekkk/isaac-highfps/issues) and attach `%TEMP%\isaac-highfps.log`.

## AI disclosure

Most of my changes were written by AI. What I tested, and what I haven't, is listed under [Requirements](#requirements), and every release is in the [changelog](CHANGELOG.md). I'm an IT engineer, I know what this code does, and I run it on my own hardware. Bugs are on me, not the AI.

## About this project

Released under the [MIT](LICENSE) license. Thanks to hunchcldev for the original mod and to the other [people and projects](docs/GUIDE.md#credits) it builds on. Not affiliated with Nicalis or Edmund McMillen.

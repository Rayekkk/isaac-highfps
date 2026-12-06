# High FPS for The Binding of Isaac: Repentance+

Runs the game at your monitor's refresh rate - 120, 144, 240 Hz or more - with real in-between
frames, so movement is smooth. Game speed, timing and seeds stay exactly as they are. All
settings are in the game, in Mod Config Menu.

**[Download the latest release](https://github.com/Rayekkk/isaac-highfps/releases/latest)**

This is a fork of [hunchcldev/isaac-highfps](https://github.com/hunchcldev/isaac-highfps). The
high-FPS engine (the uncapped loop, the interpolation, the Lua gate and overlay) is
hunchcldev's work, with the room-transition smoothing contributed by SachaMarino. This fork
adds:

- **Settings in the game.** Mod Config Menu page instead of an ini file: frame limit,
  G-Sync / FreeSync / VRR, FPS counter, mod graphics mode. Stored once for every save slot.
- **Shorter hitches when you enter a room.** A file cache that never loses entries, and no
  burst of catch-up updates after a load.
- **Menus that scroll one entry per key press** at any frame rate (Mod Config Menu and every
  Dead Sea Scrolls menu, such as Reworked Foes).
- **Fixes:** see-through text in mod menus, a rare startup crash, VRAM lost while resizing the
  window, a Lua panic with mods that make globals strict. Details in the
  [changelog](CHANGELOG.md).

Found a problem? [Open an issue](https://github.com/Rayekkk/isaac-highfps/issues) and attach
the log file (see [Problems](#problems)).

## What you need

- The game on Steam, up to date (v1.9.7.20). v1.9.7.19, v1.9.7.17 and the REPENTOGON copy
  (v1.9.7.12) work too. On an unknown future version the DLL finds what it needs by itself as
  long as the game's code only moved; if it changed, the DLL does nothing and says so.
- Windows, or Steam Deck / Linux (see [below](#steam-deck-and-linux)).
- A display that runs above 60 Hz.
- For the settings page: [Mod Config Menu - Impure](https://steamcommunity.com/sharedfiles/filedetails/?id=3701683951).

## Install

1. Download the zip from the
   [Releases page](https://github.com/Rayekkk/isaac-highfps/releases/latest) and unzip it.
   You need only `winmm.dll`. If your browser or antivirus blocks the download, see
   [Antivirus warnings](#antivirus-warnings).

2. Open the game's folder: in Steam, right-click *The Binding of Isaac: Rebirth*, then
   **Manage -> Browse local files**. (The picture shows a German Steam.)

   ![Steam: right-click the game, Manage, Browse local files](docs/img/steam-browse-local-files.png)

3. Copy `winmm.dll` into that folder, next to `isaac-ng.exe` - not into `mods`, not into a
   subfolder.

   ![The game folder with winmm.dll next to isaac-ng](docs/img/game-folder.png)

4. Subscribe to the
   [High FPS - Settings](https://steamcommunity.com/sharedfiles/filedetails/?id=3851316734)
   Workshop item. It is the settings page; the DLL also runs without it, with no limit.

5. Start the game from Steam as usual.

To uninstall, delete `winmm.dll`.

## Settings

Mod Config Menu, page **High FPS**:

| Setting | What it does |
|---|---|
| FPS limit | No limit, 60, 90, 120, 144, 240 or 280 |
| G-Sync / FreeSync / VRR | Enable it if your monitor uses variable refresh rate. The game then stays a few frames under the limit, inside the monitor's range. Use a limit at your refresh rate, e.g. 144 on a 144 Hz monitor. No cap goes below 60, so with the 60 limit or no limit VRR changes nothing |
| FPS counter | Shows the frame rate at the top of the screen |
| Mod graphics | *Smooth* (default) or *compatible*. Use compatible only if another mod's HUD flickers or the game crashes while mods draw. Applies after a restart |
| Update notices | On by default. The Workshop item updates itself, the DLL does not: when a newer DLL is out, a short note says so at the first run after starting the game. Off hides that note; this page always shows it. With a DLL older than 1.1.0, off lasts until the game closes |

Changes apply at once and are the same in every save slot. The DLL stores them in
`isaac-highfps.ini` next to itself; there is no need to edit that file.

Menus and pauses run at 60, as in the original game. While Mod Config Menu or a Dead Sea
Scrolls menu is open, the game runs at 60 too, so the menu does not scroll too fast.

The status line at the bottom of the page says whether the DLL is running. With an older DLL
every option the page knows works if that DLL supports it and says *unavailable* otherwise.

## Problems

| What you see | What it means | What to do |
|---|---|---|
| "High FPS DLL not installed" on the settings page | No DLL was found | Check that `winmm.dll` is next to `isaac-ng.exe` and that your antivirus has not removed it |
| "High FPS DLL is too old for this menu" | A DLL from before 1.0.0, or the original DLL. 1.0.0 shows "DLL update available" instead | Install the latest release from this page |
| "DLL update available" | The Workshop item knows a newer DLL than the one installed | Install the latest release from this page; the note at the run start can be turned off on the settings page |
| "High FPS needs an update for this game" | This release does not work with your game version; the game runs at 60 as usual | Install the latest release, or open an issue |
| Nothing changes and there is no log file | Windows did not load the DLL | Check the folder, then try [the second file name](#if-windows-does-not-load-the-dll) |
| There is a log file but the game stays at 60 | The display runs at 60 Hz, or vsync is on | Check the refresh rate in Windows display settings; turn vsync off for the game in your GPU driver |
| A mod's HUD flickers or the game crashes while mods draw | That mod does not get along with smooth mod graphics | Settings page: *Mod graphics: compatible*, restart |
| Health bars, damage numbers or name tags from another mod trail behind moving enemies | That mod draws them from its main render pass, which runs 60 times a second | Settings page: *Mod graphics: compatible*, restart |
| The download is blocked or the file disappears | Your browser or antivirus stepped in | See [Antivirus warnings](#antivirus-warnings) |

The log file is `%TEMP%\isaac-highfps.log`, or next to `winmm.dll` if that fails. Press
`Win + R`, paste that and press Enter. On Steam Deck and Linux (Proton), `%TEMP%` is
`steamapps/compatdata/250900/pfx/drive_c/users/steamuser/AppData/Local/Temp/`. Attach the log
when you report a problem.

### If Windows does not load the DLL

On a few systems `winmm.dll` is not picked up. The zip has the same DLL under a second name,
`alternative-name\dbghelp.dll`:

1. Delete `winmm.dll` from the game folder.
2. The game folder already has a `dbghelp.dll` of its own. Rename it to `dbghelp.dll.bak`.
3. Copy `dbghelp.dll` from `alternative-name\` into the game folder.

To undo this, delete the copied file and rename the original back. Use one of the two names,
never both.

Steam's *Verify integrity of game files*, and some game updates, put the original
`dbghelp.dll` back. Repeat these steps after one.

## Steam Deck and Linux

It works under Proton with one extra step. Wine prefers its own `winmm` over the one in the
game folder, so add this launch option (right-click the game, **Properties**, *Launch Options*):

```
WINEDLLOVERRIDES="winmm=n,b" %command%
```

The Deck's LCD runs at 60 Hz, so there is nothing to gain there. It helps on the OLED model at
90 Hz and on an external screen. If the game crashes, set *Mod graphics: compatible*.

## REPENTOGON

The REPENTOGON launcher runs its own copy of the game from the `Repentogon` subfolder. For it,
the DLL goes next to that `isaac-ng.exe`:

```
The Binding of Isaac Rebirth\Repentogon\winmm.dll
```

You can have the DLL in both folders at once. Use `winmm.dll` there, not the `dbghelp.dll`
alternative. Each copy keeps its own `isaac-highfps.ini` in its own folder, so the settings
are separate. Smooth mod graphics are not available on that copy, so other mods' drawing code
runs at the display rate there.

## Antivirus warnings

Some browsers block the download, and Microsoft Defender has flagged the zip as
`Trojan:Script/Wacatac.H!ml`. That is a false positive, for three reasons:

- The DLL is named like a Windows system file. That is how the game loads it without an
  installer, and malware uses the same method.
- It changes the game's code in memory. Removing the 60 FPS lock is not possible otherwise.
- It is not signed and few people have it. A name ending in `!ml` means a statistical model
  found the file unusual, not that it matched known malware.

The DLL reads and writes its settings file, writes its log and changes the game while it runs.
It does not go online and does not touch other programs. The full source is here and
`build.bat` builds the DLL from it.

If Defender removed the file: *Windows Security -> Virus & threat protection -> Protection
history*, select the entry, *Restore*. To keep it from happening again, add an exclusion for
the file `winmm.dll` in your game folder (the file, not the folder).

## Mods

Other mods keep working. They expect their main render pass to run 60 times a second, so the
DLL keeps running it 60 times a second and shows what they drew on every frame in between.
Drawing attached to enemies, familiars, pickups and the player runs on every frame; its author
can use `HIGH_FPS_INTERMEDIATE` to tell the frames in between apart (see
[docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md#for-mod-authors)).

Mod authors: the globals the DLL publishes, and how to ask it for a frame cap, are in
[docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md#for-mod-authors).

## How it works

Three changes are made to the running game in memory; no file of the game is modified.

1. The 60 FPS limiter is switched off.
2. The game's logic gets its own clock, so it keeps its original speed.
3. For the frames in between, every moving thing is drawn where it would be at that moment.

Before anything is changed, every place the DLL is about to touch is compared with what it
expects to find. If one of them does not match, that change is not made. Without the limiter
change the game runs at 60 as usual.
Details are in [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md).

## Building

You need MSVC (x86) and Python 3.

```
build.bat      -> build\winmm.dll and build\dbghelp.dll
package.bat    -> release\isaac-highfps-<version>.zip
```

The Workshop item is in `workshop/`. Its tests run with `python workshop/tests/test_main.py
<folder with lupa>`. To upload it, copy `main.lua` and `metadata.xml` into the game's
`mods\highfps_mcm_limit` folder and use the game's ModUploader.

## Credits and licence

MIT, see `LICENSE`.

- [hunchcldev](https://github.com/hunchcldev/isaac-highfps) - the original High FPS mod.
- [SachaMarino](https://github.com/MarinoSacha) - smooth room transitions and main menu.
- The REPENTOGON team, whose published function signatures helped to put names to functions
  in the game. No REPENTOGON code is used.

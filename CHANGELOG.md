# Changelog

## v1.2.1

**The Steam build v1.9.7.22 (J527) is supported.** With 1.2.0 the game ran at 60 on it: two
offsets the DLL reads had moved, the signature lookup missed two required values, and the DLL
left the game alone. This release takes in upstream v0.15.1, which has the addresses for the
new build. The older Steam builds and the REPENTOGON copy (v1.9.7.12) use the same addresses
as before.

**Changed**
- The signature lookup for unknown builds copes better with small changes in a game update.
  Data addresses and struct offsets are read at three places instead of two; two have to match
  and all that match have to agree. Short jump distances are left open. A pattern with no match
  is still retried for about 5 seconds.
- `HIGH_FPS_VERSION` is now `0.15.1`. The Workshop item treats 1.2.1 as the newest DLL, so
  players with an older one see the update notice.

## v1.2.0

**Project Babylon (preview).** The DLL now works with Project Babylon, the rewrite of REPENTOGON
(2.x) that replaces the game's Lua with LuaJIT. It was tried with a development build of
8 December 2026 (commit f095e3b): the settings page, the frame limits and the input gate work,
with no crash or warning in the log. Babylon is not officially released, so it may stop working
at any time, and this DLL will be updated again when it is. REPENTOGON 1.1.x (stable) is
checked with 1.1.3a and works as before: the launcher's copy of the game is the 1.9.7.12 build
this DLL already knew. The README has separate install steps for the vanilla game and for
REPENTOGON, which keeps its own copy of the game in the `Repentogon` folder. The Workshop item
now treats 1.2.0 as the newest DLL, so players with an older one see the update notice.

**Fixed**
- The game crashed while Mod Config Menu loaded on Babylon. Its LuaJIT numbers the globals table
  differently from the game's own Lua (pseudo-index -1002001), so the DLL wrote its status
  globals through a wrong pointer. The DLL now tells the two runtimes apart and uses the right
  one for each.

**Added**
- The log line `[lua] runtime ABI:` says whether the DLL found Lua 5.3/5.4 or LuaJIT. On the
  LuaJIT path an access violation now writes the faulting module and the call chain to the log
  as `[crash]` lines.

## v1.1.0

**Update notice.** The Workshop item updates itself and the DLL does not. The DLL now publishes
its release as `HIGH_FPS_BUILD`, and the settings page says when a newer DLL is out, with the
address to get it. A short note says so at the first run after starting the game too; the new
*Update notices* setting turns that note off. The page no longer switches itself off for an
older DLL: each option works if the DLL stores it and says "unavailable" otherwise. With a DLL
older than 1.1.0, *off* lasts until the game closes, since that DLL cannot store it. The
Workshop item is public now.

**Fixed**
- Entities a mod moves from a render callback stayed where they spawned. Detailed Lemegeton
  Sprites showed Tainted Bethany's item icons by the door she came in through instead of on the
  wisps. A move made during a render is now kept as the original game keeps one: from the frame
  drawn right after the logic tick, for entities that do not move on their own.
- A frame cap under 60 slowed the game itself down: the game runs at most one update per frame.
  The 60 FPS limit with VRR on capped at 57, and so did the 60 held while a mod menu was open,
  which ran the game at 95% speed. No cap goes below 60 now.
- The file cache covered every path with "mods" or "resources" in it, including the
  `disable.it` the Mods menu writes while the game runs, so a mod switched off there could keep
  loading. It now covers only a whole folder named `resources` or `resources-<x>` below the game
  folder, and it finds names beyond ASCII that differ only in case, as Windows and Wine do.
- Settings were not saved when the game folder's name had characters outside the system code
  page. The ini is now read and written with the Unicode functions.
- The settings page wiped a value another mod had put in `HIGH_FPS_MAXFPS`. It now puts it back
  when the mod menu closes.
- "Restart the game to apply" stayed on the REPENTOGON copy and after an overlay fault.
- A second game process (one still closing, or the REPENTOGON copy) stopped High FPS from
  starting, with no log.
- On an unknown game version the signature scan could run while the Steam stub was still
  decrypting the code, and the limiter patch assumed a fixed jump distance. The scan now retries
  for a few seconds and the patch reads the distance.
- An entity could lose its motion history now and then and snap for one tick.
- After an interpolation fault the game no longer dropped to 60 in menus and loads.
- `[hitch]` lines flooded the log at a 30-45 FPS limit (Steam Deck); they are limited now.
- Lua globals could not be read or written if the game's Lua lacked the raw table functions;
  the fallback called itself until the stack ran out.
- `HIGH_FPS_MAXFPS` set to infinity now caps at 1000 and NaN is ignored.
- A Brimstone or Technology beam, a held Mom's Knife and the Forgotten's club trailed a tick
  behind the running player. They now move with him.
- In big rooms the background bounced where the camera eased in or out behind the player or
  stopped at the room's edge. That drift now arrives smoothly across the frame.
- In co-op, and with Jacob and Esau when one was blocked, the background juddered: the scroll
  followed one player while the camera follows both. With more than one player the scroll now
  follows the camera itself.
- On a build where the pixel-snap scale cannot be read, the log now says so once.

## v1.0.0

The first release with this fork's own version number. It is based on upstream v0.15.0 and
publishes that as `HIGH_FPS_VERSION`, so the original Workshop companion keeps recognising it.

**Settings are in the game.** The Workshop item "High FPS - Settings" is the settings page in
Mod Config Menu: FPS limit, G-Sync / FreeSync / VRR, FPS counter and mod graphics (smooth or
compatible). The DLL stores them in `isaac-highfps.ini` itself, the same for every save slot,
and they apply from the start of the game. The ini no longer ships and nobody has to edit it;
the other keys it accepts are developer switches (see docs/HOW-IT-WORKS.md). The FPS counter is
drawn by the settings page now, not by the DLL. VRR moved into the DLL: with it on, every cap,
including a mod's `HIGH_FPS_MAXFPS`, sits 3 frames under the limit. API version 4 adds
`HIGH_FPS_SETTINGS` and `HIGH_FPS_SET`.

**Shorter hitches when entering a room.** The file cache used fixed tables that silently dropped
entries once full; with a large mod list, folders that did not fit were checked, or listed, again
on every lookup beneath them, which made a room load slower than without the cache. The cache is
now unbounded, thread-safe, lists each folder once per session with a single query, and also
answers `_access`, whose own cache never hit. After a stall shorter than 0.25 s the logic clock
used to replay up to 15 missed updates back to back, which made the hitch look longer; it no
longer does.

**Fixed**
- Text drawn by mods (Mod Config Menu and similar menus) was see-through with the overlay on.
- Mod Config Menu and Dead Sea Scrolls menus (Reworked Foes and others) scrolled several entries
  per key press at high frame rates: the settings page holds the game at 60 while one is open.
- A thread stopped inside an instruction the DLL was about to rewrite could crash on startup.
- Dragging the window border allocated a new overlay surface for every size it passed through.
- A mod that makes `_G` strict could make the DLL's global lookups raise outside a pcall.
- The profiler mixed samples from earlier updates into a hitch's dump and logged the wrong
  update time.

**Cleaned up:** one import-table walker instead of four, a single clamp helper, the per-second
probe logging, an unused parameter. The download contains the DLL, the alternative-name DLL, the
README and the licence.

## v0.15.0-mcm.3 (fork)

**Text drawn by mods is no longer see-through with `LuaOverlay = 1`.** Clearing the mod layer
reset the game's blend state, and it was put back only after the mods had drawn. Text sets no
blend of its own, so in Mod Config Menu and similar menus each glyph replaced the menu
background instead of blending onto it, and the text looked transparent and washed out. The
state is now put back right after the clear.

## v0.15.0-mcm.2 (fork)

**`HIGH_FPS_MAXFPS` is read about 60 times a second instead of twice.** The Mod Config Menu
page drops the cap to 60 while that menu is open, because the menu counts held keys in
rendered frames and scrolls several entries per tap at a high frame rate. Half a second of
delay let the first taps through at the full rate.

## v0.15.0-mcm.1 (fork)

**The frame cap can be changed while the game runs, from Lua.** A mod may set the global
`HIGH_FPS_MAXFPS`: 0 or less means no cap, anything else is clamped to 30-1000. The DLL reads
it (twice a second in this release) and it overrides `MaxFps` from the ini; while it is nil the ini value
applies. The cap in force is published back as `HIGH_FPS_MAXFPS_APPLIED`, which also tells a
mod that the DLL understands the request. The 60 FPS drop in menus and pauses is unchanged.

The companion page for Mod Config Menu is the Workshop item "High FPS - FPS Limit in Mod
Config Menu". `HIGH_FPS_VERSION` stays `0.15.0`, so the original Workshop companion keeps
reporting this build as up to date.

## v0.15.0

**The Steam build v1.9.7.20 (J514) is supported.** It is v1.9.7.19 with everything moved. No
function the mod touches changed.

**A game update no longer needs a new release as long as the code only moves.** On a build it
does not know, the DLL now looks its addresses up by signature: byte patterns taken from the
game's code, each of which has to match exactly once. Data addresses and struct offsets are
read at two independent places that have to agree. The patterns contain the struct offsets the
mod relies on as fixed bytes, so a changed layout makes them miss instead of resolving to
something wrong.

If the core cannot be resolved, nothing is patched and the companion reports "needs an update",
as before. If only the overlay's functions are missing, high FPS runs without the overlay.
Builds the DLL knows keep their verified address sets. `UseSignatures = 1` forces the lookup
on a known build and logs how it compares with the built-in set.

## v0.14.0

**You can see that it is running.** Nothing on screen used to say so: the companion kept
quiet when all was well, and a frame counter written in Lua cannot work because the callback
it would count is the one held at 60. `ShowFps = 1` in the ini now makes the DLL draw the
rate it measures at the top centre of the screen, through the game's own Lua API and the same
overlay every mod HUD goes through. The companion says "High FPS active - 180 fps" for a few
seconds at the start of a run.

**`HIGH_FPS_RATE` and `HIGH_FPS_NATIVE` hold the numbers they were meant to.** Lua's integer
type is 64 bits wide on 32-bit builds too, and the DLL passed a 32-bit value to
`lua_pushinteger`. The lower half of what Lua stored was right, the upper half was whatever
lay next on the stack: a rate of 180 read as `-9223230732430737228`. Nobody saw it because
nothing displayed the rate by default, and a garbage number is still "present" for a mod
that only tests whether `HIGH_FPS_NATIVE` exists. Mods comparing either value were wrong.

**The companion can tell "not installed" from "needs an update".** The DLL now announces
itself with a status (`HIGH_FPS_STATUS`: `starting`, `active`, `unsupported`), and it does so
on a game build it does not know as well — by hooking the two Lua imports and nothing else,
a few seconds into the process. `HIGH_FPS_NATIVE` is still only set while frames are being
added. Until now a DLL that did not know the game version and a missing DLL looked the same
to the companion.

**Three ways the announcement could go missing are closed.** With `LuaVanillaCadence = 0`
the Lua hooks were not installed at all, so the companion reported "not installed" on exactly
the setting the README recommends for troubleshooting; they are now installed regardless and
merely pass everything through. A VM rebuilt at the address of the one it replaces would be
taken for already announced; the announcement is now looked up in the VM twice a second and
published again if it is gone. And every announcement is written to the log, so whether that
ever happens can be read there.

**The input edge gate actually reports itself installed on the vanilla game.** The game's
`Input` table refuses keys it does not know (`no writable variable`), so the chunk replaced
both functions and then threw on its own marker: the wrappers were in, the log said "not
installed". All writes go through `rawset` now and the marker is set first.

**The Steam build v1.9.7.19 (J511) is supported.** It is v1.9.7.17 with everything moved:
the update wrapper, the limiter and the parity gate have the same instructions, so they take
the same patches at new addresses, and the Manager's frame counter and the Game's tick sit
0x2D0 and 0x10 further into their objects. Entity, Room and RoomTransition offsets did not
change. The overlay's render-target functions kept their calling conventions but three of
them open with different instructions, so their guards are now per build; and a render
target is cleared to the colour it was created with instead of a fixed transparent black,
which for our transparent layer is the same thing. v1.9.7.17 keeps working from the same DLL.

**The REPENTOGON build of the game is supported.** The launcher does not run the Steam
executable; it keeps a patched copy (v1.9.7.12.J273) in `Repentogon\` and starts that. It is
a different compilation — every image address moved and the frame limiter and update
wrapper have a different shape — so the DLL now reads the PE timestamp of whichever
executable loaded it and selects the address set to match. Struct offsets are the same on
both. The Lua overlay is not ported to that build, so mod callbacks run at the display rate
there (the gate only holds Lua back while the overlay is live).

**Why v0.13.0 could not go in that folder, and why that looked like a launcher bug.** Put
next to the Repentogon copy, v0.13.0 made the launcher print `Error encountered while
injecting Repentogon` and then `Unable to kill Isaac process: 5`. Neither line is about
the launcher. The launcher starts the game suspended and injects from a remote thread;
loading the executable's static imports — us — happens on that thread, and our startup
thread then went looking for the manager pointer at its 1.9.7.17 address, 0x8CC80 bytes
above where the 1.9.7.12 image keeps it. On that image the address lands inside `.bind`,
the Steam stub, and holds `0x174E5452`; that passed the `>= 0x10000` sanity check, and
the very next line dereferenced it at `0x1753000E` for the frameCount log. An unhandled
fault on any thread ends the process, and the process died while the launcher's thread
was still inside it. The launcher saw its remote
thread end with an exception code and tried to kill a process that was already gone;
error 5 is what `TerminateProcess` returns for exactly that. The byte checks that are
meant to refuse an unknown build never ran, because the thread that would have run them
was the one that faulted.

**Room transitions and the main menu run at the display rate too.** Both were held at 60
on purpose: the loop rests when the gameplay clock stands still, and it stands still during
both. Resting there was the right call as long as the extra frames would have been
duplicates — the slide between rooms is a counter `Game::Update` steps 30 times a second
(`RoomTransition::_progress`, eased in its Render as 3t² − 2t³), and the menu camera
(`MenuManager::_ViewPosition`) is eased once per 60 Hz frame. Now both are previewed on
every rendered frame the way the room scroll is — sampled at real frames, interpolated
between the last two samples before each render, restored before the engine runs — and the
loop keeps its full rate while either is moving. Interpolation rather than extrapolation
because an overshoot on the slide's last step would show and one frame of lag does not; a
cut (page switch, the transition's progress reset) is detected and left as a cut.
`SceneMotion = 0` turns it off. Not covered, because they are keyframed animations rather
than motions: the pause menu, HUD slides, the nightmare and boss-intro sequences.

**The light rays glimmer at their old pace again (#9).** Cathedral's light shafts, and the
rays some Basement rooms roll, pulsed 2.75x too fast at 165 Hz. Not everything the engine
animates lives in the update: `FXLayers::Render` steps every ray's phase by its speed on
each call, and `Room::Render` calls it once per rendered frame — a 60 Hz animation only
because vanilla rendered 60 times a second. The brightness is `(sin(phase) + 1) / 2`. The
three-instruction advance is now lifted into a stub that runs it on real frames and skips
it on intermediate ones, on both builds (`RayCadence = 0` restores the old behaviour).
Anything else the engine animates from a render function would get the same treatment;
this is the one the report named, and the one the stage overlay code contains.

**A key press is reported once, not once per rendered frame (#10).** Mod Config Menu's
cursor skipped several entries per press on the Repentogon build. MCM navigates from
`MC_POST_RENDER` with `Input.IsActionTriggered`, and "triggered" is an edge of the 60 Hz
input poll: it stays true until the next poll. Vanilla renders exactly once per poll, so a
render callback sees each press once; we render two or three times per poll, so without
the cadence gate it saw each press two or three times. On 1.9.7.17 the gate hid this for
the mod render pass; on 1.9.7.12 the gate is idle (no overlay), and the per-entity render
callbacks never had the protection on either build. `Input.IsActionTriggered` and
`Input.IsButtonTriggered` are now wrapped inside the VM to answer `false` on a frame the
engine never polled for, which is the vanilla semantic restored rather than a heuristic.
Held state is untouched. `HIGH_FPS_INTERMEDIATE` is published alongside, so a mod that
counts render frames can do the same for itself. `InputEdgeGate = 0` turns it off. What
this does not fix: MCM's hold-to-repeat counts render frames, so on 1.9.7.12 holding a key
still scrolls faster than at 60 until the overlay is ported to that build.

**Unknown builds are now a no-op, as the README always claimed.** Every build-specific
address is checked to be mapped before its first read, not just compared before its first
write: the manager slot, the manager pointer it yields, every patch site and both wrapper
hook shapes. The sub-pixel scan takes its `.text` bounds from the section table instead of
a 1.9.7.17 constant, so it cannot run on into `.rdata` on a build whose code ends earlier.

## v0.12.0 / v0.13.0

**The big-room shiver is fixed.** Walking through a room large enough to scroll made Isaac
himself tremble while everything around him moved smoothly — only him, only while moving,
only while the camera scrolled. Two separate causes, and both had to fall.

The first: the mod was smoothing the wrong field. What we previewed each frame was the
camera's position — but that value is only the camera's internal focus. Once per 60 Hz
frame the engine maps it through the world-to-screen transform, clamps it to the room, and
stores the result in the room's scroll offset, and it is THAT field every sprite draw
actually adds. Our per-frame camera writes never reached the screen: the scroll offset
froze for three rendered frames while the player's position advanced on every one, so he
crept forward and snapped back sixty times a second. The preview now samples, advances and
rolls back the scroll offset itself — the value the renderer consumes — so the scroll
finally moves at the full frame rate. (Proving this took measuring the field's update
cadence in the running game: 60 Hz, no matter what we wrote into the camera. A lesson worth
the price: never assume the field you write is the field the renderer reads.)

The second: the renderer quantises every sprite's position term to the render-target pixel
grid BEFORE adding the scroll offset. Advancing the offset by the player's raw sub-frame
movement would therefore hold his true position while his drawn position kept stepping
whole pixels each time his world position crossed a grid line — a one-pixel sawtooth
against a smooth background, visible precisely because a screen-locked sprite has no
motion of its own to hide it. The offset therefore carries the SNAPPED player term,
anchored so that staircase and ramp step in the same instant: the drawn player holds one
render-target pixel exactly, and the background scrolls in whole pixels at the full frame
rate — the finest motion a pixel-snapped world can show.

**A per-frame diagnostic dump.** `Diag = 1` in the ini logs, for every rendered frame, the
exact player/scroll state the renderer is about to read. It exists because probing the
game from outside answers a different question: an external reader races the mod's own
write sequence and mostly catches the sub-millisecond windows between two writes. Off by
default; costs log I/O when on.

**The companion can now tell you the DLL is outdated.** The two halves of this mod age
differently: the Workshop part updates itself, the native part is installed by hand and
then silently falls behind. The DLL now publishes its release version into the Lua state
(`HIGH_FPS_VERSION`), and the companion — which is re-uploaded with every native release
and therefore knows the newest one — shows a short on-screen notice at run start when the
installed DLL is older. Builds before 0.13.0 never published a version, so its absence
identifies them exactly and the notice covers them too.

The version string itself now lives in one place, `src/version.h`: the DLL publishes it,
package.bat names the zip after it, and package.bat reminds us to bump the companion —
because a version scheme where the two halves can drift apart quietly is how the previous
"detected by counting callbacks" scheme died.

**The companion no longer cries wolf.** "High FPS is not installed" could appear although
the DLL was running: the native part announces itself on its first Lua dispatch, which on
a slow disk lands seconds after mods have loaded, and the companion believed whatever it
saw first. It now waits a few seconds before showing the launch hint, re-checks at the
moment the run-start notice would fire instead of trusting a snapshot, and cancels any
queued notice the instant the native part appears.

## v0.11.0

**A second name to load under.** No log file and no change in frame rate means the loader never
picked the DLL up, and there is nothing the DLL can report about a situation where its own code
never runs. The download now carries the same build twice, the second copy named `dbghelp.dll`
in `alternative-name/`. The executable imports that as well, so it loads at the same point in
startup. Use one or the other, never both; there is a single-instance lock so a double install
does nothing rather than something strange.

`dbghelp` was picked over the other candidates on purpose. Of everything `isaac-ng.exe` imports,
most are on Windows' KnownDLLs list and cannot be shadowed from the game folder at all. Of the
rest, `dbghelp` pulls only five functions, is not tangled up with the graphics stack the way
`opengl32` is, and is not the sort of file antivirus software takes an interest in.

**Log paths handle any locale.** They were ANSI, which fails silently when a profile or install
path holds characters the system codepage cannot carry. A failed open left logging switched off
entirely, including the fatal lines that would have said why nothing was patched, so the symptom
was "no log at all" — the same thing a DLL that never loaded looks like. Wide paths throughout
now, with a fallback next to the DLL if `%TEMP%` cannot be written.

## v0.10.0

**Mods keep working at high frame rates.** Uncapping the render loop meant the engine asked every
installed mod to draw at the display rate instead of 60 times a second. That tripled the Lua cost
of every mod present, and it broke mods that keep counters or timers in a render callback, which
was for a long time the only per-frame hook the API offered.

The mod render pass is now held at its original cadence. Engine calls into Lua go through
`lua_pcallk` and `lua_callk`, both swapped in the import table; on a frame the engine would never
have drawn, the call is emulated rather than forwarded. The callee and its arguments come off the
Lua stack, the requested number of nils go on, and `LUA_OK` comes back, which is exactly what
every call site already sees when no mod has registered anything.

That alone would leave mod graphics on one frame in three, which reads as flicker. So what mods
draw goes onto a render target of its own, composited onto every frame from inside
`LuaEngine::PostRender`. The engine's own surfaces and blit are reused, so nothing here is drawn
by us. Compositing at `SwapBuffers` was the first attempt and faulted immediately: by then the
frame's render batches are already torn down.

Per-entity render callbacks deliberately keep the full rate. They are cheap, and they draw
relative to entities whose positions are already being interpolated, so per frame is both correct
and better looking. Bracketing those too was the first attempt and cost most of the frame rate:
a batch is drawn into whatever target is bound when it is flushed, not when it was queued, so
redirecting them meant flushing the queue dozens of times a frame. That also reordered the
engine's own draws enough to make the game's UI flicker.

One consequence worth naming: a mod drawing in both the main pass and a per-entity callback used
to see them once each per frame and now sees the main pass less often. `LuaVanillaCadence = 0`
turns the whole mechanism off.

**Mods can detect the native component.** Two globals, `HIGH_FPS_NATIVE` and `HIGH_FPS_RATE`,
published into the Lua state from inside a dispatch. The Workshop companion used to count render
callbacks above 60, which the change above makes impossible.

**The refresh rate requirement is documented.** The frame limiter is removed but the OpenGL swap
interval is untouched, so vsync still pins the loop to the display. On a 60 Hz panel there is
nothing above 60 to show.

## v0.9.0

First release. Renderer runs at the display's refresh rate, logic stays at 30 Hz, and the frames
in between get interpolated entity positions rather than extrapolated guesses.

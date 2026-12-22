# Roadmap

What's next, roughly in order. It comes from two places: what the console numbers say (README,
"Numbers"), and what people playing the other ports of this game on phones and handhelds ask for
and complain about the most. One rule for everything here: the game has to behave exactly like the
original. Anything that changes the picture, or how random events roll, is a setting, and the
default stays faithful.

## Done on 15 Dec 2026, version 0.9.2

- The material diff (each game tick's draw step rewrites every drawn material's GPU commands)
  stores each 16- or 32-bit value at once instead of byte by byte, the same bytes
  (`dusklight/0081`): Ordon village centre 14.0 to 14.6 FPS standing and 16.0 to 17.2 walking,
  Kakariko 17.8 to 19.1 and 19.2 to 20.5 on the console.
- Who made the port, the project's address and how to report a bug, on the settings page and the
  start-up screens.

## Done on 26-28 Nov 2026, version 0.9.1

- Areas drawn plain grey after a while in one session, until the game was restarted (a player's
  report on 0.9.0). Found on the console: the game leaked kernel semaphores, hundreds at every area
  change, through the tables behind its mutexes, conditions and message queues (`dusk/OSMutex.cpp`,
  `dusk/stubs.cpp`), which kept an entry for every heap and file that ever existed. Around the 24th
  area change the process could make no more kernel objects, the shader compiler failed, and every
  later shader with it. Now an entry goes when the heap or file that held it goes (patch
  `dusklight/0079`), found in a sorted index, its objects kept for reuse; the log writes the tables'
  size at every area change. A shader the compiler really fails on is not compiled again in the
  session, and the compiler is no longer reloaded after such a failure. The compiler keeps 0.9.0's
  allocator.
- The GPU texture pool no longer fills up with textures nothing draws, and a texture that finds no
  room gets its picture as soon as there is room again (checked on the console with the pool cut to
  12 MiB: 41 area changes, no texture without room).
- The log writes the texture pool and who holds it at every area change
  (`tools/vita_memory_report.py`), and every step of the shader compiler's recovery.

## Written for 0.10, to be measured on the console

- **The busy places.** Eighteen exact savings for the main thread, the GX worker and the sound thread, each
  with its own switch, all off until a console session shows what each one is worth
  (`docs/PERFORMANCE.md`): the hidden game steps, the skeletons and the crowd of Castle Town, grass and
  flowers, the materials' matrices, the vertex decoder, the pipeline lookup, the sound mixer. A
  profile-guided build of the whole game (`tools/vita_pgo.sh`) is measured in the same session.
- **The stops in the fights of Hyrule Field** (0.2 to 0.7 seconds, console log of 15 Dec): a warning written
  to the memory card at every step. It is written once now; to be seen on the console.
- **The minimap in play, drawn once and kept.** Drawn on the CPU every frame, as the map screens
  are, it cost too much on the console (27 Nov): Hyrule Field went from 30 to 7 FPS and Ordon
  village from 30 to 15.5, so 0.9.1 and 0.9.2 ship without it. Written, not measured yet: the
  outline and the rooms are sent once and kept as an 8-bit picture until the room, the floor, a
  switch or the view changes; each frame only draws the doors, the icons and Link's cursor over it,
  and only the rows that changed, or whose colours did, are coloured again
  (`--vita-fast-map-cache`, patch `dusklight/0090`). It is a setting (Minimap), off by default. Next: its cost on the console, in
  Hyrule Field and the villages, standing and walking.
- **The third core.** The console refuses core 3 to applications (`0x80028025`, an illegal CPU affinity
  mask) unless the CapUnlocker kernel plugin is installed. For players with that plugin,
  `--vita-audio-core=3` puts the sound there. Not tried on a console that has it yet.

## Planned next

- **The extended memory mode.** `ATTRIBUTE2=12` in the `param.sfo` was granted on a PS Vita 1000:
  178 MiB of free main memory at start instead of 69 (+109 MiB), video memory unchanged, the game
  running normally. Nothing uses the extra memory yet; it goes in with something that needs it (a
  larger heap; the minimap's cache turned out to need well under 1 MiB), and the other applications close when the game starts.
- **vitaGL updated** (59 commits past the pinned one; the fallback renderer only).
- **The rest of the kernel-object leak.** Two more tables behind the game's threads
  (`GetQueueCvMap`, `GetThreadDataMap` in Dusklight's `OSThread.cpp`) still keep entries that are
  never released, except a joined thread's join queue. The log counts them at every area change,
  and they did not grow in the console runs so far (0 and 6 entries after 40 changes). Objects in memory from `fallback_alloc` (malloc when a game heap is
  full) are not covered either. The longer-term fix is the design without such tables: the
  GameCube's own mutex, condition and message algorithms under one lock, with sleeping and waking
  threads (as SwitchWaker's OS layer does), so no host object stands for a guest one.
- **The cost of each draw.** About 51 µs per draw on the GPU path, measured by the WakeOnVita work
  on a renderer copied from this one; it is measuring this port's start-up switches one by one and
  keeps a list of the generic changes that would come back here, each with its measured gain.
- **The shader compiler's own heap, a test option** (`--vita-shader-compiler-heap=MIB`): at 12 MiB
  it made every compile 3 to 6 times slower on the console (27-28 Nov), so it stays off. If it is
  ever used again: a module whose stop ran but whose unload failed is kept in use, repeated unload
  failures use up the heap reloads, and past both caps a stage that runs short is retried with
  back-off for the rest of the session.

## Done on 14 Nov 2026

- The map screens draw their map: dungeon map (rooms, doors) and field map (terrain, zoom), from
  the game's own map pass drawn on the CPU. The minimap in play is still off.
- A crash at area changes fixed: Link's own heaps are three times the original's size instead of
  twenty. Found by loading every room of the game in the emulator.

## Done on 13 Nov 2026

- Dusklight's comfort options on the settings page, each off by default: auto-save, instant text,
  quick transform, the HD version's faster climbing, Tears of Light and bigger wallets, an aiming
  reticle, HUD size and more; a Challenge section and a few cheats.
- Sections on the settings page, a restart entry, a first-launch screen that says where the
  settings are, and the disc image found on a second storage device.

## Done on 12-13 Nov 2026, speed

- Seven more exact speed-ups on by default after console sessions: rows of identical squares as
  one draw (the Palace of Twilight 7 to 13 FPS, Snowpeak Ruins room 9 9 to 19), simple shadows as
  one draw, the sound rendered in small steps (late sound buffers 29 % to 0.2 % in the Palace of
  Twilight), repeated register writes skipped, child particles ten per draw, the room background
  drawn once, and the pad values from SDL's events.
- Measurements for what comes next: which register writes a draw really needs, what ends a run of
  squares, the draw time of the game steps that aren't shown, the sound's time split into the
  game's driver and the mixer.

## Done on 11-12 Nov 2026

- The HUD's button icons sit as the Vita's buttons do, with a setting to put the GameCube's places
  back; readable symbols on any background; SELECT drawn as the button's shape.
- A free camera setting; an icon and LiveArea pictures.
- More exact speed-ups on by default: the patient and wide geometry caches, block decode and a
  cheaper pad read. Castle Town went from about 20 to 25.5-27 FPS.
- A crash fixed when entering some areas of Hyrule Field, found by a tour of 60 places in the
  emulator, which now runs without a fault.
- Version 0.9.0, the first with a release page.

## Done on 6-10 Nov 2026

- The GX worker does less: it no longer checks again a pipeline that didn't change, it no longer
  gets the minimap the renderer can't draw yet, and uniforms go straight into GPU memory.
- Faster model maths: matrix products and weight envelopes through NEON, plus actor searches, hair
  and random numbers, all with the same results bit for bit.
- All of it on by default. On the console, Hyrule Field went from 18 to 28 FPS; Ordon village
  centre and Kakariko gained 1.5 to 2 FPS.
- A Speed-ups setting: Original keeps the game as it was made, Performance skips work you can't
  see. Off by default.

## Done on 5 Nov 2026

- An in-game settings page, opened from the rear touch pad: presets (quality, balanced, battery),
  render size, an FPS counter, button prompts, the confirm button, the language, gyro and camera.
- Your disc image as ISO, CISO or GCZ, read in place; the region read from the disc itself.
- The Vita's language and Enter button picked up automatically; Cross/Circle swap with the prompts
  following.
- Dusklight updated, and an upstream Aurora fix for texture filtering.

## Done on 28 Oct 2026

- The game ticks at a fixed 30 Hz, so it keeps its real speed down to 15 FPS.
- Full-width 16:9, drawn at 75 % and scaled up.
- Start-up screens: progress while shaders get ready, and plain error screens for a missing or
  wrong disc image or a missing shader compiler.
- Saves: rolling backups, a repair check at boot, and importing `.gci` files.
- PlayStation button prompts, front-touch menus, gyro aim.
- Exact fast paths for the heaviest actor work, and a texture pool leak fixed.

## Next up

| # | Goal | Where it's at | Next step |
| --- | --- | --- | --- |
| 1 | A steady 30 FPS in towns and fields | Open Hyrule Field 29 FPS, Castle Town 25.5-27, Snowpeak Ruins 19, Kakariko 19-20, Ordon village 15-17 and about 10 in its widest view, the Palace of Twilight entrance and the field's enemy areas around 14. The main thread is the limit in all of them. The villages come first: 24 to 25 FPS in the worst view is the bar | Find out where the GX worker's backend step spends its time (a console run), then move GXM submission to the third core or keep each material's decoded state; time the part of each game tick that no timer covers yet |
| 2 | No shader stutter anywhere | Rare in the bench places once the warm-up file covers them. Without it, a first visit compiles for a long time: 290 shaders, 152 s in all, over 20 rooms on the console (28 Nov), most of it in the first picture of each place, which now says so | Shorter compiles (the compiler's memory pool) and fewer of them (materials that differ only by a scale share a shader), both in, off until they are measured on the console. Then an entry on the settings page that prepares every area once, on the console and from the player's own disc, by loading the rooms one after the other: a warm-up file can't be given away, since it's derived from the game's materials |
| 2b | Sound on time everywhere | Late buffers are gone except in the enemy areas of Hyrule Field (about a quarter late: the mixer needs 7 ms of a 10.7 ms buffer with 39 voices) | A lighter mixer with the same samples, and the game's thread first at the sound lock, are in, off until they are measured on the console (`--vita-fast-sound-mix`) |
| 3 | Long sessions without crashes | Scripted sessions of 20 to 40 minutes on the console (27 Nov) found and checked the shader compiler fix; the log writes the texture pool, the C heap and the compiler's recovery at every area change | A pass over the spots where other ports crash, then an hour of real play on the console with the memory receipts |
| 4 | Your disc, your language | ISO, CISO, GCZ; the region, language and Enter button from the disc and the Vita (done, checked in the emulator) | A USA and a Japanese disc on the console |
| 5 | Settings without editing files | The settings page, presets and Speed-ups are in | The HUD kept sharp while the 3D is scaled; shadow and bloom settings once those effects exist |
| 6 | Minimap, then shadows and bloom | The map screens are drawn (14 Nov, on the CPU); the minimap drawn the same way every frame costs too much (Hyrule Field 30 to 7 FPS, 27 Nov), so its static part is now drawn once and kept, a setting off by default, not measured yet; shadows and bloom need EFB copies, which aren't in, but for the still picture behind the menus (off until it is checked on the console) | The kept minimap measured on the console (0.10, above); then copies and off-screen targets on GXM for shadows and bloom, as settings |
| 7 | Sleep and resume | Not tested | A console checklist: sleep mid-game, in a cutscene and right after saving, and go back and forth to LiveArea; check picture, sound, gyro, touch, speed and the in-game clock |
| 8 | Measure where it actually hurts | Six bench places | Add a horse ride across the field, some grass, a dungeon; count hitches over 100 ms; run the bench before every release |
| 9 | Releases you can trust | First test release with a short install guide | A changelog and the bench table with every release, a short "how to send a crash log" |
| 10 | Battery mode | The Battery preset: 50 % render size and the console's own clocks | Lower clocks while the game is paused |
| 11 | Trophies | Not started. Dusklight already keeps a list of achievements | Real system trophies, one per achievement plus a platinum, for players who install the optional NoTrpDrm plugin; nothing unlocks while a cheat is on |
| 12 | Controls of your own | A fixed layout; the confirm button follows the console or your choice | Z on a tap of its HUD icon, then a few layouts to choose from, then free remapping. A third item slot isn't in Dusklight itself; it comes after remapping, if at all |
| 13 | Mods, texture packs, the randomizer | Not supported | Measure the memory a pack would need on the console first (the game already uses most of what an application gets); data-only packs such as translations before anything else |
| 14 | More disc formats | ISO, CISO and GCZ; RVZ and the others get a screen that says to convert them | Measure what reading RVZ in place would cost in memory and loading time, then decide |
| 15 | Skipping cutscenes | Not in Dusklight itself | See whether a skip can be offered without breaking the flags the story sets during a cutscene |

## Not planned

- 60 FPS, unlocked frame rates or interpolation: the game's logic runs at 30 ticks, and we're not at
  30 yet anyway.
- Dynamic resolution: at 75 % the GPU isn't the problem, the CPU is.
- A touch overlay for gameplay: the Vita has real buttons. Touch stays for menus.
- Draw-distance cuts that change what the game simulates by default. Opt-in settings may pause far,
  unseen ambient creatures (fish, pumpkins, chickens), never anything that quests, items or saves
  depend on.

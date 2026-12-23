# Changelog

Dates are the days the work was checked on a PS Vita 1000. Frame rates are console measurements;
[docs/benchmarks.csv](docs/benchmarks.csv) has the runs.

## 0.9.5 (December 2026)

The biggest speed-up so far: the eleven heavy places I measured run at 29 to 30 FPS, with the same picture and
the same game state. No game data is included.

Speed
- FPS on a PS Vita 1000 (23 Dec), Link standing / walking. "Before" is the same build with what is new
  turned off and the minimap hidden, 0.9.5 is as it ships, minimap shown:

  | Place | Before | 0.9.5 |
  | --- | ---: | ---: |
  | Ordon village, walking | 18.7 | 30.0 |
  | Kakariko | 23.7 / 27.8 | 30.0 / 30.0 |
  | Castle Town | 26.1 / 26.8 | 30.0 / 30.0 |
  | Faron Woods, with enemies | 12.5 / 15.4 | 30.0 / 30.0 |
  | Hyrule Field, with enemies | 22.1 / 24.9 | 29.7 / 29.9 |
  | Hyrule Field, full of grass | 13.2 / 26.7 | 30.0 / 29.8 |
  | Palace of Twilight, entrance | 12.5 / 12.5 | 28.9 / 29.0 |
  | Temple of Time, room 5 | 8.6 / 13.8 | 30.0 / 30.0 |
  | Lakebed Temple, room 8 | 11.9 / 12.9 | 29.3 / 29.5 |
  | Arbiter's Grounds, room 6 | 19.5 / 25.8 | 29.7 / 29.8 |
  | Snowpeak Ruins, room 9 | 23.9 / 22.7 | 30.0 / 30.0 |

- The Temple of Time, the Lakebed Temple, the Palace of Twilight, Faron Woods and the grass of Hyrule Field no
  longer run in slow motion.
- Nineteen exact savings on the game's thread, the renderer's worker and the sound mixer
  ([docs/PERFORMANCE.md](docs/PERFORMANCE.md) lists them). On the console, twelve rooms were computed
  both ways and compared: no difference.
- The dark mist of the Palace of Twilight goes out as two draws instead of 550; the GPU draws one blade of grass
  or one flower as many times as there are; flames, drops and splashes are drawn by texture instead of one by
  one; the GPU looks up the minimap's colours.
- A picture that comes late is made up for by the next ones. The delays used to add up until one picture jumped
  two steps of the game, once or twice a second in the villages, every four seconds in Castle Town. None does
  there now; at the entrance of the Palace of Twilight, the worst place, 3.5 % of the pictures still do.
- The GPU computes the texture coordinates of every material. The processor did it for some, vertex by
  vertex in every frame: 13,000 of them in the Temple of Time.
- The release is a profile-guided build: 5 to 7 % more in the villages, 17 % in the Palace of Twilight.

Loading
- Area changes take a third less time: twelve of them took 32 s together, 21 s now, shader compiles left
  out. The disc image is read as the game asks for it, not 1 KiB at a time, and unpacked by larger copies.
- The first picture after a start comes in 2.4 s instead of 3.3.
- Compiled shaders are kept in one file, read at the start, instead of one file each.

First visits
- Fewer shaders to compile, a fifth to a quarter faster each. The first time you visit a place after this
  update, its shaders compile once more.
- When it takes a while, a line at the bottom of the screen says so and counts them.

Picture
- The scene stays on the screen, still, behind the item wheel, the menus and some area changes, as on the
  GameCube. It was black.
- The minimap is shown while you play, as on the GameCube. The settings page can hide it (Display & speed): it
  costs 0.7 FPS at most in the places above.

Fixed
- One cause of the short stops in Hyrule Field's fights (0.2 to 0.7 seconds): the game waited for the memory
  card, to write the same warning at every step or to read compiled shaders one by one. It does neither now.
- Sound was late in busy places (one buffer in five in Hyrule Field's fights). None is now.
- A misspelt `--vita-` option in `args.txt` or `sequence.txt` was ignored; it stops the start with a message.
- Some effects (rings on the water, a beaten enemy's smoke, a few fires) have a second texture that stays still
  and gives them their shape. It moved along with the first one; it stays still again, as on the GameCube.
- Settings are no longer lost when the console refuses to write their file, or during a test run, and the
  page says when a change could not be saved.

For testers (off by default)
- `--vita-shader-wait=entry`: in play the game goes on while a new shader compiles, and what needs it shows
  up a moment later.
- `--vita-gxm-light-loop=on`: still fewer shaders, for a little more work on the GPU.
- `--vita-audio-core=3`: the sound on the fourth core, for consoles with the CapUnlocker plugin.

## 0.9.2 (December 2026)

A small version: the villages run faster, and the game says where to report a bug. No game data
is included: you need your own dump of the GameCube disc.

Speed
- The villages run 4 to 8 % faster, with the same picture and game state. In every game tick the
  game writes the GPU commands of each material it draws again (J3D's material "diff"), one byte
  at a time. These writes now store each 16- or 32-bit value at once: the same bytes in the same
  places (patch `dusklight/0081`, `--vita-fast-gd-write`, on by default). On a PS Vita 1000
  (15 Dec), that step went from 2.7 to 1.5 ms per tick in Ordon village centre and from 2.3 to 1.3
  in Kakariko: Ordon 14.0 to 14.6 FPS standing and 16.0 to 17.2 walking, Kakariko 17.8 to 19.1 and
  19.2 to 20.5, each reference run twice. In verify mode the game wrote every list both ways and
  compared them, with no difference: 430,220 lists in the two villages, and 1,783,264 over 40 area
  changes on the route of 0.9.1's console check (Ordon, Faron Woods, the Forest Temple's door,
  Hyrule Field, Castle Town and its sewers).

Other
- The settings page (its last section, "This page") and the start-up screens say who made the
  port and what it is built on, give the project's address, and say how to report a bug: open an
  issue on GitHub and attach `ux0:data/twilight-vita/runtime.jsonl`, the game's log.

## 0.9.1 (November 2026)

A fix version. No game data is included: you need your own dump of the GameCube disc.

Fixes
- Areas that turned plain grey after a while in one session, with Link and the HUD still drawn,
  until the game was restarted (a player's report on 0.9.0: past Faron Woods, then the twilight
  castle's sewers and tower). What happened: the shader compiler the game loads from the Vita
  (`libshacccg.suprx`) began to fail with "fatal internal error" after some minutes of play, and
  from then on every new shader failed, so whatever needed one was not drawn. In a scripted session
  on a PS Vita 1000 it broke in the 16th minute, in Castle Town, and the castle's sewers were drawn
  as plain grey. The cause, found on the console with a build that counted the kernel's objects: the
  game leaked kernel semaphores, hundreds at every area change (399 made and 2 deleted after three
  changes). The tables behind the game's mutexes and message queues kept an entry, each with its
  semaphore, for every heap and file that ever existed, and heaps and files are made again at every
  area change. Around the 24th area change the process could make no more kernel objects, and the
  shader compiler was the first thing to fail. 0.9.0 has the same leak. Now an entry goes when the
  heap or file that held it goes (patch `dusklight/0079`), and every area change writes the tables'
  size to the log, with a check that the process can still make a semaphore. On the console the
  tables stayed level from one area change to the next, with no failed check and no compiler
  failure in 123 compiles (rc4, 28 Nov). The compiler keeps 0.9.0's allocator, the game's malloc.
  The release candidates from rc3 to rc7 gave it a 12 MiB heap of its own instead, made before the
  cause above was known, and the game ran 2 to 3 times slower. Measured on the console (rc7,
  28 Nov), every compile took 3 to 6 times longer on that heap: 1.7 to 3.1 s on average instead of
  0.5 s, up to 8.8 s, so the game crawled while compiling with an empty shader cache. That heap is
  now a test option only. Releasing the tables' entries costs about 15 µs a call on the console
  (rc7); the first version's search of the whole tables was also costly (about 20 times the
  current search on a PC), so the entries are now found in a sorted index, their objects are kept
  for reuse (up to 256 of each kind), and what is deleted is deleted outside the tables' lock. The
  log writes what releasing them costs, and a test switch (`--vita-os-forget=on|count|off`)
  compares it. On the console (rc9, 28 Nov), with an empty shader cache, on the route that broke
  at the 24th area change: 41 area changes and 290 compiles with no failure, and no compiler
  reload. The mutex table was back to 535 to 546 entries at every area change. Compiles took
  0.52 s on average, against 0.50 s for the same route on 0.9.0 with the texture fix below, the
  build that broke there. Frame times matched that build minute by minute (39 ms median for both).
  Hardening, kept: a shader the compiler really fails on is no longer followed by loading the
  compiler again (with the kernel's objects used up, that stopped the game): that shader is not
  compiled again in the session, so what needs it stays undrawn, and after three such failures in
  a row, or once the process can no longer make kernel objects, the compiler is turned off for the
  rest of the session.
- The GPU texture memory filled up over area changes. The 32 MiB texture pool kept up to 14 MiB of
  textures nothing drew: 6 MiB of EFB copy textures this port never writes, and the earlier areas'
  textures, in pieces spread over the pool (40 to 60 free fragments within a few area changes). A
  texture that then found no room was drawn blank for as long as it was on screen. Now the copies
  take no memory, the textures nothing draws any more go a few frames after an area change when the
  pool is more than half full, and a texture that finds no room is made again as soon as there is
  room. On the console, with the pool cut to 12 MiB to force the case, 41 area changes in one
  session left no texture without room (26 and 27 Nov).
- The log writes the texture pool and who holds it at every area change
  (`tools/vita_memory_report.py` prints it as a table), and what the shader compiler did: its allocator,
  each reload and its reason, and each draw asked for again (26 and 27 Nov).

## 0.9.0 (November 2026)

The first version with a release page. No game data is included: you need your own dump of the
GameCube disc.

Play and presentation
- The map screens draw their map: the dungeon map with its rooms and doors, the field map with its
  terrain and zoom. The game's own off-screen map pass is drawn on the CPU; the minimap in play
  stays off (14 Nov).
- Comfort options on the settings page, Dusklight's own and all off by default: auto-save, instant
  text, hold to mash, quick transform, faster climbing, iron boots, Tears of Light and area
  changes, instant saves, rupee options, bigger wallets, aiming reticle, low-health beep, HUD
  hidden or resized, gyro Rollgoal, aim invert. A Challenge section (damage taken, no heart drops)
  and a Cheats section (infinite supplies) (13 Nov).
- The settings page has sections (L and R, or a tap on the section name) and a "Restart the game"
  entry for the settings that apply at the next start; a screen on the first launch says where the
  settings are (13 Nov).
- The disc image is also looked for in `data/twilight-vita/` on `uma0:`, `imc0:` and `xmc0:`
  (13 Nov).
- The HUD draws Square left of Cross and Circle right, as the buttons sit on the Vita; "HUD button
  positions: Original" in the settings puts the GameCube's places back (12 Nov).
- The HUD's face symbols are thicker and sit on a dark backing, so they read on a bright
  background; SELECT is drawn as the button's oval instead of the word (12 Nov).
- "Free camera" in the settings (Dusklight's own option, off by default); "Camera invert up/down"
  applies to it (11 Nov).
- An icon, a LiveArea background and a gate picture, drawn in code (11 Nov).
- In-game settings page, opened from the rear touch pad or with three fingers on the screen:
  presets, render size, speed-ups, FPS counter, prompts, confirm button, language, gyro, camera
  (5 Nov).
- Disc images as ISO, CISO or GCZ, read in place; the console's language and Enter button are
  followed (5 Nov).
- PlayStation button prompts, touch in menus, gyro aim, start-up screens that say what is missing
  (28 Oct).

Fixes
- A stop at an area change or at the restart after a fall: Link's own heaps were twenty times the
  original's size (Dusklight's room for mods), 13.3 MiB in one block of a 27 MiB heap, and the
  game stops when that block is not free. They are three times the original's size now. Found by
  loading every room of the game in the emulator; nine area changes in a row on the console
  (14 Nov).
- Dusklight's log file is written at the info level instead of debug, so loads write less to the
  memory card; the game's own error lines are kept in the runtime log (14 Nov).
- A crash when entering some areas of Hyrule Field: an enemy could be created one game tick before
  Link and read him. An enemy's creation now waits for the player (12 Nov).
- Saves: rolling backups and a repair check at start (28 Oct).

Speed (all exact: same picture and same game, checked on the console)
- Seven more defaults (13 Nov): draw commands that follow each other with nothing changed between
  them go out as one draw (the Palace of Twilight went from 7.0 to 13.3 FPS, Snowpeak Ruins room 9
  from 8.7 to 18.9); a simple shadow's volume is one joined draw (Ordon village's widest view
  went from 8.7 to 9.9 FPS); the sound is rendered one small step at a time (late sound buffers
  fell from 29 % to 0.2 % in the Palace of Twilight, and to about a quarter in the enemy areas of
  Hyrule Field); repeated register writes skip their handlers; child particles go out ten per
  draw; the room background is not drawn a second time in the presentation walk; the pad values
  come from SDL's events.
- Patient geometry cache; wide geometry cache and block decode; a cheaper pad read (10 and 11 Nov).
  Castle Town went from about 20 to 25.5-27 FPS.
- The GX worker checks less and writes uniforms straight into GPU memory; faster model maths
  (10 Nov). Hyrule Field went from 18 to 28 FPS.
- A "Speed-ups" setting, off by default, that skips work you can't see (6 Nov).
- The game ticks at a fixed 30 Hz and keeps its real speed down to 15 FPS; the picture is drawn at
  75 % and scaled (28 Oct).

Known issues: see the README.

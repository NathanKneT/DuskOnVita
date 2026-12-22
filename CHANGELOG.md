# Changelog

Dates are the days the work was checked on a PS Vita 1000. Frame rates are console measurements;
[docs/benchmarks.csv](docs/benchmarks.csv) has the runs.

## Next version

Minimap
- The minimap in play can be turned on: Minimap on the settings page (Display & speed), in force at
  once. It is off by default because it costs speed; off is the game as it was before.
- Its outline and rooms are drawn once and kept until the room, the floor, a switch or the view
  changes; each frame only draws the doors, the icons and Link's cursor over them, with the same
  picture as a full redraw (patch `dusklight/0090`, `--vita-fast-map-cache`). Its cost is not
  measured on the console yet.

Picture
- The scene can stay on the screen, still, behind the item wheel, the menus and some area changes, as on
  the GameCube. These were black: the renderer did not make the copy of the screen that the game shows there
  (patch `dusklight/0102`, `--vita-gxm-screen-copy`). Off until it is checked on the console.

First visits
- When the shaders of a place met for the first time take a while to compile, a line at the bottom of
  the screen says so and counts them. Before, the picture just stood still, for up to 25 seconds in
  Ordon.
- A faster way for the shader compiler to get its memory is in, off until it is measured on the console
  (`--vita-shader-compiler-heap=pool`).
- There can be fewer shaders to compile: materials that differ only by the scale of their coordinates
  share one, with the same picture (`--vita-gxm-shared-scales`). Over the emulator's tour of the heaviest
  places, 239 instead of 366. Off until it is measured on the console too.
- One vertex shader can serve any number of lights, instead of one shader per number
  (`--vita-gxm-light-loop`). With the change above, 212 shaders over the same tour instead of 239. Off as well.
- In play, a model or an effect met for the first time stops the game while its shader compiles. The game
  can go on instead, and show it a moment later (`--vita-shader-wait=entry`). Off as well.

Loading
- An area change is mostly a wait for the disc image, which was read 1 KiB at a time whatever the game
  asked. It can be read as the game asks for it (`--vita-disc-reads=direct`, patch `aurora/0038`), and the
  game's compressed files unpacked by larger copies (`--vita-fast-unpack=on`, patch `dusklight/0103`), with
  the same bytes. Both off until they are measured on the console.
- Two searches that an area change repeats for each file and each actor take fewer steps (patch
  `dusklight/0105`).
- The shaders compiled on an earlier visit can be read from one file at the start, instead of a file each at
  their first use in a session, which takes the console 7 to 9 ms a shader (`--vita-shader-cache=pack`). Off
  until it is measured.
- The start-up waited for the memory card after each of the some eighty lines of its log, 8 ms a line on the
  console; a thread of its own writes them now. The shader compiler's file, 3.4 MB, is read in one go. The new
  time is not measured yet.

Fixed
- The fights in Hyrule Field stopped for 0.2 to 0.7 seconds again and again: at every step the game
  wrote the same warning to its log on the memory card, and waited for the card each time. It writes
  it once now, and any other line that repeats only a few times (patch `dusklight/0098`). Not checked
  on the console yet.
- Changing a setting during a `sequence.txt` test run no longer resets the other settings.
- A misspelt `--vita-` option in `args.txt` or `sequence.txt` stops the start with a message. It was ignored.
- The settings are no longer lost when the console refuses to open or to replace their file.
- The settings page says so when a change could not be saved, for instance on a full memory card, and no longer
  restarts the game without it (patch `dusklight/0101`).

Other
- Eighteen more savings for the villages, Castle Town and busy fights are in, all off until they are measured
  on the console (`docs/PERFORMANCE.md`).
- The GPU can compute the texture coordinates of every material (`--vita-gxm-texgen=all`). The processor does
  it for some, vertex by vertex in every frame: reflections, more than 15,000 vertices in two rooms of the Temple
  of Time. Off until it is measured on the console.
- The matrix products, the matrix copies, the mixes of the skinned models and the lights' commands take fewer
  steps, with the same results (patches `dusklight/0096`, `aurora/0035`, `aurora/0039`, `aurora/0040`). Not
  measured on the console yet.
- The map screens write their texture again only when their picture changed.
- A texture whose whole picture is replaced is no longer copied first.
- The log writes what the map passes cost while one is drawn (`gfx_map_pass_window`,
  `gfx_map_cache_window`, `minimap_game_thread`).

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

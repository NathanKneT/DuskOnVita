# Performance: switches, receipts and how to measure

The PS Vita gives an application three of its four Cortex-A9 cores, at up to 444 MHz without plugins.
The original game simulates 30 ticks per second, so a frame has 33 ms. Every change here is judged by
console measurements. The Vita3K emulator is useful to check that a change keeps the picture and the
game state, never to state a frame rate. Its builds from before 27 Nov 2026 draw the minimap red while
the HUD fades in or out: they get a repeated shader instruction wrong (fixed in Vita3K's pull request
4207), the shader itself is right.

## Results so far (PS Vita 1000, console)

The latest results (0.9.5, 23 Dec, with the play profile) are in [NUMBERS.md](NUMBERS.md) and in "Last check of 0.9.5" below.
The single runs before them are in [benchmarks.csv](benchmarks.csv) (`python3 tools/charts.py`
redraws the charts), measured by `tools/vita_run_report.py` over steady windows. Build v61, at the
system clocks (333 MHz CPU, 111 MHz GPU):

| Scene | FPS | Game ticks/s |
| --- | --- | --- |
| Link's house (`R_SP01`) | 6.34 | 6.14 |
| Ordon village (`F_SP103`) | 7.39 | 5.95 |

Where one 154 ms frame goes in Link's house (v61, everything on one core): game simulation 12 ms, J3D
draw building 20 ms, GX command decode 31 ms, vertex preparation 66 ms, vitaGL calls 25 ms. Build v54
was faster but rejected: it lost draws through uniform failures.

Those two rows are from before the 444 MHz default (`--vita-clocks`), static geometry by reference
(`--vita-static-geometry=on`) and the GX worker thread (`--vita-gx-thread=on`). All three are part of
the play profile now, and the console numbers in NUMBERS.md are measured with them. In the emulator, static
geometry in verify mode compared 337,408 certified hits in three scenes with no mismatch, and cut the
bytes compared per 1,020 frames in the house from 3.07 GB to 2.37 MB.

## Builds

- `bash tools/vita_build.sh build-vita`: the default build. Per-draw diagnostic timers on, the
  optional renderer paths below compiled out.
- `bash tools/vita_perf_build.sh` (`build-vita-perf/`): the measurement build. Every start-up renderer
  path compiled in and off unless selected; per-draw timers, the vertex work probe and the cache
  re-decode oracle compiled out; frame, inclusive and scene receipts and the decode probe
  (`TWV_VITA_DECODE_PROBE`) kept. Use it on the console.
- `bash tools/vita_pgo.sh`: the measurement build again, compiled with counts of what the game really
  runs (GCC's profile-guided optimisation). Code that runs often is laid out for its usual path and kept
  together, the rest is moved out of the way; what the game computes does not change. Three steps in one
  work tree (`TWV_WORK`): `count` builds a VPK that counts how often each branch runs; run it with an
  input script, in the emulator if you like (counts are not times), and it leaves `profile_counts.bin`
  beside `runtime.jsonl`; `merge` turns one or more of these files into what the compiler reads; then
  `tools/vita_perf_build.sh BUILD-DIR -DTWV_PGO=USE`. New counts compile everything again. On the console
  (23 Dec): 5 to 7 % more FPS in the villages, 17 % at the Palace of Twilight's entrance, slower nowhere. The
  releases are made this way since 0.9.5; their counts are a file of the release.

## Run-time files

In `ux0:data/twilight-vita/`:

| File | Content |
| --- | --- |
| `game.iso` | your disc image |
| `args.txt` | options for every launch, whitespace separated, at most 511 bytes, no comments |
| `sequence.txt` | one run per line (`label: options`), one per launch, in order, then `args.txt` again; the position is kept in `sequence_state.txt` (delete it to start over; a list with another text starts at its first run, unless 0.9.2 or an older version wrote that file). With a line that says only `chain`, a run that ends itself (`--vita-exit-after`, or `quit` in its input script) starts the next one: one launch for the whole list; a run whose options the port refuses says why for 20 seconds, then the next one starts. `--vita-build=NAME` in a run starts `NAME.bin`, a second build of the game put beside `eboot.bin` in a test package (compiled with `-DTWV_BUILD_NAME=NAME`), so two builds are compared in one session |
| `shader_warmup.bin` | optional: Cg sources to compile before gameplay (below) |
| `runtime.jsonl` | written by the port: the receipts |
| `gxp_cache/` | written by the GXM backend: compiled shaders, checked before use; `stages.bin`: those met since `--vita-shader-cache=pack` was turned on, in one file |

## Play profile

A launch whose command line chooses no renderer option and no GPU backend or feature gets the play
profile: the paths that console runs found correct and faster, as one line (`platform/vita/main_vita.cpp`,
`PlayProfile`): GXM with resident geometry, compact formats and native primitives, the GX worker,
static geometry, the fast pipeline lookup, the performance build's decode and staging options and 64/64
MiB memory pools. With it come fixed 30 Hz ticks and their pacing, the 75 % render size, frame overlap, fast real
shadows, the fast actor paths marked "play" below and quiet receipts. Diagnostics (digest, captures,
GPU timing, shader capture, input scripts) keep the profile; any renderer option turns it off, and
`--vita-profile=off` keeps every path off. The receipts say which applied (`play_profile`).

## Start-up switches

Unknown or repeated switches stop the launch with an `args_error` receipt. Everything else is passed
to Dusklight (`--stage=...`, `--cvar ...`).

Added on 28 Oct:

| Switch | Default | Effect |
| --- | --- | --- |
| `--vita-profile=play\|off` | play | the play profile above; `play` forces it, and is refused together with renderer options |
| `--vita-ticks=fixed\|frames\|single` | `fixed` with the profile | game ticks at a fixed 30 Hz, at most two per frame (dusklight 0015), so the game keeps its speed down to 15 FPS; `frames` is one tick per frame (as before); `single` is at most one per loop, for emulator A/B runs |
| `--vita-tick-pacing=off\|on` | `on` with the profile since 0.9.5 | what the main loop waits for between two pictures. `off`: 1/30 s since its last wait, twice, in the painter and at the end of the loop. A picture that comes late is then never made up for: the delays add up until two game steps are due, and one picture shows both. Console, 23 Dec: 1 picture in 110 in Castle Town, where the work takes 21 ms, and 1 in 18 in Ordon. `on` waits for the next step's time, once (dusklight 0110): the next pictures make up for the late one. The same steps, 30 a second. Console, last check of 23 Dec, with the four other late switches: no picture with two steps in Ordon, Kakariko and Castle Town any more; 11, 6 and 2 % of them without. `actprof_frames_2tick` counts the pictures with two steps. The receipt `tick_pacing` is the choice made at start-up: with another frame cap, another speed or interpolated pictures the two waits stay |
| `--vita-frame-overlap=off\|on\|verify` | `on` with the profile | the first game tick runs while the GX worker finishes the last frame (aurora 0009, dusklight 0019); needs the GX worker. Console, Ordon at 75 %: 20.5 FPS off, 25.9 on. `verify` checks the memory the last frame read against the next tick |
| `--vita-fast-shadow-collect=off\|on\|verify` | `on` with the profile | the ground polygons under real shadows: the walk stops once the 256-triangle list is full and skips prisms the shadow test would reject, with the same list (dusklight 0018); `verify` runs both and reports lists that differ |
| `--vita-fast-<name>=off\|on\|verify` | see right | exact actor and painter fast paths: `search` (0032), `bg-list` (0033, terrain queries) and `flow-bind` (0034, message flows) are on with the profile; `obstacle` (0031) is off; `gx-wake` and `static-dl` (aurora 0020, 0021) are on with the profile since 10 Nov. `verify` runs the original next to the fast path and counts differences |
| `--vita-receipts=full\|quiet\|brief` | `quiet` with the profile | `full` adds the per-actor-type and painter timing used by `tools/vita_bench_report.py --actors --painter`; `quiet` keeps one 30-frame window of timings in every 300 frames; `brief` is quiet with a window every 90 frames, for hand-played console runs |
| `--vita-input-script=FILE` | off | replays a button script from the data folder (`tools/input_scripts/`), for repeatable walks |
| `--vita-import-saves=auto\|off` | `auto` | save import at boot ([ARCHITECTURE.md](ARCHITECTURE.md), "Saves") |
| `--vita-gxm-uniform-split`, `--vita-gxm-fragment-split` `=on\|off\|verify`; `--vita-gxm-uniform-reuse`, `--vita-gxm-pipeline-memo` `=on\|off` | `off` | GXM experiments: lighting and TEV registers in their own uniform buffers, reuse of the last uniform reservation, a memo of the last pipeline checked. The memo is on with the profile since 10 Nov; the others are not measured on the console |

Added on 6 and 10 Nov (every `verify` mode runs the original next to the fast path and counts
differences; in the six bench places in Vita3K they found none):

| Switch | Default | Effect |
| --- | --- | --- |
| `--vita-fast-mtx=off\|on\|verify` | `on` with the profile | `C_MTXConcat` and the J3D weight-envelope sums through NEON, same result bit for bit (aurora 0022, dusklight 0037). Console verify: 10.6 million products, no difference. Since 22 Dec the same operations use other registers, and the sums stay in registers too (dusklight 0096) |
| `--vita-fast-search-index`, `--vita-fast-hair`, `--vita-fast-rnd`, `--vita-fast-envelopes` `=off\|on\|verify` | `on` with the profile since 10 Nov | actor ID and name searches from an index of the kept process list (dusklight 0039); the E_s1 hair keeps only the product column it uses (0041); the game's random numbers without `fmodf` (0040); a weight envelope multiplies each joint's matrices once per calc instead of once per mix (0053). Console, Ordon village centre: execute 2.2 ms per tick faster with the four on |
| `--vita-fast-gen-mode`, `--vita-fast-pipeline-info` `=off\|on\|verify` | `on` with the profile since 10 Nov | GX worker: a material's gen-mode, colour-channel and texgen writes that leave the decoded state as it was no longer mark the pipeline changed (aurora 0023); the pipeline a lookup has just returned is not compared with the same config again. Console: the pipeline step fell from 10.7 to 5.1 ms per frame in Ordon village centre, from 13.6 to 3.7 in Hyrule Field |
| `--vita-fast-unseen-map=off\|on` | `on` with the profile since 10 Nov, `off` since 0.9.5, where the minimap is shown | the minimap's polygons are not sent while the backend has no off-screen target to draw them in (dusklight 0052): with `on`, the minimap is missing from the picture. Since 14 Nov the map screens' own pass is sent and drawn on the CPU (dusklight 0073). Hyrule Field sent 351 such draws per frame. The settings page's Minimap (on by default since 0.9.5) turns it off with the profile, in measured runs too, so the minimap is drawn: type `=on` to compare with older runs. It costs 0.7 FPS at most with 0.9.5 (console, last check of 23 Dec); `gfx_map_pass_window` then gives its draws per frame and its span (a rough guide: it includes the GX worker's waits), `minimap_game_thread` the main thread's time. Compare the frame times for the real cost |
| `--vita-gxm-uniform-direct=off\|on\|verify` | `on` with the profile since 10 Nov | each draw's default uniforms written straight into the reserved buffers, only the vectors it sets; every program's layout is checked against `sceGxmSetUniformDataF` when it is created. Console: about 1 ms per frame off the GX worker |
| `--vita-skip-hidden-draw`, `--vita-skip-offscreen-anim`, `--vita-rest-creatures` `=off\|on` | `off`; the settings page's Speed-ups | picture-only: no actor draw in a game tick that another tick follows before the frame is shown (grass still draws, dusklight 0045); no skeleton update for a few ambient animals while they are off screen (0046); far, unseen fish (no rod out), pumpkins and chickens take the game's own no-execute path until Link comes near (0047) |
| `--vita-crowd=full\|half\|low` | `full`; the settings page's Speed-ups | how many passers Castle Town's crowd keeps walking (dusklight 0048). Resting creatures and a smaller crowd draw fewer random numbers, so random idle choices can differ |
| `--vita-state-digest=off\|on` | `off` | test only: one hash of the game state per tick (every actor's place, angles, speeds, health, status and condition flags; the save data; both random generators), to check that a run with a speed-up on plays the same game as a run with it off (dusklight 0044) |

Added from 10 to 13 Nov (the first seven rows are the defaults that came with 0.9.0):

| Switch | Default | Effect |
| --- | --- | --- |
| `--vita-fast-draw-runs=off\|on\|verify` | `on` with the profile since 13 Nov | a quad or triangle-list draw command followed by more of the same kind, with nothing changed between them, goes to the backend as one draw (the game draws snow, rain, the twilight squares and text one quad per command); `verify` joins nothing and checks each candidate. Console: the Palace of Twilight 7.0 to 13.3 FPS, Snowpeak Ruins room 9 8.7 to 18.9, no mismatch |
| `--vita-fast-shadow-lists=off\|on\|verify` | `on` with the profile since 13 Nov | a simple (blob) shadow's volume is drawn from a display list in which its eight triangle strips are one indexed draw of the same 16 triangles in the same order. Console: Ordon village's widest view 8.7 to 9.9 FPS, no mismatch |
| `--vita-fast-reg-repeats=off\|on\|verify` | `on` with the profile since 13 Nov | a TEV colour or konst write equal to the value last decoded for that register, and a light load equal to the words last decoded, skip their handlers; `verify` runs the handler and compares the state. No mismatch in any console run since 12 Nov |
| `--vita-audio-pull=frame\|subframe` | `frame`; `subframe` with the profile since 13 Nov | how much sound one render call makes: a whole 16.7 ms sound frame, or 80 samples at a time (the same subframes in the same order, spread evenly over the device buffers). Console: late sound buffers in the Palace of Twilight 29 % to 0.2 %, in Hyrule Field's enemy areas 47 % to about a quarter |
| `--vita-fast-particle-palette=off\|on` | `on` with the profile since 13 Nov | child particles, which the game draws one per draw, go out up to ten per draw through the ten position-matrix slots; each vertex is still transformed by its own particle's matrix |
| `--vita-fast-present-bg=off\|on` | `on` with the profile since 13 Nov | the room's background actor does not run its draw a second time in the presentation walk when frame interpolation is off |
| `--vita-fast-pad=off\|on\|verify`, `--vita-fast-pad-events=off\|on\|verify` | `on` with the profile since 10 and 13 Nov | `pad`: PADRead keeps the SDL gamepad values asked since SDL last pumped events, so each button or axis is asked once per pump (console: 2,292 reads compared in verify, no difference). `pad-events`, with `pad` on: the kept values are brought up to date by SDL's own button and axis events instead of being dropped at each pump |
| `--vita-fast-wide-cache`, `--vita-fast-decode-blocks`, `--vita-fast-patient-cache` `=off\|on\|verify` | `on` with the profile since 10 and 11 Nov | geometry cache: a packet is looked for in a group of 8 entries instead of 4; a packet of more than 256 vertices is decoded 256 at a time; a packet is stored the second time its key is seen and survives one frame without use (console: Kakariko stores 16 packets per frame instead of 77). `verify` decodes again and compares |
| `--vita-gxm-submit-thread=off\|on\|verify` | `off` | GXM only: the GX worker hands each finished draw to a third thread that makes the GXM calls. Console: about 2 ms less GX worker time and no FPS gained in the villages, slower in Hyrule Field's enemy areas |
| `--vita-gxm-draw-merge=off\|on\|verify` | `on` with the profile since 23 Dec | GXM only: a quad or triangle-list draw whose state and sampler requests equal the previous one's byte for byte, and whose vertices follow it directly, joins that draw. Beyond what `draw-runs` joins, per frame in the emulator: 148 of 730 draws at the Palace of Twilight's entrance, 50 of 331 in a room of Faron Woods, 22 of 241 in Castle Town, none in Ordon. On the console (23 Dec), 67 in the first and 78 in the second |
| `--vita-gxm-draw-split=on\|off` | `off` | GXM diagnostic: each draw's backend time split into its steps; several clock reads per draw, so only for a run that measures the split |
| `--vita-cpu-counters=off\|on` | `off` | test only: the processor's own event counters (psp2 `ScePerf`), summed over 150 painted frames for the main thread's execute, draw and painter and for the GX worker: instructions, cycles lost to the caches, the TLB and writes, cache misses, mispredicted branches. Three sets of six events take turns. About sixty system calls per frame; if the console refuses the module or a counter, the log says so and the game runs as without it |
| `--vita-audio-core=2\|3` | `2` | `3` puts the sound thread on the core the system keeps for itself, which leaves core 2 to the other threads. Games get that core only with the CapUnlocker plugin; without it the sound stays on core 2 and the log says so (`audio_core_3`). A test for players who have the plugin (issue 3), not tried on a console yet |
| `--vita-audio-priority=default\|high` | `default` | the sound thread's priority; `high` puts it 16 steps above the thread that opens the port. Console, 13 Nov: no gain |
| `--vita-place=X,Y,Z,ANGLE` | none | bench lines only: puts Link at that position once the place has loaded |
| `--vita-sync-loads=off\|on` | `off` | test only: the thread that queues a load request waits until the loader thread has finished it, and a new place's scene until its sound banks are there (patch `dusklight/0104`), so loading takes the same number of game ticks in every run and two emulator runs can be compared frame by frame |
| `--vita-disc-read-test=MIB` | none | 1-1024: reads that much of the disc image through its container before the game starts, the way `--vita-disc-reads` says, and reports the read speed (log only) |
| `--vita-disc-reads=stdio\|direct` | `direct` with the profile since 23 Dec | how the game's reads of the disc image reach the card. `stdio`: through SDL and the C library, which fills a buffer of 1 KiB and copies it whatever the size asked, sixteen system calls for each 16 KiB. `direct`: the system's own calls and no buffer between (patch `aurora/0038`, `disc/disc_file.cpp`): for an ISO one read of the file per read of the game, straight into its memory, for a CISO or GCZ image one per block. A read that fails is tried once more with the file opened again. The same bytes. While an area loads the console's three cores are idle about two thirds of the time (15 Dec): the game waits for the card. On the console (23 Dec) the image is read at 11.4 MiB per second instead of 2.5, and a read costs the game 202 us per KiB instead of 473. `area_ready` in the receipts has the time of each area change and what of it was reading. Keeps the play profile; `disc_reads_mode` at boot is what was asked, `direct=1` in `start_reads` says that the image is read so |
| `--vita-gxm-texture-pool=MIB` | 32 | test only, 4-64: the GXM texture pool's size, so that an emulator run reaches a full pool within a few area changes, as hours of play do |
| `--vita-shader-compiler-reload=N\|fail:N` | off | test only, N 1-1000, GXM backend only (refused with vitaGL). `N`: the GXM backend unloads and reloads `libshacccg` before every Nth compile that runs the compiler (GXP cache misses). `fail:N`: every Nth such compile is reported as an internal error, in turn on its first result only (the compile run again after the reload is real: `shader_compiler_retry`; if it fails for real, it counts as any real failure) and on both (the stage fails and its pipeline is tried again: `gfx_pipeline_retry`, `gfx_pipeline_recovered`); injected failures are never remembered, and stop while fewer than two reloads remain. At most 16 reloads per process, forced and injected ones included (the `heap full` ones apart). Keeps the play profile; `shader_compiler_reload_requested` or `shader_compiler_fail_requested` at boot |
| `--vita-shader-compiler-heap=newlib\|pool\|verify` | `pool` with the profile since 23 Dec | where the GXM shader compiler gets its memory, GXM backend only. `pool`: from a pool made for its many small blocks (10,000 to 216,000 per compile), a list per size and no lock. Console, 23 Dec: 296 ms on average for a vertex shader instead of 387, 240 for a fragment one instead of 302, over 191 shaders compiled both ways, the same programs. `verify`: every shader is compiled with both, each going first in turn, and the two programs are compared: `shader_compiler_compared` gives both times, `gxm_compiler_different` must stay 0. Run it first: the programs `pool` makes go into the player's cache like any others, unless `--vita-shader-cache=off`. Keeps the play profile |
| `--vita-shader-cache=on\|pack\|off` | `pack` with the profile since 23 Dec | GXM backend only. `on`: a compiled shader is kept in a file of its own, opened at its first use in a session: 7 to 9 ms each on the console, and 57 of them in the longest case, 0.5 s (15 Dec). `pack`: they are also in one file, `gxp_cache/stages.bin`, read once at the start; what a session compiles, or takes from a file of its own, joins it at the next area change, or after 150 frames without a new one: 34 to 53 ms at the start for 186 shaders (23 Dec); `gxm_stage_pack` at boot has its size and time. Keeps the play profile. `off`, test only: neither reads compiled shaders from the memory card nor writes them, and leaves out a warm-up file, so every place is a first visit; the player's own cache stays as it is |
| `--vita-shader-wait=always\|entry\|never` | `always` | GXM backend only. The console compiles each shader it meets for the first time, about half a second each. `always`: the game stands still meanwhile, as in every version so far. `entry`: it does so at the start, and from an area change until the place is there (or 300 frames have passed) and 30 frames in a row needed no new shader; after that, in play, a thread of the lowest priority compiles the new ones. Meanwhile what needs one is drawn with the same material's shader for another number of lights, when there is one (for more lights the picture is the same, for fewer some light is missing), or left out of the picture. `never`: the same from the first frame on, so a place seen for the first time fills up bit by bit. An area change drops what the place left behind had asked for. A still picture (`--vita-gxm-screen-copy`) keeps what was missing when it was taken. The game's state is the same in all three. The compiler then takes its memory from the pool (`--vita-shader-compiler-heap=pool`), which needs the lock the game's own threads take for its large blocks only. Not measured on the console yet. Keeps the play profile; `shader_wait_requested` at boot, `gxm_background_*` in the receipts, and in every mode `gxm_draws_left_out` and `gxm_draws_stood_in` when there were any |
| `--vita-gxm-shared-scales=off\|on` | `on` with the profile since 23 Dec | GXM backend only. The game stores most positions, normals and texture coordinates as integers, each array with a power of two to multiply it by. That number is written in the text of the vertex shader, so two materials that differ only by it need two shaders. `on` sends it with the draw instead (the uniform `attr_scale`): the same multiplication by the same number, and one shader for both. Over the emulator's tour of the heaviest places, 92 vertex shaders instead of 219; the 147 fragment shaders stay. The shaders already on the card have the other text, so a place already seen compiles its vertex shaders once more (72 over seven places). The GPU's time is the same (console, 23 Dec). Keeps the play profile; `gxm_shared_scales` at boot |
| `--vita-gxm-light-loop=off\|on` | `off` | GXM backend only. The text of a vertex shader holds one block per light, so a material needs one shader for each number of lights that reach it, and in play a new one when that number changes. `on` writes the block once, in a loop, and sends the number of lights with the draw: the same operations on the same numbers, and one shader for any number of lights but none. Over the emulator's tour of the heaviest places, 65 vertex shaders instead of 92 with `--vita-gxm-shared-scales`, 163 instead of 219 without it. In the loop the GPU reads the lights from memory instead of its registers: about 112 instructions for a vertex lit by two lights instead of 94, 240 instead of 222 for six. On the console (23 Dec) the GPU needs 0.5 to 1.1 ms more per frame in four places with Link standing, 2.7 at the Palace of Twilight's entrance: too much for a few shaders less, so it stays off. The shaders already on the card have the other text, so a place already seen compiles its lit vertex shaders once more. Keeps the play profile; `gxm_light_loop` at boot |
| `--vita-gxm-texgen=fit\|all` | `all` with the profile since 23 Dec | GXM backend only. The GameCube makes texture coordinates out of a vertex with matrices, for reflections and moving textures, and the vertex shader does the same. `fit` leaves two kinds of materials to the CPU: the lit ones with three texture matrices and more, whose uniforms do not fit in the 128 vectors vitaGL allows, and those with the number of a matrix in each vertex (the reflections on some skinned models, the effect of a warp). It computes them vertex by vertex, in every frame, and their vertices are not kept in the model cache. `all` gives them to the GPU, which reads what does not fit in its registers from memory: the same matrices, on the same vertices, and their vertices are kept like the others. In the emulator, 20 rooms of 148 have more than a thousand such vertices in a frame: 21,656 in Zora's Domain, more than 15,000 in two rooms of the Temple of Time; on the console, 12,978 in one of these two rooms, 4,923 at the Palace of Twilight's entrance and 2,638 in Faron. None with `all`, and the GPU's time is the same (23 Dec). These materials compile their vertex shader once more. Keeps the play profile; `gxm_texgen_all` at boot, and `gfx_cpu_texgen_vertices` counts what stays on the CPU |
| `--vita-gxm-screen-copy=off\|on` | `on` with the profile since 23 Dec | GXM backend only. When the item wheel or a menu opens, and at some area changes (the exit's data on the disc says which), the game copies the screen once and shows that copy in place of the scene. The renderer makes no copy of the screen, so these are black. `on` makes this one: the scene ends there, the GPU's copy engine halves the picture (360x204 at the 75 % render size; the GameCube's is 304x224), and a second scene goes on over the same colours. The renderer waits for the GPU at that moment, once per opening. No other frame has a copy, so the water and the heat haze stay as they are. The picture takes 0.3 MiB of the texture pool (0.5 at the full render size); a menu's goes when the menu closes, an area change's stays until the next one. Nothing is copied under `--vita-gxm-gpu-split`, and `--vita-gxm-gpu-timing` counts only the second scene of the frame with the copy. On the console (23 Dec), 17 copies, none failed, 40 ms each with the wait. Keeps the play profile; `gxm_screen_copy` at boot, then the totals `gxm_screen_copies`, `gxm_screen_copy_failures` and `gxm_screen_copy_us` |
| `--vita-gxm-map-palette=off\|on` | `on` with the profile since 0.9.5 | GXM backend only. A map picture (the minimap, the map screens) has 8 bits per pixel, a number in a list of up to 256 colours, and that list changes in nearly every frame (the pulsing border). `off` looks up the colour of every pixel on the CPU and writes a new RGBA texture each time, 275 KB for the minimap: with the drawing of the pass, 3.5 to 3.8 ms of the GX worker in every frame (console, 23 Dec). `on` gives the GPU the 8-bit picture and the list as they are, 70 KB, as a palette texture, and it looks the colours up while it draws: the same colours at the same places. `--vita-fast-map-cache=verify` keeps the first way. Console, last check of 23 Dec: with it the whole minimap costs the GX worker 0.3 to 1.6 ms per frame. Keeps the play profile; `gxm_indexed_pictures` counts them |
| `--vita-gxm-leaf-instances=off\|on` | `on` with the profile since 0.9.5 | GXM backend only, with `--vita-fast-leaves=on`. A blade of grass is 54 vertices: the game thread multiplies its positions by its matrix, and the GX worker then decodes every vertex, about 0.4 µs each. That is 10,000 vertices per frame in Ordon and in Kakariko and 18,600 in Faron Woods (console, 23 Dec). `on` sends one blade of each kind, its 32 different vertices once, then a matrix and a colour for each blade, 52 bytes instead of 972, and the GPU draws that blade as many times (aurora 0041, dusklight 0107): the same blades, in the same order, with the same colours. A position can differ by the rounding of the GPU's multiplication. When the list has no room the leaves are drawn as with `off`; when the shader does not compile, or GXM refuses the draw, they are from the next frame on (`gfx_leaf_instances_refused`). Console, last check of 23 Dec, with the four other late switches: 26 to 30 FPS standing in the grass of Hyrule Field, where the GX worker decodes 1,600 vertices per frame instead of 27,600. Keeps the play profile; `gxm_instanced_draws` and `gxm_instances` count them |
| `--vita-shader-compiler-heap=MIB` | off (newlib `malloc`) | test only, MIB 4-64 (digits only, once), GXM backend only (refused with vitaGL). The GXM shader compiler allocates from a private heap of MIB MiB instead of newlib's `malloc` (0.9.0's, the default). Measured on the console it makes every compile 3 to 6 times slower (12 MiB: 1.7 to 3.1 s on average instead of 0.5 s, up to 8.8 s), so it is for testing the `heap full` reloads only: the reload comes when less than the reserve is left, 4 MiB but at most the heap less 1 MiB (4 MiB: 3 MiB, after about 35 compiles; 6 MiB: after about 65). Combines with `--vita-shader-compiler-reload`. Keeps the play profile; `shader_compiler_heap_requested` at boot |
| `--vita-os-forget=on\|count\|off` | on | test only, once, any renderer. How Dusklight's OS side tables release the entries of dead guest objects (patch `dusklight/0079`): `on` erases them (their objects pooled for reuse); `count` finds and counts them but erases nothing, so the tables grow as before 0079 and the process runs out of kernel objects after about 24 area changes; `off` does nothing. For comparing the release's cost on the console, one session per mode (`os_sync_forget`). Keeps the play profile; `os_forget_requested` at boot |

Added on 15 Dec:

| Switch | Default | Effect |
| --- | --- | --- |
| `--vita-fast-gd-write=off\|on\|verify` | `on` with the profile since 15 Dec | the material diff in each game tick's draw step writes its display lists with each 16- and 32-bit value stored at once instead of byte by byte, the same bytes (dusklight 0081); `verify` writes each list both ways and counts lists that differ. Console, 15 Dec (references repeated): the diff from 2.7 to 1.5 ms per tick in Ordon centre and 2.3 to 1.3 in Kakariko; Ordon 14.0 to 14.6 FPS standing and 16.0 to 17.2 walking, Kakariko 17.8 to 19.1 and 19.2 to 20.5. Verify compared 430,220 lists in the two places, no difference |
| `--vita-fast-gd-blocks=off\|on\|verify` | `on` with the profile since 23 Dec | in the same diff, the lights and the fog, which all the materials of a model share, are encoded once per model and copied (dusklight 0083); `verify` writes each list both ways and counts lists that differ (`fast_gd-blocks_*`) |
| `--vita-fast-hidden-diff=off\|on\|verify` | `on` with the profile since 23 Dec | in a game tick that another tick follows before the picture is drawn, the diff writes no display list: only the drawing reads them, and the next tick writes them again (dusklight 0084); where there is a mirror, which draws the models of both ticks, every list is written; `verify` writes them and counts the lists that any part of the drawing uses and the shown tick had not written |
| `--vita-fast-leaves=off\|on\|verify` | `on` with the profile since 23 Dec | grass and flowers: each blade's vertices go into the command buffer as one block instead of four GX calls per vertex, the same bytes (dusklight 0082, aurora 0031); `verify` draws with the original calls and compares every blade (`fast_leaves_*`) |
| `--vita-fast-leaves-update=off\|on\|verify` | `on` with the profile since 23 Dec | grass and flowers in each game tick: a sway matrix is built when the first blade uses it, and the blades' own matrices are not built in a tick that is not shown (dusklight 0085); `verify` runs both and compares state and matrices |
| `--vita-fast-hud=off\|on\|verify` | `on` with the profile since 23 Dec | a HUD element's colour-stage registers are written once each, as one block, instead of two to six times by 13 GX calls and 9 more per stage (dusklight 0086, aurora 0033); `verify` makes the original calls and compares the registers they leave (`fast_hud_*`) |
| `--vita-fast-anim-keys=off\|on\|verify` | `on` with the profile since 23 Dec | a joint's animation curves are searched with integer comparisons instead of float ones: the same keys, the same interpolation (dusklight 0087); `verify` runs both for every joint and compares the transforms |
| `--vita-fast-shape-mtx=off\|on\|verify` | `on` with the profile since 23 Dec | the matrices a group of a model's vertices uses (up to ten, position and normal) are computed straight into one command, instead of nine calls and four commands for each: the same matrices bit for bit (dusklight 0088, aurora 0034); `verify` loads them with the original calls, and the GX worker compares them with the block (`fast_shape_mtx_*`) |
| `--vita-fast-hidden-shadow=off\|on\|verify` | `on` with the profile since 23 Dec | in a game tick that another tick follows before the picture is drawn, a real shadow does not collect the ground it falls on: only the drawing reads it, and the next tick collects it again (dusklight 0089); `verify` collects it and counts the shadows that the drawing uses and the shown tick had not collected |
| `--vita-fast-bg-boxes=off\|on\|verify` | `on` with the profile since 23 Dec | an actor's terrain check (3 ms per game tick for Ordon's 46 actors) asks every ground that is not the room's own (doors, bridges, crates) seven to nine times, and 99 in 100 only find that the actor is outside the box around them: those boxes are kept side by side and compared together, and only the grounds touched are asked, in the same order (dusklight 0091); `verify` asks them all, compares the kept boxes, and counts the answers that would have been missed |
| `--vita-fast-bg-prisms=off\|on\|verify` | `on` with the profile since 23 Dec | a terrain query on a room's ground reads the triangles of the cells it crosses, their normals and their codes; whether a triangle can be a floor, a ceiling, a wall or water is kept in one byte instead, and only those that can answer are read (dusklight 0092): nine in ten are not, for ceilings and water; `verify` reads them all, and counts the ones it keeps that would have been left out |
| `--vita-fast-hidden-weights=off\|on\|verify` | `on` with the profile since 23 Dec | in a game tick that another tick follows before the picture is drawn, a skinned model (villagers, fish, the horse) does not mix its joints into the weighted matrices that only the drawing reads: it copies the joints, and the mixes are made from the copy if something asks for one (dusklight 0093); `verify` mixes in every tick, and again from the copy, and compares |
| `--vita-fast-hidden-lines=off\|on\|verify` | `on` with the profile since 23 Dec | in such a tick the points of the ropes, the reins and the shadow beasts' hair are copied instead of turned into ribbons that face the camera; the ribbons are made from the copy if they are drawn (dusklight 0094); `verify` makes them in every tick, and again from the copy, and compares |
| `--vita-fast-joints=off\|on\|verify` | `on` with the profile since 23 Dec | at every calc of a model, the matrix of a joint whose scale is 1 (93 in 100) is made and multiplied by its parent's in registers and stored once in each of its two places; brothers share one copy of their parent's matrix; and the quaternion of a joint's rotation is made only when a fade between two animations starts from it (dusklight 0095); `verify` makes each matrix, and each quaternion that is used, both ways and compares |
| `--vita-fast-crowd=off\|on\|verify` | `on` with the profile since 23 Dec | the streets of Castle Town hold about ninety people whose skeletons are calculated whole at every tick, while the game reads only the way to the head of those it does not draw, and draws four: the calc stops at the head, and the other joints are made when one is drawn or changes animation (dusklight 0097). Console, 15 Dec: 12.4 ms of each tick went into the skeletons of people who were not drawn. `verify` calculates them whole, then both parts alone, and compares |
| `--vita-fast-sound-mix=off\|on\|verify` | `on` with the profile since 23 Dec | the sound thread's mixer: the voices are decoded in place, resampled four samples at a time, filtered and mixed four voices at a time, and the reverb works on 80 samples at once: the same samples, bit for bit (dusklight 0099). Console, 15 Dec: with 40 to 50 voices (Castle Town, the fights in Hyrule Field) the sound thread took 80 to 97 % of core 2. With `on` the game's thread also goes first: the sound thread starts no subframe during the game's sound step, or while a thread waits for the sound lock, for 1.5 ms of each 10.7 ms buffer at most (dusklight 0100). The waits for that lock are counted in every mode (`audio_lock_waits_us`: count/total/longest). `verify` makes one subframe in sixteen both ways and compares samples and state |
| `--vita-fast-unpack=off\|on\|verify` | `on` with the profile since 23 Dec | the loading thread's unpacking of the game's compressed files (2,441 of the 3,696 on the European disc, 308 MiB that make 445): read in pieces of 128 KiB instead of 16, and written by copies of eight and sixteen bytes instead of one byte at a time (patch `dusklight/0103`, `runtime/fast_unpack.hpp`). The same bytes, for every one of these files too; one that is damaged, or that the card does not give whole, is left to the game's loop (`fast_unpack_calls` above `fast_unpack_fast`). It shortens the area changes, not the frames in play. `verify` runs the game's loop, then this one on the same file, and compares: the reads and `packed_kib` of `area_ready` then count that second run, its `unpack_ms` does not |
| none | always | a GX command's values go into the command buffer with one check and one move of the write position, the same bytes (aurora 0032; `tests/gx_commands_test.cpp` compares them with Aurora's own functions) |

`verify` compares values; it does not see everything `on` does. With `joints` it makes each matrix both ways but
visits the joints in the old order; with `hidden-weights`, `hidden-lines`, `hidden-shadow` and `crowd` it still makes
everything in every tick, so something that would read too early with `on` goes unnoticed; with `shape-mtx` the worker
compares the new command and does not load it; with `lazy-regs` it keeps its own copy of the BP values only, and does
not see a write wrongly taken for a repeat; with `sound-mix` the sound thread does not let the game go first. The host
tests compare whole runs with the switch off and on for that, and two runs of the same tour with
`--vita-state-digest=on`, off and on, must give the same digests.

Added on 22 Dec:

| Switch | Default | Effect |
| --- | --- | --- |
| `--vita-fast-new=off\|on\|verify` | none | test only: one mode for the twenty-one switches that came with 0.9.5 (`gd-blocks`, `hidden-diff`, `leaves`, `leaves-update`, `hud`, `anim-keys`, `shape-mtx`, `hidden-shadow`, `bg-boxes`, `bg-prisms`, `hidden-weights`, `hidden-lines`, `joints`, `crowd`, `sound-mix`, `unpack`, `decode-words`, `pipeline-regs`, `lazy-regs`, `mist`, `particles`), which do not fit together in the 511 bytes of a line; one typed by itself keeps its own mode |
| `--vita-fast-map-cache=off\|on\|verify` | `on` with the profile; only acts on map pictures: the minimap and the map screens' colours | the minimap's outline and rooms are sent once and kept as an 8-bit picture; while the map data, the view, the floor, the rooms and their switches are the same, each frame only sends the doors, icons and cursors, drawn over it. A map picture, the map screens' too, only gets its colours again in the rows that changed or that use a colour that did, and its texture is not written when nothing did (dusklight 0090). Where the map has a pulsing border line, its colour changes all the time, so the texture is written all the time too. (`--vita-gxm-map-palette` is the answer to that.) `verify` draws each kept pass in full as well, shows that one and counts differences (`fast_map_cache_picture_mismatches`, `_colour_mismatches`). Receipts: `fast_map_cache_hits`, `fast_map_cache_misses` (by reason), `gfx_map_cache_window` |
| `--vita-fast-decode-words=off\|on\|verify` | `on` with the profile since 23 Dec | the GX worker's vertex decoder (grass and flowers are 9 in 10 of the vertices it decodes in Ordon village, about 7,900 per frame): the loops for F32 values, packed integers and colours read an attribute's fields once per packet instead of once per vertex, move words instead of bytes, and no longer call `memcpy` or `memset` for a vertex; a packet of more than 256 vertices goes to the GPU's memory block by block instead of through a cached copy of the whole packet. The same bytes; `verify` decodes every packet both ways, the large ones block by block too, and compares (`gfx_decode_words_*`) |
| `--vita-fast-pipeline-regs=off\|on\|verify` | `on` with the profile since 23 Dec | the GX worker looks up a draw's pipeline by the GX registers its description is made of, about 25 words, before that description is filled and hashed (about 700 bytes; about 125 times per frame in Ordon village, 22 µs each). Registers already seen give the pipeline at once. One found pipeline in 128 is looked up by its description too, and another answer turns the switch off; `verify` does it for every one (`fast_pipeline_regs_*`). Needs `--vita-pipeline-fast=on` and `--vita-gx-decode=on`, as in the profile; without them it does nothing |
| `--vita-fast-lazy-regs=off\|on\|verify` | `on` with the profile since 23 Dec | one loop of the GX worker reads the register commands and keeps the raw values; a register is decoded when a draw needs it, if its value is not the one decoded last. In Ordon village the worker decodes about 4,900 BP writes per frame, and two thirds of them are replaced or put back before a draw reads them (the fog registers almost always). Matrices are copied without being compared. `verify` decodes every register once more at each draw, which must change nothing, and checks the raw values against the original arithmetic (`fast_lazy_regs_*`). With `on` or `verify`, the calls of `gfx_decode_probe_*` for BP, XF and CP count the timed and counted frames only, and `fast_reg_repeats_bp` grows on those frames only |
| `--vita-fast-mist=off\|on\|verify` | `on` with the profile since 0.9.5 | the dark mist of the Palace of Twilight, up to 2,000 particles that the game draws one quad at a time, the odd ones a second time with two colours of their own: in the entrance hall, 14.8 ms of the game thread's 45 per frame and 550 of the GX worker's 815 draws (console, 23 Dec). One walk of the particles prepares both layers, and each layer is one draw (dusklight 0106, `runtime/fast_mist.hpp`): the first one's bytes are the game's, the second one has its colours in its vertices instead of in the colour-stage registers, so they are interpolated: the picture can differ by their rounding, 1 in 255. Console, last check of 23 Dec, with the four other late switches: 18 to 29 FPS there. `verify` draws with the original calls and compares every quad, colour and particle (`fast_mist_*`) |
| `--vita-fast-particles=off\|on\|verify` | `on` with the profile since 0.9.5 | Dusklight draws an emitter's particles at once, except where each particle has a texture of its own (flames, drops, splashes, dust: 1,284 of the disc's 6,906 effects) or turns along its direction (459 more). Those are one draw per particle, which costs the GX worker some 37 µs and the game thread as much: about 400 of the 980 draws of a frame in the Lakebed Temple (emulator count). `on` batches them as well (dusklight 0109): where the particles only add to the picture and write no depth, their order does not show and each texture is one draw; elsewhere the order stays and a draw ends where the texture changes. A batch's quads go into the command buffer as one block each instead of some sixteen GX calls, the same bytes. `verify` draws the original way and compares the quads each texture would get, and every block (`fast_particles_*`). Console, last check of 23 Dec, with the four other late switches: 17 to 29 FPS standing in the Lakebed Temple |

The play profile also renders at 75 % (`--vita-gxm-scale=75`) unless the command line chooses a
scale: drawn full width, Link's house needs about 67 ms of GPU per frame at 100 % and about 43 at 75 %.

Available in every build:

| Switch | Default | Effect |
| --- | --- | --- |
| `--vita-clocks=legacy444\|system` | `legacy444` | 444/222/222/166 MHz (CPU/bus/GPU/crossbar) through scePower, no plugin; `system` keeps the system's clocks, as a control |
| `--vita-exit-after=SECONDS` | off | 10-3600: the run ends itself that long after Link first appears, with the receipts written |
| `--vita-static-geometry=off\|on\|verify` | `off` | J3D display lists and their arrays by reference (aurora 0006, dusklight 0014); certified cache hits skip the byte comparison; `verify` compares every certified hit and counts differences |
| `--vita-gx-thread=off\|on` | `off` | Aurora's GX FIFO, and every vitaGL draw, on a worker thread on core 1 (aurora 0007); the game thread keeps core 0 |
| `--vita-gpu=vgl\|gxm` | `vgl`; `gxm` with the play profile | the renderer: vitaGL, or the direct GXM backend ([ARCHITECTURE.md](ARCHITECTURE.md)); if it fails to start, the run writes `gfx_init_failure` and exits |
| `--vita-gxm-resident=on\|off` | `off` | GXM only: certified geometry and static-list indices stay in a GPU memory arena instead of being copied every frame |
| `--vita-gxm-compact=off\|on\|colors` | `off` | GXM only: integer positions, normals and texture coordinates keep their GX format (exact); `colors` also sends RGBA8 colours as bytes |
| `--vita-gxm-primitives=on\|off` | `off` | GXM only: quads, strips and fans drawn natively, without index lists (aurora 0008) |
| `--vita-gxm-gpu-timing=on\|off` | `off` | GXM diagnostic: per-frame GPU time and what presenting waits for, stamped from the GPU's notifications and the display callback (retail GXM has no GPU timestamps); and for how many refreshes of the screen, 60 a second, each picture stayed (`gxm_picture_refreshes`) |
| `--vita-gxm-gpu-split=N` | off | GXM diagnostic, N = 2-8: each frame cut into N scenes of equal draw shares, each with its own GPU time; the extra depth loads and stores keep the picture and add GPU time |
| `--vita-gxm-scale=100\|75\|67\|50` | `100` | GXM diagnostic: render at 720x408, 640x368 or 480x272 and let the display scale up, to test whether a frame is fill-bound; changes the picture |
| `--vita-pipeline-fast=off\|on\|verify` | `off` | fill the GX pipeline config in place and look it up by a compact key, instead of rebuilding, hashing and comparing the whole ~2.7 KB config at every state change; `verify` runs both and counts differences (`gfx_pipeline_fast_*_mismatch`) |
| `--vita-gpu-digest=off\|on\|draws:A-B` | `off` | one `gfx_digest` receipt per frame: a hash of what the frame hands to the renderer; `draws:A-B` also writes each draw's hash for frames A to B to `digest_draws.txt` |
| `--vita-capture=A-B/S` | off | PNG captures of frames A, A+S, ... up to B (at most 48) in `ux0:data/twilight-vita/captures/` |
| `--vita-capture-match=on\|off` | `off` | with the digest on, also capture the first frame whose digest is listed in `capture_match.txt` |

In the performance build, or with the matching `-D` option:

| Switch | Build option | Effect |
| --- | --- | --- |
| `--vita-opt-bundle=on\|off` | `TWV_VITA_RENDER_BUNDLE` | the grouped renderer options: compact texture coordinates, resident geometry, the texture upload path |
| `--vita-compact-st`, `--vita-resident-geometry`, `--vita-texture-upload` `=on\|off` | same | one option of the group, overriding the bundle |
| `--vita-submit-observer=on\|off` | same | diagnostic: snapshots each submission's state (not in the bundle) |
| `--vita-memory-pools=legacy\|ram48\|ram64` | same | vitaGL's RAM/CDRAM split: 32/96, 48/80 or 64/64 MiB |
| `--vita-gx-decode=on\|off` | `TWV_VITA_GX_FAST_DECODE` | fast GX register decode and pipeline info reuse (aurora 0003, 0004) |
| `--vita-lazy-vertex-plan=on\|off` | `TWV_VITA_LAZY_VERTEX_PLAN` | deferred CPU vertex-plan setup |
| `--vita-stream-decode=on\|off` | `TWV_VITA_STREAM_DECODE` | attribute-major vertex packing (experimental) |
| `--vita-small-packets=on\|off` | `TWV_VITA_SMALL_PACKET_CACHE` | bounded exact cache for small direct packets |
| `--vita-uncached-staging=on\|off` | `TWV_VITA_UNCACHED_STAGING` | verified staging in uncached RAM |
| `--vita-neon-compare=on\|off` | `TWV_VITA_NEON_COMPARE` | exact NEON comparisons in the geometry cache |
| `--vita-vertex-cull=on\|off` | `TWV_VITA_VERTEX_CULL` | conservative rejection of draws wholly outside the screen |
| `--vita-sparse-spans=on\|off` | `TWV_VITA_SPARSE_SPANS` | compare only the source intervals the indices reference |
| `--vita-shadow-image-skip=on\|off` | `TWV_VITA_SHADOW_IMAGE_SKIP` | skip CPU work for shadow images the renderer cannot draw yet (dusklight 0013); safe with `--vita-gx-thread=on` |
| `--vita-neon-decode=off\|on\|verify` | `TWV_VITA_NEON_DECODE` | NEON conversion of integer positions, normals and texture coordinates in the stream decoder, bit-identical to the scalar loops; `verify` recomputes every vertex with them and counts differences (`gfx_neon_decode_mismatches`). Not measured on the console |
| `--vita-shader-capture=on\|off` | `TWV_VITA_SHADER_SOURCE_CAPTURE` | record every Cg stage the session compiles, for a warm-up bundle |
| `--vita-benchmark=C1-FIGHT` | `TWV_VITA_BENCHMARK` | a scripted 450-frame fight in Faron (`--stage=F_SP108,6,1,0`, fresh start) |

Every selected switch is written to the receipts at start-up (`*_requested`).

## Shader warm-up

Shaders are generated from the game's GX state and compiled on the console by `libshacccg` at first
use, which stalls for up to several seconds. vitaGL keeps every compiled stage in its cache, so a stage
is slow only once. To move that cost to start-up:

1. Run the scenes you play with `--vita-shader-capture=on` (performance VPK). The generated Cg stages
   go to `ux0:data/twilight-vita/shader_sources/`.
2. Pack them: `python3 tools/vita_shader_warmup.py build --sources DIR --output shader_warmup.bin ...`
   (at most 1024 stages and 4 MiB; `inspect` checks a bundle).
3. Copy `shader_warmup.bin` to `ux0:data/twilight-vita/`. The first launch compiles it before the
   first game frame; later launches load the stages from the cache.

Stages outside the bundle still compile when first met; `gfx_shader_play_compiles` and
`gfx_shader_play_slow_compiles` (50 ms or more) count them after Link first appears. The bundle
encodes the game's material configurations: make it on your console for your own use, and do not
share or commit it.

## Comparing renderers

The draw digest hashes content, never handles or addresses: each program's Cg sources, each texture's
size and uploaded bytes and sampler, each draw's state, the vertex bytes the GPU reads and the
indices. Two runs, or two renderers, fed the same draws give the same digest frame by frame.
`python3 tools/vita_gpu_compare.py digests RUN_A/runtime.jsonl RUN_B/runtime.jsonl` lines two runs up
and reports the first frame that differs; `match-list` writes the digests of a run's captures for
`--vita-capture-match`; `pixels CAPTURES_A CAPTURES_B` compares captures with equal digests pixel by
pixel.

## Receipts

`ux0:data/twilight-vita/runtime.jsonl`, one JSON object per line (`event`, `value` or `text`, `ms`).
Buffered lines are written by a low-priority thread on core 2, and drained at a stop. Since the version after
0.9.2 it writes the start-up's lines too: `diag_log_write_us` is this thread's time, not the start's.

- At boot: clocks requested and read, memory, the build's compiled options and every switch.
- Profile windows of 30 frames: frame time mean, maximum, 95th percentile and histogram
  (`prof_frame_*`, `prof_interval_*`), inclusive costs of the game execute, painter, FIFO, shaders,
  present and audio (`prof_*_us`), draws and compiled shader stages (`gfx_*`), shader stages
  prepared by the warm-up and compiled in play (`shader_warmup_*`, `gfx_shader_play_*`).
- Scene probe (performance build): stage, room and whether Link exists, after each FIFO drain.
- Area changes (every build and receipt mode): `area_ready` when the new place is there, with its own
  Link and nothing left to create: the milliseconds and frames since `area_change`, the milliseconds to
  Link alone (`link_ms`), the game's reads of the disc meanwhile (how many, KiB, milliseconds, the
  longest), the compressed files unpacked (how many, KiB read and written, milliseconds, and how many
  of these waiting for the disc) and the shaders compiled or loaded (how many, milliseconds): a first visit
  compiles before it is there. `pending` is not 0 when something was still being created 600 frames
  after Link. A place without Link has no such line. `start_reads`, once: what the start-up read from the
  disc, up to the first place. On the console (15 Dec, 40 changes) Link is there after 1.5 s in the middle,
  and everything after 2.1 to 2.8 s.
- Area changes (every build and receipt mode): `area_change` (stage, room, spawn point, layer), then
  at the frame end `texture_pool` (the GXM texture pool: KiB used, its size, the largest free block,
  free fragments, live textures, ranges waiting for the GPU, allocation failures, missing-texture
  binds, the resident arena), `texture_holders` (who keeps the pool's textures: Aurora's object
  cache, content cache, palette caches, EFB copies, the bound units and all of them, each as
  entries/textures/KiB/textures without storage), `texture_copies` (the EFB copy textures by size),
  `texture_retry` (textures that found no room, made again later: kept, retried, waiting) and
  `memory_system` (the C heap, the kernel's free RAM and CDRAM); the same again 300 frames later,
  tagged `settled`. `texture_release` is the pool before and after the textures nothing drew since
  the change were let go (only when it was more than half full). A pool relief (the pool full)
  writes the same receipts, tagged `relief` with the size asked for and whether it then fitted, at
  most once in 300 frames. `gxm_texture_pool_largest_free` comes with the other pool receipts;
  `tools/vita_memory_report.py` prints them as one table per boot.
- Kernel objects, at each area change (right after `area_change`) and 300 frames later:
  `os_sync_entries` (`change mutex=N cond=N mq=N thread_queues=N thread_data=N`, then
  `settled ...`), the live entries of Dusklight's OS side tables, each a host object with kernel
  objects ([ARCHITECTURE.md](ARCHITECTURE.md), "Kernel objects"); with patch `dusklight/0079` the
  first three stay level from area to area instead of growing by hundreds (rc4 on the console:
  mutex 535-557, cond 1, mq 57-58 at the changes), the two thread tables (patch `0080`) are counted
  only. `os_sync_forget` (`change mode=on calls=N skipped=N erased=N pool_hits=N pool_misses=N
  destroyed=N us=N destroy_us=N`): what releasing entries cost since the previous one of these
  receipts: the `--vita-os-forget` mode, calls, calls skipped without a lock (no table's keys can be
  in the range), entries erased (with `count`: found), new entries given a pooled object or a new
  one (a miss makes kernel objects), objects destroyed because the pool was full, the microseconds
  spent in the calls not skipped (destroys included) and in the destroys alone. On the console
  (rc7, 28 Nov) about 15 µs a call: 6729 calls and 101 ms from boot to the first area, then 4 to
  21 ms per area. (rc4 to rc7 ran 2 to 3 times slower because of the shader compiler's private
  heap, below, not this release.) At the same points one semaphore is made and
  deleted; only when that fails, `os_sync_probe_failure` (`change create 0x8002....`, the kernel's
  error, or `delete` when the deletion failed): the process is running out of kernel objects, and a
  real shader compiler failure from then on turns the compiler off.
- Decode probe (performance build): on one frame in 30, the GX worker's FIFO time split exactly into
  kinds of work (`gfx_decode_probe_*`: BP, XF and CP register decode, static lists, draw parsing,
  pipeline lookup, draw setup, backend draws, the rest); `tools/vita_run_report.py` prints it per run.
- Off-screen draws the renderer drops, per target size (`gfx_offscreen_discard_<w>x<h>`).
- GXM shader compiler ([ARCHITECTURE.md](ARCHITECTURE.md), "Shaders"): `gxm_compiler_heap` at the
  first load and at each reload (before its `shader_compiler_reload`): `newlib malloc` (the
  default, 0.9.0's allocator), `pool` or `newlib and pool, compared` with those words, or with
  `--vita-shader-compiler-heap=MIB` `private <KiB> KiB` (its
  own `SceClibMspace`) or `newlib fallback <why>` when that heap could not be made (why: `block
  0x..` or `base 0x..`, the kernel's error, or `mspace NULL`). Per compile that runs the compiler,
  `shader_compiler_allocs` (its allocations, how many were not 16-byte aligned, NULLs, and the time
  the compiler took: with
  newlib's 8-byte aligned `malloc` the unaligned count is not 0, as in 0.9.0, and that is expected;
  on the private heap it is 0), and `shader_compile_failure` (the first error) when it fails. On
  the console a real compile took about 0.5 s on average with newlib's `malloc` (1.3 s at most)
  and 1.7 to 3.1 s on the 12 MiB private heap (up to 8.8 s), which is why that heap is a test
  option only.
  `shader_compiler_reload` per reload attempt: `N/16 why: ext off, unload 0x.. (stop S, F frees),
  load 0x.., ext E, B bytes freed with the old heap (K of C KiB free)` (K the old heap's free room
  before the reload, C its size; `B bytes left held` when the old module was on newlib's `malloc`) (why:
  `injected internal error`, `pending` or `forced`; F
  the frees the module's own stop made; `(not as at the first load: not used)` after E when the
  extensions came back otherwise); `N/64 heap full: ...` the same for a reload before a compile
  because less than the reserve of the private heap was left (4 MiB, at most the heap less 1 MiB)
  or an allocation on it returned NULL (counted apart, up to 64), and `N/64 heap full: ext off,
  unload 0x.. (stop S, F frees); kept, ext E, tried again before a later compile (K of C KiB free)`
  when its unload failed; or `N/16 why: ext off, unload 0x.. (stop S, F frees); compiler off` when
  the unload of any other reload failed, or `N/16 why, stage: reloads used up; compiler off`. A
  real compiler failure (why: `internal error`, `no program` or `no output`) is never followed by a
  reload (on the console a reload after one aborted the process): `N/16 why, stage: no reload after
  a real failure; stage remembered, compiler kept (K in a row)`, or `...; compiler off (3 in a row)`
  at the third in a row with no program in between, or `...; compiler off (semaphore probe failed
  0x8002....)` once the area-change probe has failed. `shader_compiler_retry` (`vertex compiled`, `fragment
  internal error`...) is the compile run again after a reload for an injected failure; there is
  none after an `allocator NULL`: on newlib's `malloc` it is a real failure (the `no reload` receipt
  above), on the private heap a heap-full reload before the next compile. With the other GXM receipts:
  `gxm_compiler_reloads`, `gxm_compiler_real_failures` (each one's stage remembered, none
  reloaded), `gxm_compiler_retry_successes`, `gxm_compiler_retry_failures`,
  `gxm_compiler_alloc_failures`, `gxm_compiler_unaligned_allocs`, `gxm_compiler_abandoned_bytes`
  (left in the game's heap by reloads on newlib's `malloc`; 0 with the private heap),
  `gxm_compiler_heap_reloads` (the `heap full` ones, not in `gxm_compiler_reloads`),
  `gxm_compiler_heap_peak_bytes` (the private heap's peak in use as the mspace reports it, the
  highest of the session's heaps, out of the heap's size; 0 if none was made), `gxm_compiler_foreign_frees`
  (frees of pointers the allocator never gave, left alone: expected 0), `gxm_compiler_pool_bytes` (what
  the pool holds, when it is used), `gxm_compiler_other_threads` (requests from another thread than the
  one that compiles, which the pool could not take: expected 0), `gxm_shader_wait_notes` (how often "Preparing graphics" was drawn),
  `gxm_compiler_live_bytes`
  and `gxm_compiler_peak_bytes` (usable sizes the compiler holds, now and at most),
  `gxm_compiler_ready`, `gxm_stage_failures_skipped` (stages failed without
  compiling: a source error, a real compiler failure, one that ran short on a fresh private heap,
  any once the compiler is off) and,
  with `fail:N`, `gxm_compiler_injected_failures`. A pipeline variant whose program failed in the
  GXM compiler is tried again later: `gfx_pipeline_retry`, then `gfx_pipeline_failure` or
  `gfx_pipeline_recovered` (each with the pipeline's number). At boot, with the test switches:
  `shader_compiler_reload_requested` (N) or `shader_compiler_fail_requested` (fail:N), and
  `shader_compiler_heap_requested` (MIB).
- GXM GPU timing: GPU busy, latency and idle time, present waits, flip interval and fence waits
  (`gxm_gpu_*`, `gxm_present_*`), and with the split one `gxm_gpu_segment` per scene; the run report
  prints them. Emulator values mean nothing here.
- Stops: `stub_trap` (an unimplemented symbol), `abort`, `terminate`, the end of a timed run.

## Measuring on the console

1. Build the performance VPK. Put one run per line in `sequence.txt` (at most five or six per
   session), each with `--vita-exit-after=` so every run lasts the same time.
2. Keep the scene and the route fixed (`--stage=...`, the player idle or the benchmark fight). Say
   whether the shader cache was cold or warm.
3. Change one thing per run, and repeat the reference run: a difference smaller than twice the
   spread between two reference runs is noise.
4. Summarize with `python3 tools/vita_run_report.py runtime.jsonl`. It counts only steady windows
   (Link present for 10 s, no shader compiled in the window) and prints FPS, ticks per second and the
   inclusive costs per run; `--ledger FILE.csv --version V --commit C` appends one CSV row per run.
5. Post the rows, the commit, the switches and the console model in a performance issue.

## Last check of 0.9.5, 23 Dec 2026

The release itself, on the evening of that day: one launch, nine runs, PS Vita 1000, 75 % render size. Five switches came
after the session below: `--vita-fast-mist`, `--vita-fast-particles`, `--vita-gxm-leaf-instances`, `--vita-gxm-map-palette`
and `--vita-tick-pacing`. The runs compared here make the same tour of the same places, Link standing, then walking:

- all off: the speed-ups that came with 0.9.5 turned off, minimap hidden. It is the same file, so what the
  profile-guided build gains is in it;
- five off: only the five switches above turned off, minimap shown. Run twice, 1.0 FPS apart at most; the mean is given;
- 0.9.5: as it ships, minimap shown. Then once more with the minimap hidden.

FPS standing / walking; the times are ms per frame with 0.9.5, standing (walking in Ordon):

| Place | All off | Five off | 0.9.5 | Main thread | GX worker | GPU |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Ordon village centre (`F_SP103,0,23`) | - / 18.7 | - / 27.1 | - / 30.0 | 28.6 | 23.2 | 26.0 |
| Kakariko (`F_SP109,0,59`) | 23.7 / 27.8 | 27.7 / 28.9 | 30.0 / 30.0 | 29.6 | 25.4 | 26.2 |
| Castle Town (`F_SP116,0,0`) | 26.1 / 26.8 | 29.4 / 29.4 | 30.0 / 30.0 | 24.0 | 14.4 | 24.5 |
| Faron Woods, with enemies (`F_SP108,5,0`) | 12.5 / 15.4 | 25.0 / 28.2 | 30.0 / 30.0 | 26.4 | 20.2 | 30.2 |
| Hyrule Field, with enemies (`F_SP121,3,0`) | 22.1 / 24.9 | 26.8 / 27.5 | 29.7 / 29.9 | 31.7 | 23.6 | 29.0 |
| Hyrule Field, full of grass (`F_SP121,12,0`) | 13.2 / 26.7 | 26.2 / 28.6 | 30.0 / 29.8 | 23.4 | 17.8 | 27.8 |
| Palace of Twilight, entrance (`D_MN08,0,0`) | 12.5 / 12.5 | 17.8 / 17.7 | 28.9 / 29.0 | 32.4 | 29.0 | 26.7 |
| Temple of Time, room 5 (`D_MN06,5,0`) | 8.6 / 13.8 | 29.1 / 29.2 | 30.0 / 30.0 | 24.9 | 26.4 | 14.3 |
| Lakebed Temple, room 8 (`D_MN01,8,0`) | 11.9 / 12.9 | 16.8 / 21.1 | 29.3 / 29.5 | 30.6 | 29.8 | 20.9 |
| Arbiter's Grounds, room 6 (`D_MN10,6,0`) | 19.5 / 25.8 | 21.0 / 26.6 | 29.7 / 29.8 | 24.8 | 29.6 | 11.9 |
| Snowpeak Ruins, room 9 (`D_MN11,9,0`) | 23.9 / 22.7 | 28.5 / 28.6 | 30.0 / 30.0 | 27.9 | 28.9 | 17.0 |

- Ordon seen whole from the middle of the village (`F_SP103,0,0`) is on the tour too: 9.8 / 12.9 with all off. In the other
  runs Link left it for the ranch too soon to measure, so there is no figure for 0.9.5.
- The game keeps its 30 steps a second in all of them. With all off, standing, it ran at 17 in the Temple of Time, 24 in the
  Lakebed Temple, 25 in Faron Woods and the Palace of Twilight, 26.5 in the grass of Hyrule Field.
- Pictures with two steps of the game, seen as a small jump: none in seven of the eleven places, 0.8 to 3.5 % in Hyrule
  Field's fights, the Lakebed Temple, Arbiter's Grounds and the Palace of Twilight. With five off: 2 to 69 %.
- The minimap costs 0.7 FPS at most (Lakebed Temple, standing) and 0.3 to 1.6 ms of the GX worker per frame.
- Draws per frame, five off and 0.9.5, standing: 879 and 364 at the entrance of the Palace of Twilight, 948 and 584 in the
  Lakebed Temple, 880 and 606 in Arbiter's Grounds, 370 and 247 in Faron Woods. Vertices the GX worker decodes: 27,600 and
  1,600 in the grass of Hyrule Field, 15,300 and 2,100 in Faron Woods, 9,700 and 800 in Ordon.
- Area changes: 32.1 s for the twelve places together with all off, 21.1 with 0.9.5, compiles left out. First picture after
  a start: 3.3 s and 2.4.
- Sound: no buffer late with 0.9.5, in any run.
- Comparison run (`verify`, twelve rooms), with the mist, the particles and the minimap's kept picture: no difference in
  any counter.
- A last run, with the play profile's own receipts, walks through 18 rooms (Link's house, the ranch, Faron Woods, the Forest
  Temple's entrance, Hyrule Field, Castle Town and more): 29.3 to 30.0 FPS in each.
- Stops over 120 ms with no shader compiling: none in the tours, one of 148 ms in that walk.

## Console session of 23 Dec 2026

The session before that check, without its five switches. One launch, seven runs, PS Vita 1000, 75 % render size.
Four runs make the same tour of seven places, Link standing,
then walking: the reference twice (0.9.5 with what came with it off), everything on (the nineteen switches,
`--vita-gxm-shared-scales`, `--vita-gxm-texgen=all`, `--vita-gxm-draw-merge`, `--vita-disc-reads=direct`,
`--vita-shader-cache=pack`), and the same in the profile-guided build, the way releases are made. FPS standing / walking; the times
are ms per frame, standing, in the same order:

| Place | Reference | On | Profile-guided | Main thread | GX worker |
| --- | ---: | ---: | ---: | ---: | ---: |
| Ordon village centre (`F_SP103,0,23`) | 16.9 / 16.5 | 26.8 / 26.9 | 28.6 / 28.4 | 53.5, 34.1, 30.2 | 39.7, 27.2, 25.7 |
| Kakariko (`F_SP109,0,59`) | 20.7 / 20.8 | 27.3 / 27.3 | 28.8 / 28.8 | 42.2, 34.0, 30.3 | 37.9, 27.6, 26.1 |
| Faron Woods, with enemies (`F_SP108,5,0`) | 11.6 / 14.4 | 26.4 / 28.5 | 28.4 / 29.0 | 54.4, 32.0, 28.0 | 65.8, 32.2, 30.6 |
| Temple of Time, room 5 (`D_MN06,5,0`) | 8.5 / 12.9 | 28.4 / 28.8 | 29.2 / 29.4 | 45.8, 28.4, 24.7 | 97.6, 27.7, 25.4 |
| Palace of Twilight's entrance (`D_MN08,0,0`) | 12.3 / 12.3 | 17.0 / 17.2 | 19.9 / 20.0 | 57.3, 53.1, 45.4 | 66.4, 45.5, 41.6 |
| Castle Town (`F_SP116,0,0`) | 27.3 / 26.9 | 29.6 / 29.4 | 29.8 / 29.7 | 28.7, 21.4, 18.5 | 18.6, 14.4, 13.6 |
| Hyrule Field, with enemies (`F_SP121,3,0`) | 26.7 / 21.6 | 29.4 / 29.0 | 29.5 / 29.5 | 29.3, 26.4, 23.7 | 25.9, 18.9, 17.4 |

- The two references are 0.8 FPS apart at most. What came with this version was measured together, not one by one.
- The game ran in slow motion in three of these places, and no longer does: 17 steps a second instead of 30 in the
  Temple of Time, 23 in Faron Woods, 25 in the Palace of Twilight.
- Area changes: 14.4 s for the seven places together instead of 23.0 (14.0 with the profile-guided build), compiles left
  out. First picture after a start: 2.35 s instead of 3.4.
- Sound: no buffer late any more; before, 22 % in Hyrule Field's fights and 5 % in Castle Town. The mixer needs 0.51 ms
  instead of 1.1 for each 1.67 ms of sound with 44 voices.
- Comparison run (`verify`, twelve rooms): no difference in any counter.
- The minimap was hidden in these runs. With it: 1 to 2 FPS less in the villages, 3.5 in Faron Woods and 1 in the Palace of Twilight, standing or walking
  whichever is worse; no difference in the other three. That was before `--vita-gxm-map-palette`.

## Bench of crowded places

The table in NUMBERS.md comes from six runs in one console session, about 10 minutes, hands off: six
crowded places started with `--stage`, each idle for a while and then walking a fixed route
(`--vita-input-script`, `tools/input_scripts/`), with `--vita-receipts=full`. The shader stages of
those runs are prepared at start-up from a warm-up bundle made beforehand in the emulator, so the
console measures frames, not compiles.

`python3 tools/vita_bench_report.py runtime.jsonl` prints, per place and phase (idle, walk), FPS,
ticks per second, main-thread, GX worker and GPU time per frame and which of them is the limit;
`--actors` and `--painter` rank actor types and painter parts by time. Two sessions so far: b1 (the
play profile) and b2 (b1 plus the fast actor paths and the texture pool fix); b2 gained 19 % in Castle
Town and 5 % in Ordon village centre, the other places stayed within noise. The next targets are the
actor types at the top of the ranking (fish in Ordon, the crowd in Castle Town, some enemies), all
with exact fast paths that leave the game's behavior unchanged.

# Architecture

The port builds [Dusklight](https://github.com/TwilitRealm/dusklight) for the PS Vita. Dusklight is the
zeldaret/tp decompilation turned into a native program on top of
[Aurora](https://github.com/encounter/aurora), a reimplementation of the GameCube SDK (GX, VI, PAD, OS,
DVD, CARD), and [Borealis](https://github.com/encounter/borealis) (logging, files, settings).

```
 game + JSystem + Z2AudioLib   decompiled game code, built as is (int-sized enums)
 src/dusk                      Dusklight's platform layer: settings, the software DSP mixer, frame
                               pacing; RmlUi/ImGui menus, mods and networking compiled out
 Borealis                      log, io, data, cli, task; net reports "unavailable"
 Aurora                        OS, VI, PAD, SI, CARD, THP, DVD; GX frontend -> FIFO -> command processor
 platform/vita/gfx_vgl         Aurora's gfx contract on vitaGL (GXM): Cg shaders, vertices, textures
 platform/vita/gfx_gxm         the same contract straight on SceGxm (the play profile's renderer)
 platform/vita                 entry point, clocks, receipts, audio output, input defaults, run control
 VitaSDK, vitaGL, SDL3         system libraries, the GL layer over GXM, SDL's Vita input and events
```

## Rules

- **Behavior comes from the decompilation.** Game code (`src/d`, `src/f_*`, `src/m_Do`,
  `libs/JSystem`, Z2AudioLib) is built from Dusklight unchanged except for the patches in
  `patches/dusklight/`. Each patch starts with what it changes and why it cannot change what the game
  does, or names the switch that turns it on.
- **Upstream stays upstream.** Dusklight (with Aurora and Borealis as its submodules) is a pinned
  submodule; the other sources, vitaGL included, are archives pinned by SHA-256 in `deps.lock`.
  `tools/vita_build.sh` applies `patches/` to a mirror of the tree, never to the submodules.
- **Missing pieces fail visibly.** The link runs twice: a probe link that allows unresolved symbols,
  then `tools/gen_stubs.py` turns every one into a named trap stub, and the final link is strict.
  Reaching a stub stops the game and writes the symbol to the receipts; `link_report.txt` lists them.
- **Optional paths are switches.** Every renderer optimization that is not yet proven on the console
  is compiled behind a build option and selected at start-up, off by default, and reported in the
  receipts ([PERFORMANCE.md](PERFORMANCE.md)).
- **No game data in the repository.** Everyone supplies their own disc image and shader compiler.

## Repository layout

| Path | Content |
| --- | --- |
| `platform/vita/` | entry point (`main_vita.cpp`), `runtime/` (receipts, clocks, run control, GX thread, probes), `gfx_vgl/` (renderer and its vitaGL backend), `gfx_gxm/` (GXM backend), `audio/`, `aurora/` (Aurora's application glue, frame overlap, save safety), `disc/` (disc reader), `ui/` (start-up screens, PlayStation button glyphs drawn in code), `touch.cpp` (front touch), `benchmark/` (opt-in fixture), `compat/`, `probes/` |
| `patches/<module>/` | diffs applied to the build mirror: `dusklight`, `aurora`, `borealis`, `deps/<name>` |
| `cmake/` | upstream file lists, dependencies, vitaGL, platform libraries, the VPK link |
| `tools/` | build scripts, dependency fetcher, stub generator, enum-ABI audit, receipt reports, test fixtures, charts |
| `tests/` | host tests; `tests/fixtures/baseline/` holds frozen earlier versions of this port's own files that some tests compare against |

Some files are shared with the port's Nintendo 3DS counterpart (the disc reader, Aurora glue, the null
gfx, the receipt format) and keep the same paths.

## Enum ABI

`arm-vita-eabi` uses short enums by default (an enum whose values fit in a byte is one byte). The
decompilation assumes int-sized enums, as on the GameCube, and lays such types over file data, so
everything built from source here uses `-fno-short-enums`. Only the platform files that include the
VitaSDK headers keep the toolchain default, because the prebuilt SDK libraries (newlib, libstdc++,
SDL3, the psp2 stubs) use it. Rules:

1. No enum-typed value crosses that boundary: the interfaces between the two sides use plain integers.
2. SDK out-parameters are word-sized buffers or structs of pinned size, checked with
   `static_assert` (a data abort on a Vita 1000 came from breaking this).
3. `tools/enum_abi_audit.py` runs on every build and reports struct layout differences in the SDL3 and
   libstdc++ headers, and which sources touch them.

## Memory

The newlib heap is 160 MiB (`_newlib_heap_size_user`, `main_vita.cpp`); GPU memory comes from vitaGL's
own pools, split between RAM and CDRAM by `--vita-memory-pools` (the GXM backend has its own; the
shader compiler allocates from newlib's heap, as in 0.9.0: "Shaders" below). The game's heaps are bounded for a
handheld (patch `dusklight/0009`): 64 MiB MEM1 and 16 MiB ARAM, twice the original archive and J2D
heaps and six times the original game heap, instead of Dusklight's desktop reserves. These are initial
capacities, not a validated full-game budget.

**Kernel objects: the OS side tables.** Dusklight runs the game's `OSMutex`, `OSCond` and
`OSMessageQueue` on host objects kept in side tables keyed by the guest object's address
(`src/dusk/OSMutex.cpp`, `src/dusk/stubs.cpp`). On the Vita each of those host mutexes and condition
variables is a pthread object holding a kernel semaphore, and upstream never erases the tables.
Heaps (one per actor) and DVD files are made again at new addresses at every area change, so the
semaphores piled up: on a PS Vita 1000, 399 made and 2 deleted after three area changes, every other
kind of kernel object flat. Around the 24th area change the process could make no more kernel
objects, and the shader compiler was the first to fail (the grey areas of 0.9.0; "Shaders" below).
Patch `dusklight/0079` erases the entries when the guest memory that holds them is released:
`JKRHeap`'s destructor (the heap's memory and its own mutex, at the end of every heap type's destroy
path), `JKRHeap::freeAll` (the heap's memory, under the heap's own lock, which lies outside it), and
the objects made and deleted again and again in long-lived heaps: `JKRDvdFile`, and the decompression,
ARAM transfer and ARAM stream commands. Each call comes after the guest objects are dead (the game
uses neither a destroyed heap nor anything in it, and each command is deleted after its answer was
received), so no thread is inside an OS call on an erased entry; an object made again at that address
gets a new entry on first use, as before. The `freeAll` call normally erases nothing (the heaps inside
are destroyed first and erase their own; no other object with an OS sync member is known to live in a
heap that is reset this way); it stays as a cheap safety net. Cost: these calls run at every heap
destroy and `freeAll`, Link's animation heaps among them, so each table keeps its keys sorted beside
its map (`src/dusk/os_side_table.hpp`): a table whose lowest and highest key cannot meet the range is
skipped without its lock, the others are searched by binary search. The host objects of erased
entries go to a pool per table (256 each) and are given to the next new entries: before patch 0079
an object made again at a reused address reused its entry, so heaps, files and JKernel commands made
again at every area load did not make and delete kernel objects each time, and with the pool they
mostly do not either. Only a mutex unlocked with no waiter and condition variables with no waiter
can be pooled, which holds because their guest objects are dead. What the pool cannot keep is
destroyed after the table's lock is released, since every allocation's `OSLockMutex` waits on that
lock. On the console the release costs about 15 µs a call (rc7, 28 Nov: 6729 calls, 101 ms in all
from boot to the first area, then 4 to 21 ms per area). The first version walked every node of the
three maps (about 600) and destroyed under their locks; that was costly too (on a PC 1.3 to 1.6 µs a
call against 61 to 78 ns for the search and 9 to 11 ns for a skip), but the 2 to 3 times slower game
of rc4 to rc7 came from the shader compiler's private heap ("Shaders" below). The test switch
`--vita-os-forget=on|count|off` compares the release's cost on the console without a rebuild
("count" finds the entries but erases none, so the tables grow as before; "off" does nothing). Every area change
writes the tables' sizes, what releasing entries cost (calls, erases, pool hits and misses,
destroys, time), and checks that the process can still make a semaphore
([PERFORMANCE.md](PERFORMANCE.md), "Receipts").

Known gaps, slower leaks, counted but not cleaned: `src/dusk/OSThread.cpp` keeps two more tables, a
condition variable per thread queue (`OSSleepThread`, `OSWakeupThread`) and the native thread data
per `OSThread` (a thread, a mutex, a condition variable). They grow only with threads made and ended,
which this game does rarely; patch `dusklight/0080` counts them in the same receipt and erases one
entry where that is plainly safe: in `OSJoinThread`, after the native join, the joined thread's join
queue (made when `OSExitThread` woke it). The thread data is erased by upstream on join only, so a
detached thread's stays. And an object that Dusklight's `fallback_alloc` places in newlib memory
(a JKR heap was full) is never covered by a heap's range; only the destructors above release its
entries. The alternative, should a call point ever prove unsafe or these leaks matter, is to drop
the host objects altogether and run the GameCube algorithms under one OS lock with thread sleep and
wake-up, which needs no table per object.

## Threads

- **Core 0:** the game thread: game logic and J3D building GX commands. Without the play profile
  (Inline mode, patch `aurora/0001`) it also runs Aurora's GX processing and every renderer call.
- **Core 1:** with `--vita-gx-thread=on` (patch `aurora/0007`, on with the play profile, so on in a
  normal launch), a worker processes the GX FIFO and so runs every draw. The game still waits for it at the end of its drawing (GXDrawDone), so only J3D's
  command building overlaps the GX work. The game's steps have fixed times, 30 a second, at most two for
  one picture (patch `dusklight/0015`); with `--vita-tick-pacing=on` (on with the play profile) the loop then
  waits for the next step's time, so that the next pictures make up for a late one (`dusklight/0110`).
- **Core 2:** the audio worker (SceAudioOut) and the receipt writer.

Only one thread uses vitaGL at a time: textures, EFB copies and draws are made inside FIFO processing;
the game thread reaches the renderer only between frames.

## Rendering

The renderer (`platform/vita/gfx_vgl`) implements the contract Aurora's GX unit tests use: the GX
frontend, FIFO, command processor and register state run unchanged and hand finished draws to it.

- **Shaders:** Cg programs generated from the GX TEV and vertex state, compiled on the console by
  `libshacccg` and cached; an optional warm-up bundle moves first-use compilation to start-up.
- **Vertices:** transforms, lighting and ordinary texgen run in the vertex shader (with
  `--vita-gxm-texgen=all` every texgen but emboss and a few rare forms; the CPU computes the others
  vertex by vertex). The CPU decodes the
  GX attributes (big-endian, indexed per attribute, fixed point) into vertex buffers and caches the
  result in a bounded cache that compares the source bytes before reuse. With
  `--vita-static-geometry=on`, lists and arrays that the game provably did not change skip that
  comparison (patches `aurora/0006`, `dusklight/0014`).
- **Textures:** converted from GX formats and uploaded through vitaGL, with a conversion cache.
- **Backend table:** `gpu_backend.h` lists one backend's entry points; `gpu_dispatch.cpp` exports the
  `twv_vgl_*` functions the rest of the renderer calls and forwards them to the backend chosen at
  start-up. `gpu_api.cpp` is the vitaGL backend; `gpu_common.cpp` holds the receipts every backend
  writes. A per-frame draw digest (`draw_digest.hpp`) hashes what crosses that interface by content,
  so two backends or two runs can be compared frame by frame.
- **Not done yet:** off-screen passes and EFB copies (shadows, water, heat haze) and some
  indirect-texture effects. One copy can be made (`--vita-gxm-screen-copy`, `screen_copy.hpp`): the
  picture the game shows in place of the scene behind a menu and at some area changes. The game also
  copies the screen several times in each frame of play, so its code announces this one with a debug
  marker (patch `dusklight/0102`); the GXM backend then ends the scene, has the GPU halve the picture
  into a texture, and opens a second scene on the same surfaces. `--vita-shadow-image-skip` skips the CPU work of the shadow images the
  renderer cannot draw. The map screens and the minimap are the exception: `map_pass.cpp` draws
  their flat-colour pass on the CPU (`map_raster.hpp`), keeps the 8-bit copy and turns it into the
  texture the screen shows at the palette conversion.
- **The minimap (the settings page can hide it):** its outline and rooms stay the same while Link walks
  in a place, so the game's map code (patch `dusklight/0090`) writes down every value that part
  depends on (`runtime/map_key.hpp`) and, when they are the previous pass's, sends a debug marker
  instead of the path. The renderer starts from the picture it kept at that point (`map_cache.hpp`)
  and draws the doors, icons and cursors that follow. `tests/map_key_test.cpp` runs that map code
  against a full redraw, and checks that leaving a group of values out of the key gives a wrong picture;
  `tests/map_pass_test.cpp` runs the renderer's side.

### GXM backend

The play profile, so a normal launch, uses it; `--vita-profile=off` goes back to vitaGL.
`--vita-gpu=gxm` selects `platform/vita/gfx_gxm/gxm_backend.cpp`, which implements the same backend
table directly on SceGxm; everything above it (Aurora, the caches, the digest, the receipts) is
unchanged. It was built in three steps: G0 the backend table and digest, G1 the backend, G2 the
switches below.

- **Display and memory:** three 960x544 display buffers; textures in a CDRAM pool, vertices and
  indices in an uncached ring of three frame slots. Memory is reused only after the GPU's fragment
  notification for the frame that last used it; in play `sceGxmFinish` is called only
  for the copy of the screen of `--vita-gxm-screen-copy`, once per opening of a menu.
- **Shaders:** the same generated Cg, compiled with the console's own `libshacccg` and vitaGL's
  settings, cached as GXP files in `ux0:data/twilight-vita/gxp_cache/` (keyed by source, options and
  compiler, checked with `sceGxmProgramCheck` before use). The warm-up bundle fills the same cache. With
  `--vita-shader-cache=pack` they are in one file as well, read at the start (`gfx_gxm/gxm_stage_pack.hpp`).
  The compiler allocates with newlib's `malloc` and `free`, exactly as 0.9.0 (8-byte aligned, no
  header), 10,000 to 216,000 allocations per compile (in the middle 84,000 for a vertex shader and
  33,000 for a fragment shader); a real compile takes about 0.5 s on average with
  it on the console (1.3 s at most), and 0.9.0 compiled 183 and 252 stages from a cold cache at full
  speed. Release candidates 3 to 7 of 0.9.1 gave the compiler a 12 MiB `SceClibMspace` of its own,
  16-byte aligned, for two causes that proved wrong (the failures below came from the kernel
  objects; an earlier build's slowdown came from `memalign` on the game's heap). Measured on the
  console, every compile took 3 to 6 times longer on it, worse as it filled: 1.7 to 3.1 s on
  average, up to 8.8 s, a 44 s frame on a cold cache, and the game ran 2 to 3 times slower. That
  heap is a test option now, `--vita-shader-compiler-heap=MIB`: an mspace of MIB MiB in one block
  of main memory, made at each load of the module. The compiler keeps about 30 KB per compile
  (5.5 MB after 183) and needs about 2.7 MB more while one runs, so when less than the reserve is
  left on that heap the module is unloaded and loaded again before the next compile ("heap full"),
  with a new heap; those reloads have a cap of their own (64), and one whose unload fails keeps the
  module and its heap in use and tries again before a later compile. An allocation that returns
  NULL on that heap is a full heap, not a broken compiler: the compile is not run again at once, a
  heap-full reload comes before the next compile, and a stage that ran short on a fresh heap (no
  compile completed on it) cannot fit, so it is not compiled again in the session. If the block or
  the mspace cannot be made, that module allocates from newlib's `malloc`. With the play profile
  (`--vita-shader-compiler-heap=pool`) the compiler gets a pool made for its many small blocks
  (`gfx_gxm/gxm_compiler_pool.hpp`): a list per size, no lock, its chunks kept from one compile to the
  next; `verify` compiles every stage with both, times them and compares the two programs. The first
  visit to an area compiles most of its stages in one frame (53 of them, 24.7 s, outside Link's house
  on the console): past one second a line at the bottom of the picture on the display says so
  (`ui/wait_note.hpp`), until the next frame replaces it. A compile that fails inside the compiler for real (no
  output, an internal error or any error at line 0, no program without a source error; not an
  allocation that returned NULL) is never followed by a reload: on the console such failures
  ("fatal internal error" on a compile after minutes of play, then on every compile) came from a
  process that had run out of kernel objects ("Kernel objects" under Memory), and loading the
  module again then aborted the process in the module's own start (its `sceKernelCreateLwMutex`
  failed). That stage is not compiled again in the session, and the compiler stays on: that it
  stays broken was seen only in a process out of kernel objects, and one internal error on one
  shader, or a limit reported at line 0, must not grey every later stage. It goes off for the
  session at the third real failure in a row (no compile gave a program in between), or at a real
  failure once the area-change semaphore probe has failed. A failure injected with
  `--vita-shader-compiler-reload=fail:N` (test only) still unloads and loads the module again,
  with its extensions and allocator set again, and that compile runs once more (if that one fails
  for real, it counts as a real failure); after any unload a private heap is destroyed, with
  whatever the old module still held, and a new one is made for the new module. A reload whose
  extensions come back otherwise than at the first load counts as a failed load, so no stage is
  compiled or cached without them. On newlib's `malloc` an allocation that returned NULL is a real
  failure (the game's heap is exhausted, and loading the module again there risks the same abort):
  no reload, the stage remembered, and it counts toward the three in a row. At most 16
  failure reloads per process (on newlib's `malloc` each leaves the old module's memory unreturned); past them,
  or when the unload of a failure reload fails (the module and its heap stay), the compiler is off
  for the session. A stage with a source error, a real compiler failure, one that cannot fit in a
  fresh heap, or any once the compiler is off, is not compiled again in the session; any other failed
  stage is kept nowhere. A pipeline whose program failed in the compiler asks again 30 frames later,
  then twice as long each time up to 1920 frames (failures of one frame spread 3 frames apart), so
  its surfaces come back without a restart; one with a source error, or on the vitaGL backend, is
  tried once, as before. The game stands still while a stage compiles. With `--vita-shader-wait=entry`
  or `never` a thread of its own compiles the stages met in play, or all of them (`gxm_background.hpp`).
  A draw without its program takes the same material's program for another number of lights when there
  is one, and is left out when there is none (`program_retry.hpp`).
- **Programs, textures, state:** the shader patcher builds a vertex program per vertex layout and a
  fragment program per blend state. Textures are RGBA8, but for the map pictures: those stay 8 bits per
  pixel with their list of colours, which the GPU reads (`--vita-gxm-map-palette`). A texture a frame in
  flight may read is never rewritten in place. Clears are drawn as rectangles that honour GX's colour mask.
- **Texture pool:** 32 MiB of CDRAM, first fit. A texture gets its storage when it is first drawn and
  Aurora's caches keep it until 600 frames unused (plus an 8 MiB cache by content). When the pool is
  full, the textures not drawn in the last two frames go and the allocation is tried again (patch
  `aurora/0010`, at most once a frame); a texture that still finds no room is drawn as the missing
  texture and made again later, 30 frames at first, then up to 240 (`aurora/0029`). EFB copy
  textures get no storage until something writes them. A few frames after an area change, with the
  pool more than half full, the textures nothing drew since then go (`aurora/0030`). Every area
  change writes the pool's state to the receipts ([PERFORMANCE.md](PERFORMANCE.md), "Receipts").
- **G2 switches:** resident geometry (`--vita-gxm-resident`) keeps certified geometry and static-list
  indices in a GPU arena; packed formats (`--vita-gxm-compact`) keep 8- and 16-bit integer attributes,
  scaled exactly in the vertex shader (by constants in its text, or with `--vita-gxm-shared-scales` by a
  uniform, so that materials which differ only by a scale share a shader); with `--vita-gxm-light-loop` the
  lights are rows of one table that the vertex shader goes through in a loop, so that one shader serves any
  number of them; native primitives (`--vita-gxm-primitives`, patch
  `aurora/0008`) draw quads, strips and fans without index lists; with `--vita-gxm-leaf-instances` grass
  and flowers are instanced draws, one leaf in the usual vertex stream and a matrix and a colour for
  each leaf in a second one (a GX command of its own, patch `aurora/0041`; the game's side is `dusklight/0107`).
- **Checks:** in the emulator, GXM and vitaGL runs of the house, Ordon and the Faron fight give equal
  draw digests frame by frame and identical pixels on the compared captures. If the backend cannot
  start, the run writes `gfx_init_failure` (after the backend's own `gxm_error`) and exits.
- **Known limits:** on the console the scissor works per tile, so a scissor smaller than the viewport
  may spill into a tile; the pool and ring sizes are first estimates.

## Audio

Dusklight emulates the GameCube DSP in software at 48 kHz. Its output goes to SceAudioOut through a
worker thread that owns the port (patch `dusklight/0003`, `platform/vita/audio`) instead of an SDL
audio stream, so the audio thread's core, priority and suspend behavior belong to the port. What the
game renders is unchanged; surround modes render stereo.

The sound thread renders 80 samples at a time and holds the game's sound lock (`JASCriticalSection`)
for each of these subframes; the game's thread takes the same lock to start or stop a sound. With
`--vita-fast-sound-mix=on` the mixer's loops work on four values or four voices at once
(`platform/vita/audio/fast_mix.hpp`, patch `dusklight/0099`: the same samples, bit for bit), and no
subframe starts while the game's thread is in its sound step (patch `dusklight/0100`).

## Saves

The game writes its memory card through Aurora's GCI-folder card. Two weak hooks in that card
(patch `aurora/0011`) call `platform/vita/aurora/save_safety.cpp`; nothing there can fail or change a
card operation, and every error ends in a receipt.

- **Before each change** to a save, the previous file is copied to `<card>/backup/<name>.<1..3>.gci`
  (three rolling copies).
- **At boot, before the card is mounted**, every save is checked. A broken one is restored from its
  newest valid copy, and a save lost halfway through a rename is put back when that is unambiguous;
  anything else is only reported. The broken file is kept, never deleted.
- **Import** (`--vita-import-saves=auto|off`, default `auto`): when the card has no save of its own,
  `.gci` files from `ux0:data/twilight-vita/import/` are copied in, then the save of another
  Dusklight-based Vita build in `ux0:data/TwilitRealm/Dusklight/<region>/Card A`, for the same disc
  region only. Files are copied, read back and compared, then renamed into place; the source files
  are only read.

`tools/save_safety_tests.sh` (run by `tools/host_tests.sh`) runs this code on real folders and drives
Aurora's own card code through the CARD API the game uses, with and without the hooks: what the game
reads back must be the same.

## Disc, language and buttons

At start-up, before the game, `disc/disc_locate.cpp` looks for the disc image: `backend.isoPath` in
Dusklight's `config.json`, then `ux0:data/twilight-vita/game.iso`, then any image in that folder,
then the same in `ux0:data/dusklight/`. The first supported Twilight Princess GameCube disc
(GZ2E01, GZ2P01 or GZ2J01, disc 0 revision 0, as Dusklight accepts them) wins. `disc/disc_image.hpp`
reads ISO/GCM, CISO (block map, no compression) and GCZ (zlib blocks, Adler-32 checked) in place;
RVZ, WIA, WBFS, NFS, TGC, PSP CSO and NKit are recognised and named, not read. Then the chosen
image's disc header and file table are read through its container: an image that ends before its
last file (a copy that stopped early) is refused. Every problem has its own start-up screen
(`runtime/startup_check.hpp`).

The region comes from the disc header (it picks the save folder `EUR`, `USA` or `JAP`).
`runtime/player_settings.hpp` picks the language: `--vita-language=` in `args.txt`, then
`game.language` in `config.json`, then the Vita's system language, fitted to the disc (Europe:
English, German, French, Spanish, Italian; USA: English; Japan: Japanese; Portuguese maps to
Spanish). The confirm button follows `--vita-confirm=`, then `vita.confirmButton`, then the Vita's
Enter button: with Circle, A is on Circle and B on Cross, and the PlayStation prompts follow. A
language from the console is passed as a `--cvar` and never written to `config.json`.

While a place loads, the game's thread draws at 30 frames per second and waits for the loading thread,
which reads the place's files and unpacks them. Aurora reads the image through SDL and the C library's
stdio, 1 KiB at a time; with `--vita-disc-reads=direct` `disc/disc_file.cpp` reads it with the system's own
calls instead. `--vita-fast-unpack` replaces the unpacking loop (`runtime/fast_unpack.hpp`).

## Settings page

Two fingers held still on the rear touch pad for a second, or three fingers on the screen, open it
(other fingers resting on the rear pad are ignored); no game button does, since the game never reads
the rear pad. The
page pauses the game the way a lost window focus does (no ticks, no draws, audio paused, the game
clock stopped), takes no pad input from the game, and is drawn by the CPU into its own buffer with
the start-up screens' font, over the game's last frame. Game settings (prompts, confirm button,
language, gyro, camera) go through Dusklight's own config system to `config.json`; the port's
(preset, render size, performance, FPS counter, how the page opens) go to
`ux0:data/twilight-vita/vita_settings.json`, only the values that differ from the defaults, written
to a temporary file and renamed. An option typed in `args.txt` wins over both; a `sequence.txt` run
does not use `vita_settings.json`, and a change made on the page during one keeps the file's other
choices. Logic and drawing are host-tested (`tests/settings_page_test.cpp`).

## Files

- `ux0:data/twilight-vita/`: your disc image (`game.iso` or any `.iso`, `.ciso`, `.gcz`),
  `args.txt`, `sequence.txt`, `shader_warmup.bin`, `vita_settings.json`, `runtime.jsonl`, `import/`
  (saves to copy in), and Dusklight's user directory (`--user-dir`).
- `ux0:data/dusklight/`: searched for a disc image too, read in place.
- `ux0:data/TwilitRealm/Dusklight/`: Dusklight's logs and caches.
- `ur0:data/libshacccg.suprx`: the shader compiler, extracted on your own console.
- The disc reader (`platform/vita/disc/gcm_nod.cpp`) implements the part of the nod API that Aurora
  and Borealis call, over `disc/disc_image.hpp`. The VPK carries no Dusklight resource files.

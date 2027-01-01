# Numbers (on a real PS Vita 1000)

0.9.5 (console, 23 Dec): eleven heavy places in one session, drawn at 75 %. FPS with Link standing
still / walking a scripted route. "Before" is the same build with what is new turned off and the
minimap hidden, 0.9.5 is as it ships, minimap shown:

| Place | Before | 0.9.5 |
| --- | ---: | ---: |
| Ordon village centre (`F_SP103,0,23`), walking | 18.7 | **30.0** |
| Kakariko (`F_SP109,0,59`) | 23.7 / 27.8 | **30.0 / 30.0** |
| Castle Town (`F_SP116,0,0`) | 26.1 / 26.8 | **30.0 / 30.0** |
| Faron Woods, with enemies (`F_SP108,5,0`) | 12.5 / 15.4 | **30.0 / 30.0** |
| Hyrule Field, with enemies (`F_SP121,3,0`) | 22.1 / 24.9 | **29.7 / 29.9** |
| Hyrule Field, full of grass (`F_SP121,12,0`) | 13.2 / 26.7 | **30.0 / 29.8** |
| Palace of Twilight, entrance (`D_MN08,0,0`) | 12.5 / 12.5 | **28.9 / 29.0** |
| Temple of Time, room 5 (`D_MN06,5,0`) | 8.6 / 13.8 | **30.0 / 30.0** |
| Lakebed Temple, room 8 (`D_MN01,8,0`) | 11.9 / 12.9 | **29.3 / 29.5** |
| Arbiter's Grounds, room 6 (`D_MN10,6,0`) | 19.5 / 25.8 | **29.7 / 29.8** |
| Snowpeak Ruins, room 9 (`D_MN11,9,0`) | 23.9 / 22.7 | **30.0 / 30.0** |

The minimap costs 0.7 FPS at most in these places. The rest of that session, with what limits each place, is in
[docs/PERFORMANCE.md](PERFORMANCE.md), "Last check of 0.9.5, 23 Dec 2026".

Earlier versions (console, 5, 10 and 11 Nov): six of the busiest places in the game, each loaded
with `--stage`, drawn at 75 % with the default play profile. FPS standing still / walking:

| Place | 5 Nov | 10 Nov | 11 Nov | What held it back |
| --- | ---: | ---: | ---: | --- |
| Ordon, outside Link's house (`F_SP103,1,3,-1`) | 28.5 / 27.4 | 28.8 (run average) | 29.5 / 28.7 | GX worker |
| Hyrule Field bridge (`F_SP121,0,4,-1`) | 18.3 / 19.7 | 28.1 / 28.2 | **29.1 / 29.1** | main thread |
| Castle Town, twilight (`F_SP116,0,0,-1`) | 21.1 / 18.9 | not run | **27.0 / 25.5** | main thread |
| Faron fight (`F_SP108,6,1,0`), run average | 11.7 | 14.5 | 14.6 | main thread and GX worker |
| Kakariko, twilight (`F_SP109,0,59,-1`) | 12.2 / 12.9 | 14.0 / 14.9 | 14.9 / 16.8 | GX worker and main thread |
| Ordon village centre (`F_SP103,0,23,-1`) | 11.9 / 12.4 | 13.3 / 14.0 | 13.6 / 14.6 (10 Nov, evening) | GX worker and main thread |

The 11 Nov column was measured with the pad values taken from SDL's events, a default since
13 Nov. In free play on 12 Nov the village read between 11 and 18 FPS, and 9 to 10 in its
widest view: the bench camera in the village centre is not the worst one.

The heaviest places, console session of 13 Nov, at normal game speed, with the speed settings
0.9.0 ships (the seven defaults of that day):

| Place | FPS | Game speed | Late sound buffers |
| --- | ---: | ---: | ---: |
| Snowpeak Ruins, room 9 (`D_MN11`) | 19.3 | 100 % | 0 |
| Kakariko, twilight (`F_SP109,0,59,-1`) | 17.6 standing / 18.8 walking | 100 % | 0 |
| Ordon village centre (`F_SP103,0,23,-1`) | 14.0 standing / 15.9 walking | 94 to 98 % | 0 |
| Hyrule Field, the enemy areas (rooms 1, 7, 10, 13) | 14.5 | 82 % | 26 % |
| Palace of Twilight, entrance (`D_MN08`) | 13.7 | 90 % | 0.2 % |
| Ordon village, its widest view | 9.9 | 66 % | 0 |

That session ran on a build made just before this version's settings page and HUD work, with a
prepared shader set, which a release doesn't ship (a first visit compiles its shaders). In every
one of these places the main thread is the limit.

0.9.2 (console, 15 Dec): Ordon village centre 14.6 standing / 17.2 walking, Kakariko 19.1 / 20.5,
against 14.0 / 16.0 and 17.8 / 19.2 on the same build with the new speed-up off (each reference
run twice).

What changed on 10 Nov, all exact and on by default: the GX worker (the thread that turns the game's
GX commands into GXM draws) no longer checks again a pipeline that didn't change, no longer receives
the minimap the renderer couldn't draw yet, and writes uniforms straight into GPU memory; the game's
matrix products, weight envelopes, actor searches, hair and random numbers have faster paths with
the same results bit for bit. Hyrule Field was measured with only the GX worker part on, Kakariko
without the direct uniforms; both are on now. Part of the field's gain came from not sending the
minimap. 0.9.5 draws it, its outline and rooms only when they change.

With Speed-ups set to Performance (settings page), Ordon village centre ran at 14.1 / 16.0 FPS,
against 12.6 / 13.2 with the same GX worker speed-ups and Original.

The game ticks at a fixed 30 Hz (two ticks per frame at most), so it keeps its real speed down to
15 FPS. At 75 % the GPU takes 10 to 30 ms per frame, of the 33 it has at 30 FPS: it is the limit in Faron
Woods and in the grass of Hyrule Field. Elsewhere it's the main thread (the game's actors and its
painter) or the GX worker. How these runs are done:
[docs/PERFORMANCE.md](PERFORMANCE.md), "Bench of crowded places". A pair is the bench report's
figure for each phase of the scripted route (`tools/vita_bench_report.py`); a single figure is the
run average over steady windows (`tools/vita_run_report.py`), which is what
[docs/benchmarks.csv](benchmarks.csv) holds.

The Faron line was wrong here until 14 Nov. Its run leaves Faron Woods after about eight timing
windows and plays the rest in the Forest Temple (`D_MN05` room 22), and the pair shown for it
on 11 Nov (22.2 / 20.4) was the temple's part; the 5 Nov pair (18.3 / 14.5) was read the same way. In Faron Woods itself the fight ran at
about 14.5 FPS on 10 and 11 Nov; the temple part measured about 20.

![The bench places on the console, 28 Oct to 10 Nov](img/bench.svg)

Older runs, build g2c at 444 MHz, FPS:

| Scene | vitaGL | GXM + G2 |
| --- | ---: | ---: |
| Link's house | 20.2 | 19.4 |
| Ordon, outside Link's house | 22.9 | 27.2 |
| Faron fight | 11.7 | 14.0 |

GXM + G2 is the native renderer (`--vita-gpu=gxm`, the default now) with resident geometry, packed
vertex formats and native primitives. For scale: build v61 (one core, stock clocks) did 6.3 FPS in
the house and 7.4 outside, on 22 Oct.

Every number here comes from the console itself, averaged over steady stretches (Link on screen for
10 s, no shader compiling; `tools/vita_run_report.py`). The emulator is only for checking that things
look right, never for speed. All the runs are in [docs/benchmarks.csv](benchmarks.csv), and
`python3 tools/charts.py` redraws the charts from it.

![PS Vita frame rate, build by build](img/progress.svg)

Link's house turned out to be GPU-bound at full resolution, which is why the default is 75 % now.
Where the GX worker's time went in the house on g2c:

![Where the GX worker's time goes in Link's house](img/frame.svg)

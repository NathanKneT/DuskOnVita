# What works (0.9.5)

| Area | State | Notes |
| --- | --- | --- |
| Title screen, new game, the opening in Ordon | ✅ | played on the console (28 Oct, title and file select around 21 FPS then); Ordon village at 30 FPS (23 Dec) |
| Saves | ✅ | saving and the rolling backups work on the console; the repair check at boot and save import ([docs/ARCHITECTURE.md](ARCHITECTURE.md), "Saves") are checked in the emulator and host tests |
| Link's house, Ordon, the Faron fight | ✅ | loaded with `--stage` |
| Castle Town, Kakariko, Hyrule Field | ✅ | 29.7 to 30 FPS on the console (23 Dec) |
| Full-width 16:9 picture | ✅ | drawn at 75 % (720x408) and scaled to 960x544; `--vita-gxm-scale=100` for full size |
| GXM renderer | ✅ | the default; `--vita-profile=off` goes back to vitaGL |
| Real game speed | ✅ | fixed 30 game ticks per second, held down to 15 FPS |
| Controls (both sticks, buttons) | ✅ | |
| PlayStation button prompts | ✅ | symbols drawn in code over the game's button art, no Sony or Nintendo artwork; SELECT is the button's oval |
| HUD button positions | ✅ | Square is drawn left of Cross and Circle right, as on the Vita; "Original" in the settings puts the GameCube's places back. Seen on the console; not yet with every item |
| Settings page | ✅ | two fingers held on the rear touch pad, or three on the screen; presets, render size, FPS counter, prompts, HUD button positions, confirm button, language, gyro, free camera, comfort options, camera invert. Works on the console |
| Icon and LiveArea pictures | ✅ | drawn in code by `tools/make_livearea.py`, no artwork from anyone |
| Speed-ups (Original / Performance) | ⚠️ | off by default. Performance skips work you can't see: the frame that isn't shown, animals off screen or far away, part of the Castle Town crowd. Quests, items and saves are unchanged; random idle choices can differ. On the console: Ordon village centre 14.1 / 16.0 FPS instead of 12.6 / 13.2 |
| Disc images: ISO, CISO, GCZ | ⚠️ | read in place, any name, region from the disc; checked in the emulator with the European disc |
| Your Vita's language and Enter button | ⚠️ | text in the console's language when the disc has it, Circle confirms when the Vita does (prompts follow); checked in the emulator |
| Front touch in menus, gyro aim | ✅ | work on the console |
| 3D lock-on marker | ✅ | works on the console |
| Start-up screens | ✅ | the progress screen while shaders get ready works on the console; the error screens (no disc, wrong disc, missing shader compiler) are checked in the emulator |
| Shader preparation | ⚠️ | shaders compile the first time they're needed, which stalls; an optional warm-up file moves that to start-up |
| 3D scenes (textured, lit, fog) | ⚠️ | some textures flicker |
| Map screens (dungeon map, field map) | ✅ | the game's own map pass, drawn on the CPU; work on the console |
| Minimap in play | ✅ | the game's own map pass, drawn on the CPU; the settings page can hide it, for a little more speed |
| The scene behind the item wheel and the menus | ✅ | a still copy of the picture, as on the GameCube |
| Frame-buffer effects (Link's shadow, water, bloom, depth of field, heat haze) | ❌ | EFB copies and off-screen passes aren't in yet; draws that would read an empty copy are skipped rather than drawn black |
| Dungeons, a full playthrough | ❔ | every room of the game loads in the emulator, and two dungeon rooms were visited on the console; the story past Ordon has not been played |

## Known issues

- Only eleven places have been measured, others may be slower. Under 15 FPS the game itself slows
  down.
- Link's real-time shadow, water effects, bloom, depth of field and heat haze are not drawn yet.
- Some textures flicker.
- The first visit to an area stalls while its shaders compile, about 0.3 s for each new one on the
  console; a line on the screen says so when it takes a while. Later visits don't stall. After the
  update to 0.9.5, places you have already seen do it once more.
- If the shader compiler still fails on a shader, that shader is not compiled again until the game
  restarts, so what needs it stays undrawn; the log (`runtime.jsonl`) says which and why.
- A button with nothing on it is faded on the HUD, as in the original, and is hard to see on a
  bright background.
- Not tested: dungeons beyond loading them, the story past Ordon, a full playthrough, sleep and
  resume, the USA and Japanese discs. Save before you put the Vita to sleep.
- Not supported: mods, texture packs and the randomizer; RVZ, WIA, WBFS and NKit disc images;
  Dusklight's mirror mode (it needs frame-buffer copies); remapping
  buttons beyond the confirm button. The roadmap says where each stands.

**A tip, not measured yet:** the game already asks for the highest clocks an application can set
(444 MHz for the CPU). A kernel plugin that overclocks the CPU to 500 MHz, such as PSVshell, can
help in the heavy places.

## If something goes wrong

- A screen at start-up says what's missing (the shader compiler, the disc image, a wrong or cut
  disc image) and where it goes.
- If the game closes at launch, try once with your other plugins off: plugins that hook every
  application have crashed other new ports at start.
- For a report, the file that helps is `ux0:data/twilight-vita/runtime.jsonl` (each run adds to
  it), with the place, what you did and your console model.

[CHANGELOG.md](../CHANGELOG.md) has what changed in each version.

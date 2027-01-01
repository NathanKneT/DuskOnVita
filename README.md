# DuskOnVita

An unofficial port of **The Legend of Zelda: Twilight Princess** to the PS Vita, built on [Dusklight](https://github.com/TwilitRealm/dusklight). Work in progress.

![Link in Ordon village, on a PS Vita 1000](https://nathanglhf.com/evidence/duskonvita-ordon.jpg)

It runs natively, at 29 to 30 FPS in the eleven heavy places I measured. I haven't played the story past Ordon yet.

## Install

You need a homebrew-enabled Vita and your own dump of the GameCube disc, as `.iso`, `.ciso` or `.gcz`. I test with the European disc. The US and Japanese ones are accepted but untested.

1. Install the VPK from [Releases](https://github.com/NathanKneT/DuskOnVita/releases/latest) or [VitaDB](https://www.rinnegatamante.eu/vitadb/#/info/1805).
2. Extract `libshacccg.suprx` from your console with ShaRKBR33D. It goes in `ur0:data/`.
3. Copy your disc image to `ux0:data/twilight-vita/` (create the folder if it isn't there).

The first visit to an area stutters while its shaders compile.

To open the settings, hold two fingers on the rear touch pad.

[Controls and options](docs/CONTROLS.md) · [Install details](docs/INSTALL.md) · [What works](docs/STATUS.md) · [Building](docs/BUILDING.md)

## Known issues

- Link's shadow, water effects, bloom and heat haze aren't drawn yet
- Some textures flicker
- Sleep mode isn't tested, save first

For a bug, open an [issue](https://github.com/NathanKneT/DuskOnVita/issues) with `ux0:data/twilight-vita/runtime.jsonl`.

## Credits

[zeldaret/tp](https://github.com/zeldaret/tp), [Dusklight](https://github.com/TwilitRealm/dusklight), [Aurora](https://github.com/encounter/aurora), [Borealis](https://github.com/encounter/borealis), [VitaSDK](https://vitasdk.org) and [vitaGL](https://github.com/Rinnegatamante/vitaGL). Versions and licenses are in [NOTICE](NOTICE).

DuskOnVita is developed with AI assistance.

MIT for the original code in this repo. No game data is included. Not affiliated with Nintendo, Sony, the Dusklight team or zeldaret.

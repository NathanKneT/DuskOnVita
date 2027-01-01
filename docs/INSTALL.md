# Install

- A homebrew-enabled PS Vita with VitaShell.
- Your own dump of the GameCube disc as `.iso`, `.ciso` or `.gcz` (RVZ, WIA, WBFS and NKit images
  aren't read: convert them to ISO first, for example with Dolphin's Convert File). I develop and
  test with the European release, **GZ2P01, revision 0**; the USA (GZ2E01) and Japanese (GZ2J01)
  releases are accepted but haven't been tried on this port.
- The shader compiler module `ur0:data/libshacccg.suprx`, extracted on your own console.

## Steps

1. Install the VPK from the [release page](https://github.com/NathanKneT/DuskOnVita/releases) with
   VitaShell, or from [VitaDB](https://www.rinnegatamante.eu/vitadb/#/info/1805): on the Vita,
   search for DuskOnVita in VitaDB Downloader.
2. Put the shader compiler at `ur0:data/libshacccg.suprx`. It comes from your own console's system
   files: extract it with the ShaRKBR33D app. Without it the game shows a screen saying so.
3. Copy your disc image into `ux0:data/twilight-vita/` (the game creates the folder the first time
   it starts, or create it yourself). Any name works; `game.iso` is looked at first. If you already
   keep the disc in `ux0:data/dusklight/` (`Zelda.iso` or `Zelda.ciso`), it's found there too, and
   so is a `data/twilight-vita/` folder on a second storage device (`uma0:`, `imc0:` or `xmc0:`).
   Images are read where they are, never copied.
4. Launch **DuskOnVita** (a build of your own is named "DuskOnVita (dev)").

There's no shader pack in the release (it would be derived from the game's materials). So the first
time you visit an area, the game stutters for a while as the Vita compiles its shaders; they're
cached, and the next visit is smooth. Saves go to `ux0:data/twilight-vita/<region>/Card A/`, with
three rolling backups; an extra copy somewhere else never hurts. They're ordinary `.gci` files, the
format Dolphin and Dusklight on a PC use: to bring a save over, put its `.gci` in
`ux0:data/twilight-vita/import/` before the first start (it's copied in when the card has no save
yet). If something's wrong with the disc
image (missing, cut short, a format the port can't read, another game), a screen says what and
where.

For testing, `args.txt` in the same folder takes extra options (whitespace-separated, 511 bytes at
most, no quoting or comments), for example `--stage=STAGE,ROOM,SPAWN,LAYER` to start somewhere; see
`args.example`. A `sequence.txt` runs a list of configurations, one per launch. Each run adds its
logs to `ux0:data/twilight-vita/runtime.jsonl`; Dusklight's own logs and caches go to
`ux0:data/TwilitRealm/Dusklight/`.

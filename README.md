# e6cfw

A custom firmware made specifically for [rapuyama-linux](https://github.com/fluffleswaffles/rapuyama-linux).

## Main features

- Boot menu before the desktop
- Linux handoff from the menu
- Slim C: drive:
  - Gone: Office/Lync, the Nokia Store, Social, Ovi Music, Guides, Weather, Sync, Maps/Drive/Places
  - Kept: browser, camera, gallery, Search, Photo editor, and the libraries the ROM apps use
- Linux updates over the air: signed `Image` + `e6.dtb`, and the Linux loader (e6bfix), over plain HTTP, from Symbian ("Linux update") or from Linux (`e6-update`), see [ota/README.md](ota/README.md)

## Flashing

Flash `out/e6cfw-N/RM-609` with yamaflash, UDA included

> [!WARNING]
> This action wipes your C: drive.

## Layout

| | |
|---|---|
| `src/e6boot/` | the menu, the 0x34 handoff, the network wait; `build.sh` also writes the SSM command lists |
| `src/e6ota/` | the "Linux update" app, the install of a staged update, and e6bfixup (puts an updated e6bfix on C:) |
| `ota/` | the update server tool, the clients' shared core, the Linux client |
| `src/netprobe/`, `src/mbmtest/` | diagnostics: what ETel says about the network, fbserv loading a `Startup.mbm` from E: |
| `tools/rofs.py`, `tools/fpsxtool.py` | ROFS images and the ROFS2 FPSX (rebuild, CRC forcing) |
| `tools/ssmrsc.py` | SSM command list resources (read and write) |
| `tools/mkstartup.py` | the boot animation from `assets/logo.png` |
| `tools/cfwmod.py` | the cfw as a module: the files it adds to a ROFS2, putting them onto any RM-609 ROFS2 |
| `tools/mkrofs2.py`, `tools/mkuda.py` | the cfw's ROFS2 and UDA, each checked against the base before it's written |
| `tools/mkmodule.py` | the module for people cooking the cfw into their own firmware |
| `tools/jscheck.mjs` | checks that yamaflash's browser `cfwmod.js` builds the same ROFS2 as `mkrofs2.py` (needs node) |
| `tools/package.py` | the flash set, `out/e6cfw-N` |
| `tools/symbuild.sh`, `tools/mkgstage.py`, `tools/fetchref.sh`, `tools/mke6bfix.sh` | the Symbian build: toolchain, headers, e6bfix |

## Building

```sh
./build.sh
```

The update key's public half has to be in `ota/key/` first (`ota/server/e6ota.py keygen`, see [ota/README.md](ota/README.md)).
The update server is `ota/server.url`, or `E6OTA_URL=http://host:port/path/ ./build.sh` for one build.

## On your own firmware

The cfw only adds files to the ROFS2 and swaps the boot animation. The core, ROFS1 and ROFS3 stay as they are, along with your keyboard layout and languages. It needs core 111.140.0058, because e6bfix.ldd is built for that kernel.

```sh
python3 tools/package.py my-e6cfw --base-dir path/to/your/RM-609
```

This writes the cfw onto your ROFS2 and keeps your VPL CRCs. The C: slim is only applied when your UDA has the same packages as the stock one. Otherwise your UDA ships as it was.
Flash without the UDA to keep C: (installed apps and files survive, tried on a phone 2026-11-29).
`--keep splash` keeps your own boot animation.

For Nokia Cooker and similar tools, `python3 tools/mkmodule.py N` writes `out/e6cfw-module-N/` (and a .zip).
It holds the files under their ROFS2 paths, plus `module.txt` with their sha256.
`tools/mkrofs2.py --base YOUR.rofs2.fpsx --module out/e6cfw-module-N OUT.fpsx` does the same without a cooker.

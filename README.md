# e6cfw

A custom firmware made specifically for [rapuyama-linux](https://github.com/fluffleswaffles/rapuyama-linux).

## Main features

- Boot menu before the desktop
- Linux handoff from the menu
- Slim C: drive:
  - Gone: Office/Lync, the Nokia Store, Social, Ovi Music, Guides, Weather, Sync, Maps/Drive/Places
  - Kept: browser, camera, gallery, Search, Photo editor, and the libraries the ROM apps use
- Linux updates over the air: signed `Image` + `e6.dtb` over plain HTTP, from Symbian ("Linux update") or from Linux (`e6-update`), see [ota/README.md](ota/README.md)

## Flashing

Flash `out/e6cfw-N/RM-609` with yamaflash, UDA included

> [!WARNING]
> This action wipes your C: drive.

## Layout

| | |
|---|---|
| `src/e6boot/` | the menu, the 0x34 handoff, the network wait; `build.sh` also writes the SSM command lists |
| `src/e6ota/` | the "Linux update" app and the install of a staged update |
| `ota/` | the update server tool, the clients' shared core, the Linux client |
| `src/netprobe/`, `src/mbmtest/` | diagnostics: what ETel says about the network, fbserv loading a `Startup.mbm` from E: |
| `tools/rofs.py`, `tools/fpsxtool.py` | ROFS images and the ROFS2 FPSX (rebuild, CRC forcing) |
| `tools/ssmrsc.py` | SSM command list resources (read and write) |
| `tools/mkstartup.py` | the boot animation from `assets/logo.png` |
| `tools/mkrofs2.py`, `tools/mkuda.py` | the cfw's ROFS2 and UDA, each checked against the base before it's written |
| `tools/package.py` | the flash set, `out/e6cfw-N` |
| `tools/symbuild.sh`, `tools/mkgstage.py`, `tools/fetchref.sh`, `tools/mke6bfix.sh` | the Symbian build: toolchain, headers, e6bfix |

## Building

```sh
./build.sh
```

The update key's public half has to be in `ota/key/` first (`ota/server/e6ota.py keygen`, see [ota/README.md](ota/README.md)).
The update server is `ota/server.url`, or `E6OTA_URL=http://host:port/path/ ./build.sh` for one build.

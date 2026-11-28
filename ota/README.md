# e6ota: rapuyama-linux updates

## GitHub releases

Releases come from GitHub, and everyone can check that what the phones get is exactly what's there.

1. `ota/github/e6ota-sign.yml` goes to rapuyama-linux as `.github/workflows/`, and `ota/server/e6ota.py` as `.github/e6ota/e6ota.py`. `e6ota.key`'s content goes into the repo secret `E6OTA_KEY`.
2. Every published `-e6` release gets signed: the workflow adds an `e6ota-manifest` asset with the hashes of its `Image` and `e6.dtb`, and the newest e6cfw release number.
3. The servers mirror it, from cron:

```sh
python3 e6ota.py mirror --repo fluffleswaffles/rapuyama-linux --pub e6ota.pub /var/www/e6ota
```

The mirror checks the signature and every file against it before it serves anything, so a server can't hand out anything GitHub doesn't have. Pre-releases are skipped.

## Server

Any static file server over HTTP. nginx needs no special configuration: it serves ranges, so interrupted downloads resume. Clients only ever `GET` `<url>/manifest` and the files it names.

```
www/
  manifest              the current release, signed
  2026112801/Image      one folder per release: publishing never changes
  2026112801/e6.dtb     a file somebody is downloading
```

The manifest, one file (the signature can't get out of step with the text):

```
e6ota 1
serial 2026112801
version rapuyama 2026-11-28
file Image 30497396 <sha512> 2026112801/Image
file e6.dtb 5391 <sha512> 2026112801/e6.dtb
source <github release url>       optional
cfw <number> <url>                optional, the newest e6cfw
sig <ed25519 over everything above>
```

### Once

```sh
python3 ota/server/e6ota.py keygen ~/e6ota-key
cp ~/e6ota-key/e6ota.pub ~/e6ota-key/e6ota_key.c ota/key/   # the public half, into the repo
```

`e6ota.key` is the signing key. Keep it on your machine, not on the server: whoever has it can put a kernel on everyone's phone. The CFW build takes the public key from `ota/key/e6ota_key.c`, so the key is fixed per CFW. Changing it later means a new CFW flash.

### Every release

```sh
python3 ota/server/e6ota.py publish --key ~/e6ota-key/e6ota.key --version "rapuyama 2026-11-28" www/ Image e6.dtb
python3 ota/server/e6ota.py verify --pub ota/key/e6ota.pub http://your.server/e6ota/
python3 ota/server/e6ota.py prune www/ --keep 3
```

`publish` makes the release folder first and replaces `manifest` atomically last. Publish locally and `rsync` the folder to the server, or run it there with the key copied in only for the occasion.

The serial is `yyyymmddNN`, and clients refuse anything not newer than what they have: an old signed release can't be pushed back onto a phone. To roll back on purpose, publish the old files again as a new release.

## Symbian: "Linux update"

The app is in the menu, and also in ROM with the CFW.
- The server's URL is built in from `ota/server.url` (or `E6OTA_URL=... ./build.sh`). `E:\e6ota.url` overrides it on a phone, one line, `http://host[:port]/path/`.
- It connects through the phone's access points; Symbian asks which one if there's no default.
- It shows the new version and size, and OK downloads.
- When the manifest names a newer CFW than `Z:\resource\e6cfw.version`, it says so first. Flashing still needs a computer.

How it installs:
1. Downloads go to `E:\e6ota\new\`. A stopped or broken download resumes on the next run.
2. Each file is checked against the manifest.
3. Then `E:\Image` → `E:\Image.old` and the new one → `E:\Image`, the same for `e6.dtb`, then the serial → `E:\e6ota\installed`.

The log is `C:\e6ota.log`.

## Linux: `e6-update`

Linux never writes the phone's mass memory (Symbian's `E:`), so it **stages** instead:
1. Downloads and verifies into the SD card's FAT partition, `<card>\e6ota\`. The manifest is written last.
2. At the next boot, before the menu, e6boot runs `e6ota apply`.
3. It checks the staged files again, copies them to `E:`, checks the copy, installs it like the app does, and removes the staging.

A staging that doesn't verify is renamed `manifest.bad` and left alone. It needs an SD card: without one there's nowhere to stage.

Build and install:

```sh
ota/linux/build.sh ota/key          # -> build/ota/linux/e6ota-verify (armv6 musl, static), e6-update
```

| from `build/ota/linux/` | to |
|---|---|
| `e6ota-verify` | `/usr/libexec/e6ota/e6ota-verify` |
| `e6-update` | `/usr/bin/e6-update` |
| `e6ota.url` (from `ota/server.url`) | `/etc/e6ota.url` |

Usage:
- `e6-update` asks first.
- `-y` doesn't ask.
- `-c` only checks.

## Testing

`ota/test.sh` runs on the host:
- SHA-512 against Python's on every block edge and chunking;
- a release signed by the server tool verifies;
- tampered releases fail: a manifest byte or a file bit changed, a truncated file, the wrong key, foreign file names, paths out of the release, a newer format.

`ota/linux/build.sh` output also runs under `qemu-arm`.

# FPGA-Companion v2.2.11

`/rom-load` accepts ROMs of any size, the status page names the running core, and
ROMs can go into a core's own folder.

## Added

- **Core name on the status page.** `GET /` has a line
  `PAPILIO_CORE id=0x.. name=".." version=".."`: the core ID from the FPGA, and the
  name and version from the core's menu XML `<config>` (Companion's built-in name
  for cores without one). The Papilio Loader uses it to see whether the core a game
  needs is already on the board. `PAPILIO_FEATURES` now lists `core-info rom-dir
  rom-exists`.
- **`/rom-load?dir=snes`** saves into `/roms/snes/`, the folder that core's menu
  lists. The folder is created if missing. The name is 1-16 of `a-z 0-9 - _`, and
  `dir` is refused together with `location=root`.
- **`GET /rom-exists?dir=amiga&name=kick.rom`** answers `yes <bytes>` or 404, so a
  core's BIOS file can be checked before a game is uploaded.

## Changed

- **No 1 MB upload cap on `/rom-load`.** The body already streams to the SD card in
  4 KB pieces, so RAM never limited it. Free space is checked first (a same-named
  file that will be replaced counts as free) and the upload is refused with
  HTTP 400 `Not enough space on the SD card (N KB free)` only if the file does not fit.
  Byte counters are `size_t`, so sizes above 2 GB print correctly.

## Fixed

- **`?name=` is URL-decoded** in `/rom-load` and `/rom-exists`. Before, a file
  uploaded as `Super+Mario+Bros.+%28World%29.nes` was saved under that literal name.
  `+` and `%XX` are decoded before the name safety check, so an encoded `/` or `..`
  is still refused.

## Validation

On a Papilio Retrocade (8 MB flash, Papilio ESP Bootloader in the factory slot):

- The exact `fpga_companion-v2.2.11.bin` was installed into `ota_0` with the loader and
  booted (`PAPILIO_APP version=v2.2.11`). A core came up (the board had the C64 core,
  a legacy core without menu XML) and Companion entered its main loop.
- A 4,194,304-byte SNES ROM uploaded through `/rom-load` (HTTP 200, exactly 4,194,304
  bytes on the card) and the SNES core booted it after it was picked in the OSD. This
  ran on the build of 1f17469, the 1 MB cap fix, before the later commits. The upload
  takes about 3 minutes over WiFi (about 23 KB/s), so use a long curl timeout.
- On v2.2.11: `GET /` shows `PAPILIO_CORE id=0x02 name="C64" version="unknown"` and
  `PAPILIO_FEATURES rom-load type core-info rom-dir rom-exists`.
- On v2.2.11: `POST /rom-load?name=Hello+World+%28Test%29.sfc&dir=snes` saved
  `/roms/snes/Hello World (Test).sfc` (131,584 bytes). `GET /rom-exists` for that file
  answered `yes 131584` and for a missing file 404. `name=..%2Fx.sfc` was refused with 400.
- Not tested: the not-enough-space 400 path, `insert=1` mounting (the OSD was open, so
  the upload was saved but not mounted), `dir=` with a core that lists that folder, the
  `PAPILIO_CORE` name and version for a core with menu XML, the merged provisioning
  image (assembled from the v2.2.10 image with this app, never written to a board), and
  Bluetooth, mouse and HDD images.

## Artifacts

- `fpga_companion-v2.2.11.bin` is the application for a loader-managed OTA slot.
- `papilio-migration-v2.2.11-merged.bin` is a complete 4 MB provisioning image with
  Companion and Papilio ESP Bootloader v0.1.5 (partition table and OTA data as in
  v2.2.10). It is for initial setup or migration, not ordinary updates: provisioning
  overwrites settings.
- Partition table, OTA data, partition CSV, ZIP bundle and SHA-256 checksums.

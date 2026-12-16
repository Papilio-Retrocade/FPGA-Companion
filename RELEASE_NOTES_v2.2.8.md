# FPGA-Companion v2.2.8

Fixes C64 auto-run after a game is uploaded with `/rom-load`, a known issue in
v2.2.7.

## Fixed

- **C64 auto-run:** on the C64 core, `/rom-load` now puts each file into the
  core's own slot instead of always drive 0, and starts it:
  - `.d64` / `.g64` go into the floppy. The Companion types `LOAD"*",8,1`,
    then `RUN` once the drive's SD reads have started and stopped. (Keys
    typed during a load are lost, which is why v2.2.7 dropped `RUN`.)
  - `.prg` goes into the PRG slot, where the core loads it straight into
    memory; `RUN` follows once those reads stop.
  - `.crt` goes into the cartridge slot and starts by itself; nothing is
    typed.

  The wait runs in the background, so the HTTP reply returns at once; it
  gives up without typing if the drive never starts reading, the load runs
  past 5 minutes, or the OSD is open. Replies say "Disk inserted", "Program
  loaded" or "Cartridge inserted". Add `run=0` to type nothing. Other cores
  still use drive 0 and are unchanged.

## Known issues

- Auto-run was tested only with the default Dolphin DOS drive ROM. CBM DOS,
  Speed DOS and Jiffy DOS are untested; a slower drive ROM may leave long
  gaps between reads, in which case `RUN` could be typed before the load
  finishes. Use `run=0` and type `RUN` with `/type` if that happens.
- A game that pauses and then loads more files before `RUN` may get `RUN` too
  early. Only single-file games were tested.

## Artifacts

- `fpga_companion-v2.2.8.bin` is the application for a loader-managed OTA slot.
  Installing it alone does not update the factory loader.
- `papilio-migration-v2.2.8-merged.bin` is a complete 4 MB provisioning image
  containing Companion and Papilio ESP Bootloader v0.1.4. It is for initial
  setup or migration, not ordinary updates: provisioning overwrites settings.
- The package also includes the partition table, initial OTA data, partition
  CSV, ZIP bundle, and SHA-256 checksums.

## Validation

- On a Retrocade with the C64Nano v2.9.13-retrocade core and the default
  Dolphin DOS drive ROM, the exact `fpga_companion-v2.2.8.bin` (installed over
  the loader's OTA, Papilio ESP Bootloader v0.1.4), with each result checked
  on HDMI and in the Wi-Fi log:
  - `Bagitman.d64` loaded and started by itself. `RUN` was typed 4.4 s after
    `LOAD`, after 66 drive reads with gaps of at most 400 ms.
  - A `.prg` (a Pac-Man demo) went into the PRG slot and ran, even when
    uploaded while another game was running. `RUN` was typed 2.3 s after
    insert.
  - `Frogger.crt` went into the cartridge slot and started with nothing
    typed.
  - `run=0` with `Bagitman.d64` inserted the disk and typed nothing.
  - On the A2600 core, `CaliforniaGames.a26` went into drive 0 with the reply
    "Cartridge inserted." and ran, as before.
- The same checks passed on the pre-merge build of this change.
- CBM DOS, Speed DOS, Jiffy DOS and multi-file games were not tested.
- The `papilio-migration-v2.2.8-merged.bin` image has not been
  hardware-provisioned. The USB hub test from v2.2.6 was not repeated.

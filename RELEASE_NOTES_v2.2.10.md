# FPGA-Companion v2.2.10

Cores can name their boot ROM on the SD card, and the ROM upload is about 13 times
faster. The SD-card core load is removed.

## Added

- **`<image>` menu element** (backported from upstream): a core's menu XML can name
  a ROM file on the SD card. Companion streams it into the core while the core is
  held in reset, then releases reset. SDC sub-command 8 (status, select, write).
- **Missing ROM:** the core is released after about 2 s and uses the ROM it has in
  flash. The WiFi log gets a greppable `ERROR: ROM-MISSING: ...` line naming the file.
- **Fileselector `default=`** now mounts that file at boot unless the ini file has
  a choice.
- **Burst SPI for image upload** (512-byte writes at 10 MHz, 512-byte reads at
  4 MHz on a second SPI handle). A 512 KB ROM took 38.2 s byte by byte and now takes
  2.9 s. Everything else stays byte by byte.

## Removed

- **SD card core load** (`sdc_load_core()` and the `/cores` menu entry). It wrote the
  core to flash from the ESP32 through the SPI pins the core uses while it runs,
  which needs every core to keep the flash pins connected and has locked up boards.
  Use the Papilio Loader, which does it through an SPI bridge in FPGA SRAM.

## Validation

On a Papilio Retrocade (8 MB flash, Papilio ESP Bootloader v0.1.5 in ota_0 for the
flash tests, v0.1.4 factory), cores loaded to FPGA SRAM or flash over WiFi:

- 512 KB `<image>` upload 2.9 s; the core accepted exactly 524,288 bytes. Burst read
  CRC matches the byte-wise read at 4 MHz (10 MHz does not, hence the slower read clock).
- Missing ROM: `ROM-MISSING` logged, core released after 2.3 s on its flash ROM.
- `default="/roms/pacmania.adf"` opened and drive 0 inserted.
- NanoMig (Kickstart 3.1 and 1.3, Pac-Mania), NanoMac (System 6.0.7), C64, Atari ST,
  Apple IIe and SNES boot as before; OSD and keyboard traffic work.
- The exact `fpga_companion-v2.2.10.bin` was installed into `ota_0` with the loader and booted (`PAPILIO_APP version=v2.2.10`), with NanoMig coming up from flash.
- Not tested: the merged provisioning image (it was assembled from the v2.2.9 image with the v0.1.5 loader and this app, and never written to a board), the content of an uploaded `<image>` (no read-back path), Bluetooth,
  mouse, and HDD images.

## Artifacts

- `fpga_companion-v2.2.10.bin` is the application for a loader-managed OTA slot.
- `papilio-migration-v2.2.10-merged.bin` is a complete 4 MB provisioning image with
  Companion and Papilio ESP Bootloader v0.1.5 (partition table and OTA data as in
  v2.2.9). It is for initial setup or migration, not ordinary updates: provisioning
  overwrites settings.
- Partition table, OTA data, partition CSV, ZIP bundle and SHA-256 checksums.

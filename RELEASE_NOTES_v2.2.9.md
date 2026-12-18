# FPGA-Companion v2.2.9

Adds support for cores that serve their own menu, such as NanoApple2, and fixes
a boot crash with those cores in v2.2.8.

## Added

- **Menu XML from the core:** with no XML on the SD card, Companion reads the
  menu XML from the core (plain or gzip, `SPI_SYS_READ_CFG`), the way MiSTle's
  Companion does. Only cores without a built-in menu use it; C64, A2600 and the
  other built-in cores behave as in v2.2.8.
- **Raw key passthrough:** cores without a built-in keymap get raw HID usage
  codes (7 bits, bit 7 = release), with modifiers as `0x68`+bit.
- A core with neither a menu nor XML shows a minimal "Unknown core" menu.

## Fixed

- **Boot panic with core ID 0 cores:** v2.2.8 dereferenced NULL forms in
  `menu_init()` about 7 s after every boot with a core such as NanoApple2.
- **Disk images cut by 512 bytes:** the 512-byte copier-header check removed
  the first 512 bytes of every `.nib` image (232960 bytes = 35 tracks x 6656).
  Cores with their own XML menu no longer get that check.
- `sys_get_config_name()` no longer reads past its table for core IDs above 7.

## Artifacts

- `fpga_companion-v2.2.9.bin` is the application for a loader-managed OTA slot.
  Installing it alone does not update the factory loader.
- `papilio-migration-v2.2.9-merged.bin` is a complete 4 MB provisioning image
  containing Companion and Papilio ESP Bootloader v0.1.4 (the bootloader,
  partition table and OTA data are those of the v2.2.8 image). It is for initial
  setup or migration, not ordinary updates: provisioning overwrites settings.
- The package also includes the partition table, initial OTA data, partition
  CSV, ZIP bundle, and SHA-256 checksums.

## Validation

On a Retrocade (Papilio ESP Bootloader v0.1.4), the cores were flashed to the
FPGA flash over WiFi and checked in the WiFi log (core ID, OSD menu text, no
reset or panic). HDMI was not watched for the C64 and A2600 cores:
- C64Nano v2.9.13-retrocade: Core ID 02, "C64Nano" menu, network keyboard
  accepted.
- A2600Nano retrocade: Core ID 05, "A2600Nano" menu.
- NanoApple2 retrocade: menu "Nano Apple IIe" read from the core. Earlier
  (Dec 16) on HDMI: DOS 3.3 boots and the Oregon Trail disk runs.

The exact `fpga_companion-v2.2.9.bin` was then installed into `ota_1` with the
loader and booted (`PAPILIO_APP version=v2.2.9`). With a core-ID-0 core running
(an SNES core, menu read from the core) it drew the menu and did not panic. The
C64, A2600 and NanoApple2 checks above ran on build `v2.2.8-2-gfdc6c95`, which
has the same source tree as this release; they were not repeated on the final
binary because another session was using the board.

Not tested: Bluetooth, mouse, HDD images, and cores other than the three above.

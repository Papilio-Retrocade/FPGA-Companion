# Changelog

All notable changes to the Papilio Retrocade fork of FPGA-Companion are documented here.

This fork adds ESP32-S3 support for the [Papilio Retrocade](https://papilioworks.com) board
(GW2A-18C FPGA + ESP32-S3) on top of Till Harbaum's upstream
[FPGA-Companion](https://github.com/harbaum/FPGA-Companion).

## [2.2.11] - 2026-12-22

### Added
- The status page (`GET /`) has a `PAPILIO_CORE id=0x.. name=".." version=".."` line naming the running core, and `PAPILIO_FEATURES` lists `core-info rom-dir rom-exists`.
- `POST /rom-load?dir=snes` saves into `/roms/snes/` (created if missing).
- `GET /rom-exists?dir=amiga&name=kick.rom` answers `yes <bytes>` or 404.

### Changed
- `/rom-load` no longer caps uploads at 1 MB; it refuses only when the SD card lacks space for the file.

### Fixed
- `?name=` in `/rom-load` and `/rom-exists` is URL-decoded (`+` and `%XX`) before use, so `Super+Mario+Bros.+%28World%29.nes` is saved under its real name.

See RELEASE_NOTES_v2.2.11.md.

## [2.2.10] - 2026-12-21

### Added
- `<image>` menu element: the core's XML names a boot ROM on the SD card, streamed in while the core is held in reset. A missing file logs `ERROR: ROM-MISSING` and the core uses its flash ROM.
- Fileselector `default=` is mounted at boot.
- Burst SPI for image upload (512 KB in 2.9 s instead of 38.2 s).

### Removed
- SD card core load (`sdc_load_core()` and the `/cores` menu entry).

See RELEASE_NOTES_v2.2.10.md.

## [2.1.0] - 2026-10-05

### Added
- `/rom-load` accepts `location=root` to save an uploaded image in the SD-card
  root while preserving `/roms` as the default for existing clients.

## [2.2.0] - 2026-10-10

### Added
- ESP32 OSD title bar displays USB Host state, WiFi connection state, and the
  current WiFi IP address.
- OSD opens when no supported keyboard or controller is connected, hides when
  one connects, and reopens when the last supported input disconnects.

## [2.2.9] - 2026-12-17

### Added
- Menu XML read from the core for cores without a built-in menu (NanoApple2); raw HID key passthrough for cores without a keymap.

### Fixed
- Boot panic with core ID 0 cores; 512 bytes cut from `.nib` images.

## [2.2.2] - 2026-11-16

### Fixed
- Companion no longer crashes with an interrupt watchdog timeout on the first
  boot after the Papilio ESP Bootloader flashes a new FPGA core (seen with the
  A2600 and C64 cores). `esp_restart()` kept the previous run's GPIO9 (FPGA
  IRQ) interrupt enable, and a freshly booted core holds IRQ low, so the GPIO
  ISR service looped before the IRQ handler was attached. The crash happened
  before the app marked itself valid, so the bootloader rolled back to itself.
  The IRQ interrupt is now disabled and configured before the ISR service is
  installed.

## [2.2.3] - 2026-11-23

### Fixed
- Migration images now bundle Papilio ESP Bootloader v0.1.3 instead of v0.1.1.
  Persistent USB FPGA erases cover complete sectors, and USB/HTTP uploads stop
  on erase/write errors rather than acknowledging failed operations.
- Rebuild the otherwise unchanged Companion application with the v2.2.3
  descriptor so the board-reported version matches the release.

## [2.2.4] - 2026-11-27

### Fixed
- Bound the network recovery status response to its buffer and return an error
  if formatting fails or the response would be truncated.
- Publish a complete 4 MB migration image for Loader provisioning compatibility.

## [2.2.8] - 2026-12-15

### Fixed
- C64 auto-run after `/rom-load` (a known issue in 2.2.7). On the C64 core each
  file now goes into the core's own slot instead of always drive 0: `.d64` and
  `.g64` into the floppy, `.crt` into the cartridge slot, `.prg` into the PRG
  slot. A disk gets `LOAD"*",8,1`, then `RUN` once the drive's SD reads have
  started and stopped; a `.prg` (injected into RAM by the core) gets `RUN` once
  those reads stop; a cartridge starts by itself. The wait runs in the
  background, so the HTTP reply returns at once. Replies say "Disk inserted",
  "Program loaded" or "Cartridge inserted". `run=0` still types nothing. Other
  cores are unchanged.

## [2.2.7] - 2026-12-13

### Added
- Network keyboard: `POST /type` on the Companion's HTTP port (3232) types text
  and drives the OSD. Tokens: `{osd}` `{show}` `{hide}` `{up}` `{down}` `{left}`
  `{right}` `{pgup}` `{pgdn}` `{select}` `{enter}` `{space}`; body 1-255 bytes.
  C64 shifted digits (`!"#$%&'()`) type correctly. Each request is logged as
  `NETKBD: <keys>`.
- OSD debug log: the legacy (no-XML) menu used by C64Nano now logs what it
  draws like the XML menu (`MNU: drawing`, `row`, `file` lines), and the
  highlighted row is marked `[selected]`, so tools can follow the menu without
  seeing the screen.

### Known issues
- On the C64 core, `/rom-load` tries to type `LOAD`/`RUN` after inserting a
  disk or `.prg`, but it doesn't work yet (`RUN` is lost during a disk load; a
  `.prg` is mounted as the floppy). Add `run=0` to skip it.

## [2.2.6] - 2026-12-12

### Fixed
- The real fix for the keyboard-plus-gamepad-on-a-hub reboot: upgrade
  `espressif/usb_host_hid` from 1.0.0 to 1.2.1. Espressif fixed the interface
  mismatch upstream in 1.0.3 (August 2024) by giving each transfer a pointer to
  its own interface instead of looking it up by endpoint address. The patched
  vendored copy added in 2.2.5 is removed (`src/esp32/components/usb_host_hid`);
  the component is downloaded from the component registry again.

## [2.2.5] - 2026-12-11

### Fixed
- A USB keyboard and a USB gamepad connected together through a hub no longer
  crash and reboot the ESP32 (a panic every ~9 s). The `usb_host_hid` 1.0.0
  component matched an input transfer to its HID interface by endpoint
  address alone; both devices used IN endpoint 0x81, so the second device's
  first report hit the wrong interface and failed an assert. The lookup now
  also matches the USB device. The component was vendored with this patch in
  `src/esp32/components/usb_host_hid` (replaced by the library upgrade in 2.2.6).

## [1.1.1] - 2026-08-01

### Fixed
- `FPGA_FLASH_BEGIN target=flash` reliability fixes found while validating the
  hosted web flasher's USB-serial fallback end-to-end:
  - The bootloader-SRAM-load + SPI-bridge-init + full-region erase now all
    run to completion *before* the device replies `READY`, instead of
    starting the erase after replying `READY`. Previously, a host that
    started streaming the payload the instant it saw `READY` could overrun
    the USB-Serial/JTAG driver's small RX ring buffer while the erase was
    still running, stalling the transport with no recovery. `READY` is
    also now sent with a leading `\r\n` to flush any stray boot-log
    fragment still queued in the TX FIFO.
  - `mcu_hw_erase_flash_region()` now erases the 2MB region in 64KB chunks
    with a `vTaskDelay(1)` between each, instead of one long blocking
    `esp_flash_erase_region()` call — the latter starved the idle task long
    enough to trip the 5s task watchdog and reset the MCU mid-erase.
  - Added a bounded wait for SPI-bus initialization (`mcu_hw_spi_init()`)
    before touching `ext_flash`, fixing a boot-time race where a
    serial-triggered flash command arriving in the ~5-25s window before
    `mcu_hw_spi_init()` runs could dereference an uninitialized SPI bus
    lock context and panic.
  - `target=flash` now ACKs every chunk (`PROGRESS <n>`) instead of only
    every 64KB, so a host can use it for per-chunk flow control (see the
    matching `papilioworks.com/flash/flash.js` fix) instead of streaming
    the whole payload as fast as the OS/USB stack accepts it.
- `tools/test_serial_flash.py`: matching per-chunk ACK wait and a longer
  (90s) timeout waiting for `READY`.

## [1.1.0] - 2026-07-31

### Added
- FPGA bitstream flashing over USB serial (`FPGA_FLASH_BEGIN <target> <size>`),
  as a fallback for Step 3 of the hosted web flasher when no device IP is
  known/reachable. Reuses the same erase/write and JTAG-SRAM-load code paths
  as `/fpga-update` and `/fpga-jtag-sram`, just with a serial byte source
  instead of HTTP. See `src/esp32/serial_flash.h` and `OTA_REFERENCE.md`.
- CORS + Chrome Private Network Access headers on all OTA endpoints
  (`/update`, `/fpga-update`, `/fpga-jtag-sram`, `/fpga-recover`,
  `/flash-write`), plus an `OPTIONS` preflight handler for each. Lets a
  browser-hosted page (the papilioworks.com/flash hosted web flasher) POST
  directly to the device instead of needing a local relay agent. Allowed
  origin is configurable via `CONFIG_OTA_CORS_ALLOW_ORIGIN` (default `"*"`).
- WiFi credentials can now be provisioned over USB serial (`WIFI_SSID=`/
  `WIFI_PASS=` lines), in addition to the existing NVS-image method. See
  `src/esp32/wifi_provision.c` and `src/esp32/WIFI_NVS_PROVISIONING.md`.

### Changed
- `FPGA_FLASH_BEGIN`'s raw bitstream payload is now read via the low-level
  `usb_serial_jtag` driver instead of the console VFS's polling `getchar()`
  loop, fixing a throughput cap of a few KB/s (the console VFS only peeks
  the 64-byte hardware FIFO once per call). ~104x faster on a full bitstream
  transfer.

## [1.0.1] - 2026-07-28

### Added
- WiFi credentials can now be set on an already-flashed device via NVS
  (namespace `wifi_cfg`, keys `ssid`/`pass`), without rebuilding firmware.
  Falls back to the compiled-in `CONFIG_WIFI_LOG_SSID`/`CONFIG_WIFI_LOG_PASSWORD`
  when no NVS override is present. See `src/esp32/WIFI_NVS_PROVISIONING.md`
  for the `esptool` + `nvs_partition_gen` workflow.

## [1.0.0] - 2026-05-21

First stable release for the Papilio Retrocade. All features below are additions
to upstream FPGA-Companion as of `6c7b09e` (tape fix #29).

### Added

#### FPGA programming & OTA updates
- FPGA bitstream loading from SD card to SPI flash (`Load FPGA Bitfiles to Flash`)
- FPGA JTAG SRAM programming driven by the ESP32 (`jtag_gowin.c`), with a
  streaming API, correct bit ordering, and cold-boot reset suppression
- HTTP OTA server on port 3232:
  - `/` — status page, `/update` — ESP32 firmware OTA update
  - `/fpga-update` — write an FPGA bitstream to SPI flash and reconfigure,
    optimized 27× (62 s → 2.3 s)
  - `/fpga-jtag-sram` — load a bitstream directly into FPGA SRAM via JTAG
  - `/fpga-recover` — recovery when the flash bitstream area is blank
  - `/flash-write?addr=0xNNNNNN` — raw SPI flash writes (≥ 0x200000;
    the bitstream region is protected)
  - FPGA OTA pre-loads a bootloader into SRAM before flash writes
  - JTAG retry logic and GPIO optimization
- See `src/esp32/OTA_REFERENCE.md` and `src/esp32/JTAG_PROGRAMMING.md`

#### Bluetooth & input
- BLE HID host support (`bt_hid.c`, Bluedroid `esp_hidh`): wireless gamepads
  connect, pair, bond, and reconnect
  - Xbox Series controllers (16-bit axis scaling, HAT/D-pad decode, correct
    OSD open/select buttons)
  - PS5 DualSense, PS4, and DualShock 3 controllers
- Bluetooth scan tuning: periodic scans every 10 s, scan cancel when a
  device connects, reduced verbose logging

#### Cores
- SNES core support — `core_snes`, `config/snes.xml`, `CORE_ID_SNES = 0x06` (SNEStang)
- NES core support — `core_nes`, `config/nes.xml`, `CORE_ID_NES = 0x07` (NEStang)
- C64 fixes: keyboard encoding, joyport OSD order, SDC copier headers, boot reset

#### Diagnostics
- WiFi UDP log streaming on port 7777 (works around the ESP32-S3 USB OTG
  conflict when USB is in host mode) with status LED indication

### Security
- `sdkconfig` is no longer tracked; WiFi credentials live in the gitignored
  `sdkconfig.defaults.local` (see `sdkconfig.defaults.local.example`)

### Notes
- Release binaries are built **without** WiFi credentials. To use WiFi UDP
  logging or OTA, build from source with your own `sdkconfig.defaults.local`.
- NES OSD ROM loading (streaming ROMs from the SD card via the OSD menu) is
  still experimental and lives on the `retrocade_v04` / `retrocade-spi-stream`
  branches; it is not part of this release.

[1.0.0]: https://github.com/Papilio-Retrocade/FPGA-Companion/releases/tag/v1.0.0

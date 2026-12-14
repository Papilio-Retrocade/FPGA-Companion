# FPGA-Companion v2.2.7

Lets tools type on the board and drive the OSD over WiFi. This is what
Papilio Loader's MCP keyboard tools use.

## Added

- **Network keyboard:** `POST /type` on port 3232 types the request body
  (1-255 bytes). `{osd}` `{show}` `{hide}` `{up}` `{down}` `{left}` `{right}`
  `{pgup}` `{pgdn}` `{select}` `{enter}` `{space}` press OSD and special keys;
  other text is typed as keys, including the C64 shifted digits `!"#$%&'()`.
  Each request is logged as `NETKBD: <keys>` on the WiFi log. `GET /` now
  lists `type` in its `PAPILIO_FEATURES` line.
- **OSD log:** the legacy (no-XML) menu used by C64Nano now logs what it draws
  (`MNU: drawing`, `MNU: row`, `MNU: file`), and the highlighted row is marked
  `[selected]`, so a tool reading the WiFi log can follow the menu.

## Artifacts

- `fpga_companion-v2.2.7.bin` is the application for a loader-managed OTA slot.
  Installing it alone does not update the factory loader.
- `papilio-migration-v2.2.7-merged.bin` is a complete 4 MB provisioning image
  containing Companion and Papilio ESP Bootloader v0.1.4. It is for initial
  setup or migration, not ordinary updates: provisioning overwrites settings.
- The package also includes the partition table, initial OTA data, partition
  CSV, ZIP bundle, and SHA-256 checksums.

## Known issue

- On the C64 core, `/rom-load` still tries to type `LOAD`/`RUN` after inserting
  a `.d64`, `.g64` or `.prg`, and it doesn't work yet: for a disk, `RUN` is
  typed while the load is still running and is lost; a `.prg` is mounted as the
  floppy rather than loaded into memory. Add `run=0` to the query to turn it
  off, then type the commands with `/type` once the load has finished.

## Validation

- On a Retrocade with the C64Nano v2.9.13-retrocade core, the exact
  `fpga_companion-v2.2.7.bin` (installed over the loader's OTA, Papilio ESP
  Bootloader v0.1.4) booted and reported `type` in `GET /`. Through Papilio
  Loader's MCP tools, `/type` opened the OSD, the WiFi log listed the menu rows
  with `[selected]`, the OSD mounted a `.d64`, and the typed `LOAD"$",8` and
  `LIST` showed the disk directory on HDMI.
- `/rom-load` auto-type was tested and fails as described above.
- The `papilio-migration-v2.2.7-merged.bin` image has not been
  hardware-provisioned.
- The USB hub test from v2.2.6 was not repeated.

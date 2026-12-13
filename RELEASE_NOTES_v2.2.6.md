# FPGA-Companion v2.2.6

The real fix for the crash when a USB keyboard and a USB gamepad are connected
together through a hub: upgrade the `espressif/usb_host_hid` library.

## Fixed

- v2.2.5 worked around the crash with a patched copy of `usb_host_hid` 1.0.0.
  Espressif had already fixed the same bug upstream in 1.0.3 (August 2024):
  each transfer now carries a pointer to its own HID interface, so there is no
  lookup by endpoint address left to get wrong. Companion now uses
  `usb_host_hid` 1.2.1 from the component registry and the vendored patched
  copy is removed.

## Artifacts

- `fpga_companion-v2.2.6.bin` is the application for a loader-managed OTA slot.
  Installing it alone does not update the factory loader.
- `papilio-migration-v2.2.6-merged.bin` is a complete 4 MB provisioning image
  containing Companion and Papilio ESP Bootloader v0.1.3. It is for initial
  setup or migration, not ordinary updates: provisioning overwrites settings.
- The package also includes the partition table, initial OTA data, partition
  CSV, ZIP bundle, and SHA-256 checksums.

## Validation

- Not yet hardware-tested on a Retrocade with `usb_host_hid` 1.2.1. The v2.2.5 patch was
  validated with a keyboard and a gamepad on a hub; this release removes that patch in
  favor of Espressif's own fix, so repeat that test before publishing.

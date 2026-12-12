# FPGA-Companion v2.2.5

Fixes a crash when a USB keyboard and a USB gamepad are connected together
through a hub. Each device worked alone, and the pair rebooted the ESP32
about every nine seconds.

## Fixed

- Both devices use IN endpoint 0x81. The `usb_host_hid` 1.0.0 component looked
  up a transfer's HID interface by endpoint address only, so the second
  device's first input report resolved to the other device's interface and
  failed `assert(get_hid_device_from_context(in_xfer) == iface->parent)`,
  which panics and reboots. The lookup now also matches the USB device. The
  patched component is vendored in `src/esp32/components/usb_host_hid`.

## Artifacts

- `fpga_companion-v2.2.5.bin` is the application for a loader-managed OTA slot.
  Installing it alone does not update the factory loader.
- `papilio-migration-v2.2.5-merged.bin` is a complete 4 MB provisioning image
  containing Companion and Papilio ESP Bootloader v0.1.3. It is for initial
  setup or migration, not ordinary updates: provisioning overwrites settings.
- The package also includes the partition table, initial OTA data, partition
  CSV, ZIP bundle, and SHA-256 checksums.

## Validation

- Root cause found on a Retrocade by decoding a saved panic backtrace
  (`assert` in `in_xfer_done`, `hid_host.c`, task "USB HID Host").
- With the patch, a hub carrying a keyboard and a DualShock 3 gamepad ran for
  more than two minutes with both devices enumerated and no reboot. Previously
  it panicked about nine seconds after every boot.
- The exact v2.2.5 release images have not been hardware-provisioned.

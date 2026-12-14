# MiSTeryNano FPGA Companion

The MiSTeryNano FPGA Companion implements support functions for FPGA
based retro computing projects like [MiSTeryNano
project](https://github.com/harbaum/MiSTeryNano). While the FPGA
typically implements the hardware of the retro machine itself the
Companion uses a microcontroller to add support for modern peripherals
like USB keyboard, mice and SD cards. It also implements an
on-screen-display menu to allow the user to configure the retro
machine.

The FPGA Companion replaces the MiSTeryNano firmware that was
formerly part of the [MiSTeryNano
project](https://github.com/harbaum/MiSTeryNano). It is also
used by the [NanoMig](https://github.com/harbaum/nanomig), the
[C64Nano](https://github.com/vossstef/tang_nano_20k_c64), the
[VIC20Nano](https://github.com/vossstef/VIC20Nano) and the
[A2600Nano](https://github.com/vossstef/A2600Nano).

## Supported MCUs

While the MiSTeryNano was initially designed with a BL616 MCU as the
support MCU the FPGA Companion introduces more flexibility and allows
to choose from different MCUs to act as the support MCU.  From the
FPGAs perspective these behave identical although not all MCUs may
support all functions to the same extent and e.g. the ESP32 is rather
limited when it comes to USB support.

Currently the FPGA Companion can be used with the following MCUs:

 - [M0S/BL616](https://wiki.sipeed.com/hardware/en/maixzero/m0s/m0s.html), see the [build instuctions](src/bl616), and
 - [Raspberry Pi Pico/RP2040](https://www.raspberrypi.com/documentation/microcontrollers/raspberry-pi-pico.html), see the [build instructions](src/rp2040)
 - [ESP32 S2/S3](https://www.espressif.com/en/products/socs/esp32-s2), see the [build instructions](src/esp32)

## Features and disadvantages of the different MCUs

The inital version of MiSTeryNano relied on the BL616 as a support
MCU.  Some shortcomings of that platform caused the code to be ported
to other MCUs which then may have their own advantages and
disadvantages.

### BL616

  - Pros
    - Very powerful Risc-V CPU
    - USB 2.0 highspeed host support
    - WiFi 6 support
    - Bluetooth 5.2 support
  - Cons
    - Limited SDK support
      - USB needs manual update of the CherryUSB stack
      - No classic Bluetooth support
      - Limited WiFi support

### RP2040

  - Pros
    - Powerful and well-supported SDK
    - Widely available and cheap
    - Fullspeed USB host support
  - Cons
    - No built-in bluetooth and WiFi support
      - Only available via seperate modules (e.g. on Pico(W))

### ESP32-S2/S3

  - Pros
    - Powerful and well-supported SDK
    - Widely available and cheap
    - Built-in Bluetooth and WiFi
  - Cons
    - Very limited USB host support
      - Only one device (no hub)
      - USB stack complex to use

## Papilio Retrocade release

The Papilio Retrocade ESP32-S3 release is `v2.2.7`. In this release the
Companion is an OTA application only; flashing, FPGA programming, and recovery
are provided by the [Papilio ESP Bootloader](https://github.com/Papilio-Labs/papilio-esp-bootloader).

Boards using the pre-Phase-6 layout must first be migrated once with the
`papilio-migration-v2.2.7-merged.bin` image from the release package. It bundles
Papilio ESP Bootloader v0.1.4, which adds read/write access to the FPGA flash
data area (for files such as the C64 drive ROMs). After
migration, install Companion updates through the bootloader-managed `ota_0`
and `ota_1` slots. See the bootloader's [OTA reference](https://github.com/Papilio-Labs/papilio-esp-bootloader/blob/main/docs/OTA_REFERENCE.md)
for the recovery and programming contract.

An OTA Companion application update does not replace the factory loader.
Boards already using the loader layout can update only the factory loader
with the [v0.1.4 release](https://github.com/Papilio-Labs/papilio-esp-bootloader/releases/tag/v0.1.4);
do not apply the full migration image merely to update an existing loader.

On ESP32 builds, the two-line OSD title bar shows USB Host mode on the first
line and WiFi connection state on the second; the current IP address is shown
when connected. The OSD opens automatically when no USB or Bluetooth keyboard
or controller is connected, hides when one connects, and reopens when the
last such device disconnects.

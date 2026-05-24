//
// core_nes.h
//

#ifndef CORE_NES_H
#define CORE_NES_H

#include <stdint.h>
#include "menu.h"

extern const char *core_nes_default_images[];
extern const unsigned char core_nes_keymap[];
extern const unsigned char core_nes_modifier[];
extern const char *core_nes_forms[];
extern menu_legacy_variable_t core_nes_variables[];

#ifdef ESP_PLATFORM
#include <ff.h>
/* Stream a NES ROM from an open FatFS file to the FPGA over UART using
 * the nes.py packet protocol. Sends the reset sequence, streams all bytes
 * as 0x37 packets, then tears down the UART driver.
 * Returns 0 on success, -1 on read error. */
int core_nes_stream_rom(FIL *f, unsigned long file_size);
#endif

#endif // CORE_NES_H

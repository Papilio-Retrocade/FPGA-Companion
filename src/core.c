/*
  core.c - Support for legacy cores
*/

#include "core.h"
#include "core_atarist.h"
#include "core_c64.h"
#include "core_vic20.h"
#include "core_amiga.h"
#include "core_atari2600.h"
#include "core_snes.h"
#include "core_nes.h"
#include "sysctrl.h"    // for core_id
#include "debug.h"

// Cores Companion has built-in (legacy) menus and keymaps for. Any other core
// (e.g. NanoApple2, core ID 0) brings its own menu XML and gets raw keys.
bool core_has_legacy_menu(void) {
  return core_id == CORE_ID_ATARI_ST || core_id == CORE_ID_C64 ||
    core_id == CORE_ID_VIC20 || core_id == CORE_ID_AMIGA ||
    core_id == CORE_ID_ATARI_2600 || core_id == CORE_ID_SNES ||
    core_id == CORE_ID_NES;
}

// Fallback for a core with neither a built-in menu nor menu XML: a minimal
// menu instead of NULL (v2.2.8 dereferenced NULL here and panicked).
static const char core_unknown_main_form[] =
  "Unknown core,;"
  "B,Reset,R;";
static const char *core_unknown_forms[] = { core_unknown_main_form };
static menu_legacy_variable_t core_unknown_variables[] = { { '\0', { 0 } } };

void core_set_default_images(void) {
  debugf("Setting core specific defaults");
  const char **images = NULL;
  
  if(core_id == CORE_ID_ATARI_ST)
    images = core_atarist_default_images;
  else if(core_id == CORE_ID_C64)
    images = core_c64_default_images;
  else if(core_id == CORE_ID_VIC20)
    images = core_vic20_default_images;
  else if(core_id == CORE_ID_AMIGA)
    images = core_amiga_default_images;
  else if(core_id == CORE_ID_ATARI_2600)
    images = core_atari2600_default_images;
  else if(core_id == CORE_ID_SNES)
    images = core_snes_default_images;
  else if(core_id == CORE_ID_NES)
    images = core_nes_default_images;
  else
    debugf("%s: unsupported core %d", __func__, core_id);

  if(images)
    for(int drive=0;images[drive];drive++)
      sdc_set_default(drive, images[drive]);
}

uint8_t core_map_key(uint8_t code) {
  if(core_id == CORE_ID_ATARI_ST)
    return core_atarist_keymap[code];
  if(core_id == CORE_ID_C64)
    return code;  // fpga64_keyboard.vhd decodes raw HID codes directly
  if(core_id == CORE_ID_VIC20)
    return core_vic20_keymap[code];
  if(core_id == CORE_ID_AMIGA)
    return core_amiga_keymap[code];
  if(core_id == CORE_ID_ATARI_2600)
    return core_atari2600_keymap[code];
  if(core_id == CORE_ID_SNES)
    return core_snes_keymap[code];
  if(core_id == CORE_ID_NES)
    return core_nes_keymap[code];

  // other cores: raw HID usage code (MiSTle passthrough). 7 bits, as the
  // cores decode usb_kbd[6:0] (NanoApple2 needs the numpad codes 0x5a-0x63)
  return code & 0x7f;
}

uint8_t core_map_modifier_key(uint8_t code) {
  if(core_id == CORE_ID_ATARI_ST)
    return core_atarist_modifier[code];
  if(core_id == CORE_ID_C64)
    return core_c64_modifier[code];
  if(core_id == CORE_ID_VIC20)
    return core_vic20_modifier[code];
  if(core_id == CORE_ID_AMIGA)
    return core_amiga_modifier[code];
  if(core_id == CORE_ID_ATARI_2600)
    return core_atari2600_modifier[code];
  if(core_id == CORE_ID_SNES)
    return core_snes_modifier[code];
  if(core_id == CORE_ID_NES)
    return core_nes_modifier[code];

  // other cores: modifier bit n is key code 0x68+n (MiSTle passthrough)
  return (code < 8) ? (0x68 + code) : 0;
}

const char **core_get_forms(void) {
  if(core_id == CORE_ID_ATARI_ST)
    return core_atarist_forms;
  if(core_id == CORE_ID_C64)
    return core_c64_forms;
  if(core_id == CORE_ID_VIC20)
    return core_vic20_forms;
  if(core_id == CORE_ID_AMIGA)
    return core_amiga_forms;
  if(core_id == CORE_ID_ATARI_2600)
    return core_atari2600_forms;
  if(core_id == CORE_ID_SNES)
    return core_snes_forms;
  if(core_id == CORE_ID_NES)
    return core_nes_forms;

  debugf("%s: no built-in menu for core %d", __func__, core_id);
  return core_unknown_forms;
}

menu_legacy_variable_t *core_get_variables(void) {
  if(core_id == CORE_ID_ATARI_ST)
    return core_atarist_variables;
  if(core_id == CORE_ID_C64)
    return core_c64_variables;
  if(core_id == CORE_ID_VIC20)
    return core_vic20_variables;
  if(core_id == CORE_ID_AMIGA)
    return core_amiga_variables;
  if(core_id == CORE_ID_ATARI_2600)
    return core_atari2600_variables;
  if(core_id == CORE_ID_SNES)
    return core_snes_variables;
  if(core_id == CORE_ID_NES)
    return core_nes_variables;

  debugf("%s: no built-in menu for core %d", __func__, core_id);
  return core_unknown_variables;
}

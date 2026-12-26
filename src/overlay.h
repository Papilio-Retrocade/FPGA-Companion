/*
  overlay.h - Companion-wide settings for the papilio_overlay status strip
  and debug panel (FPGA core value ids 's' and 'd').
*/
#ifndef OVERLAY_H
#define OVERLAY_H

#include "menu.h"
#include "config.h"

#define OVERLAY_ID_STATUS 's'   // 0 = off, 1 = on activity, 2 = always
#define OVERLAY_ID_DEBUG  'd'   // 0 = off, 1 = on

// load /companion.ini (call after the SD card is up)
void overlay_load(void);
// send both values to the core (call after core detection / every core switch)
void overlay_send(void);
// true for the ids this module owns
bool overlay_is_id(int id);
// a menu entry changed one of the values: keep it and write /companion.ini
void overlay_changed(int id, int value);
int overlay_get(int id);

// add the "Overlays" submenu to a built-in string menu. Returns heap copies
// of the forms and of the variables table; the core's own tables are untouched.
void overlay_extend_legacy(const char ***forms, menu_legacy_variable_t **vars);
// add the "Overlays" submenu to an XML menu (call before menu_setup_variables)
void overlay_extend_xml(config_t *cfg);

#endif

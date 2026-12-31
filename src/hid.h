/* hid.h */

#ifndef HID_H
#define HID_H

#include <stdbool.h>
#include "hidparser.h"

struct hid_kbd_state_S {
  unsigned char last_report[8];	
};

struct hid_mouse_state_S {
};

struct hid_joystick_state_S {
  unsigned char last_state;
  unsigned char js_index;
  unsigned char last_state_x;
  unsigned char last_state_y;
  unsigned char last_state_btn_extra;
  unsigned char last_select;
  unsigned char osd_neutral;
};

typedef union {
  struct hid_kbd_state_S kbd;
  struct hid_mouse_state_S mouse;
  struct hid_joystick_state_S joystick;  
} hid_state_t;

void hid_parse(const hid_report_t *report, hid_state_t *state, uint8_t const* data, uint16_t len);
void hid_input_device_connected(uint8_t type);
void hid_input_device_disconnected(uint8_t type);
bool hid_input_device_present(void);

void kbd_parse(const hid_report_t *report, struct hid_kbd_state_S *state, const unsigned char *buffer, int nbytes);
void mouse_parse(const hid_report_t *report, struct hid_mouse_state_S *state, const unsigned char *buffer, int nbytes);
void joystick_parse(const hid_report_t *report, struct hid_joystick_state_S *state, const unsigned char *buffer, int nbytes);

void hid_handle_event(void);

uint8_t hid_allocate_joystick(void);
void hid_release_joystick(uint8_t idx);

#ifdef ESP_PLATFORM
// Synthesize keypresses for a plain-ASCII string over the same SPI keyboard
// path a real USB/BLE keyboard uses, so firmware or a network client can
// type into the core with no physical keyboard. While the OSD is open,
// Return/Space select the highlighted entry instead.
void hid_type_string(const char *str);

// Drive the OSD menu the way F12 / cursor keys / Enter do on a real
// keyboard. Case-insensitive commands: osd (toggle), show, hide, up, down,
// left, right, select, pgup, pgdn. Returns false for an unknown command.
bool hid_send_menu_command(const char *cmd);
#endif

#endif // HID_H

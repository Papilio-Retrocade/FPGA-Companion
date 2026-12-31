// hid.c

#include "hid.h"
#include "debug.h"
#include "sysctrl.h"
#include "core.h"
#include "osd.h"
#include "menu.h"

#include "mcu_hw.h"

#include <string.h>  // for memcpy
#ifdef ESP_PLATFORM
#include <strings.h>  // for strcasecmp
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"  // for vTaskDelay in hid_type_string()
#include "freertos/timers.h"
#else
#include <FreeRTOS.h>
#include <timers.h>
#endif

// keep a map of joysticks to be able to report
// them individually
static void osd_hold_reset(void);
static uint8_t joystick_map = 0;
static uint16_t input_device_count = 0;
#ifdef ESP_PLATFORM
static portMUX_TYPE input_device_mux = portMUX_INITIALIZER_UNLOCKED;
#endif

static bool hid_type_is_menu_input(uint8_t type) {
  return type == REPORT_TYPE_KEYBOARD || type == REPORT_TYPE_JOYSTICK;
}

void hid_input_device_connected(uint8_t type) {
  if(!hid_type_is_menu_input(type)) return;

#ifdef ESP_PLATFORM
  portENTER_CRITICAL(&input_device_mux);
#endif
  bool was_present = input_device_count != 0;
  input_device_count++;
#ifdef ESP_PLATFORM
  portEXIT_CRITICAL(&input_device_mux);
#endif
  if(!was_present) menu_notify(MENU_EVENT_INPUT_CHANGED);
}

void hid_input_device_disconnected(uint8_t type) {
  if(!hid_type_is_menu_input(type)) return;

#ifdef ESP_PLATFORM
  portENTER_CRITICAL(&input_device_mux);
#endif
  if(input_device_count == 0) {
#ifdef ESP_PLATFORM
    portEXIT_CRITICAL(&input_device_mux);
#endif
    return;
  }
  input_device_count--;
#ifdef ESP_PLATFORM
  bool no_devices = input_device_count == 0;
  portEXIT_CRITICAL(&input_device_mux);
#else
  bool no_devices = input_device_count == 0;
#endif
  if(no_devices) menu_notify(MENU_EVENT_INPUT_CHANGED);
}

bool hid_input_device_present(void) {
#ifdef ESP_PLATFORM
  portENTER_CRITICAL(&input_device_mux);
#endif
  bool present = input_device_count != 0;
#ifdef ESP_PLATFORM
  portEXIT_CRITICAL(&input_device_mux);
#endif
  return present;
}

uint8_t hid_allocate_joystick(void) {
  uint8_t idx;
  for(idx=0;joystick_map & (1<<idx);idx++);
  joystick_map |= (1<<idx);
  usb_debugf("Allocating joystick %d (map = %02x)", idx, joystick_map);
  return idx;
}

void hid_release_joystick(uint8_t idx) {
  joystick_map &= ~(1<<idx);
  osd_hold_reset();   // a pad that vanishes mid-hold must not open the menu
  usb_debugf("Releasing joystick %d (map = %02x)", idx, joystick_map);
}
  
static void kbd_tx(uint8_t byte) {
  mcu_hw_spi_begin();
  mcu_hw_spi_tx_u08(SPI_TARGET_HID);
  mcu_hw_spi_tx_u08(SPI_HID_KEYBOARD);
  mcu_hw_spi_tx_u08(byte);
  mcu_hw_spi_end();
}

#ifdef ESP_PLATFORM
// Network keyboard (POST /type in net_recovery.c). Ported from the unmerged
// Aug 2026 branch feature/c64-autotype-load-run, where it lived in the
// since-removed ota_server.c.

// Map an ASCII character to a USB HID keyboard usage code + whether left
// shift is needed to produce it. Covers letters, digits, Return/Space/DEL
// and the symbols needed to type BASIC commands.
//
// NOTE: for the C64 core, core_map_key() is an identity passthrough -- these
// raw HID codes go straight into core_c64.c's keymap table, which remaps PC
// key *positions* to C64 symbols (it is NOT a USB-HID-to-ASCII table). Per
// that table: HID 0x34 (PC ') -> C64 ';', HID 0x33 (PC ;) -> C64 ':', HID
// 0x30 (PC ]) -> C64 '*'. The C64 has no quote key: '"' is SHIFT+2 (HID 0x1F),
// as on real hardware.
static bool ascii_to_hid(char c, uint8_t *code, bool *shift) {
  *shift = false;
  if(c >= 'a' && c <= 'z') c -= ('a' - 'A');  // fold to upper; C64 unshifted = uppercase
  if(c >= 'A' && c <= 'Z') { *code = 0x04 + (c - 'A'); return true; }
  if(c >= '1' && c <= '9') { *code = 0x1E + (c - '1'); return true; }
  if(c == '0')             { *code = 0x27; return true; }
  switch(c) {
    case '\r': case '\n': *code = 0x28; return true;  // return/enter
    case '\x08':          *code = 0x2A; return true;  // backspace (C64: DEL)
    case ' ':             *code = 0x2C; return true;  // space
    case ',':             *code = 0x36; return true;
    case '.':             *code = 0x37; return true;
    case '/':             *code = 0x38; return true;
    case '-':             *code = 0x2D; return true;
    case '=':             *code = 0x2E; return true;
    case ';':             *code = 0x34; return true;  // C64 ';' via PC ' key position
    case ':':             *code = 0x33; return true;  // C64 ':' via PC ; key position
    case '*':  *code = 0x30; return true;                 // C64 '*' via PC ] key position
  }
  // C64 shifted digits: Shift+1..9 type ! " # $ % & ' ( ) (e.g. LOAD"$",8)
  static const char shifted_digits[] = "!\"#$%&'()";
  const char *d = strchr(shifted_digits, c);
  if(c && d) { *code = 0x1E + (d - shifted_digits); *shift = true; return true; }
  return false;
}

// Hold/gap timings tuned for the FPGA keyboard-matrix scan rate: each
// discrete press/release must register reliably.
#define NETKBD_KEY_HOLD_MS 30
#define NETKBD_KEY_GAP_MS  30

void hid_type_string(const char *str) {
  for(const char *p = str; *p; p++) {
    // Mirror kbd_parse(): while the OSD is open, Return/Space select the
    // highlighted menu entry instead of being typed into the core.
    if((*p == '\r' || *p == '\n' || *p == ' ') && osd_is_visible()) {
      menu_notify(MENU_EVENT_SELECT);
      continue;
    }

    uint8_t code;
    bool shift;
    if(!ascii_to_hid(*p, &code, &shift)) continue;  // skip unmapped characters

    uint8_t mapped = core_map_key(code);
    if(!mapped) continue;  // current core has no mapping for this key

    if(shift) kbd_tx(core_map_modifier_key(1));  // left shift down
    kbd_tx(mapped);
    vTaskDelay(pdMS_TO_TICKS(NETKBD_KEY_HOLD_MS));
    kbd_tx(0x80 | mapped);
    if(shift) kbd_tx(0x80 | core_map_modifier_key(1));  // left shift up
    vTaskDelay(pdMS_TO_TICKS(NETKBD_KEY_GAP_MS));
  }
}

bool hid_send_menu_command(const char *cmd) {
  unsigned long msg;
  if(!strcasecmp(cmd, "osd"))         msg = osd_is_visible() ? MENU_EVENT_HIDE : MENU_EVENT_SHOW;
  else if(!strcasecmp(cmd, "show"))   msg = MENU_EVENT_SHOW;
  else if(!strcasecmp(cmd, "hide"))   msg = MENU_EVENT_HIDE;
  else if(!strcasecmp(cmd, "up"))     msg = MENU_EVENT_UP;
  else if(!strcasecmp(cmd, "down"))   msg = MENU_EVENT_DOWN;
  else if(!strcasecmp(cmd, "left"))   msg = MENU_EVENT_LEFT;
  else if(!strcasecmp(cmd, "right"))  msg = MENU_EVENT_RIGHT;
  else if(!strcasecmp(cmd, "select")) msg = MENU_EVENT_SELECT;
  else if(!strcasecmp(cmd, "pgup"))   msg = MENU_EVENT_PGUP;
  else if(!strcasecmp(cmd, "pgdn"))   msg = MENU_EVENT_PGDOWN;
  else return false;

  menu_notify(msg);
  return true;
}
#endif // ESP_PLATFORM

// the c64 core can use the numerical pad on the keyboard to
// emulate a joystick
static void kbd_num2joy(char state, unsigned char code) {
  static unsigned char kbd_joy_state = 0;
  static unsigned char kbd_joy_state_last = 0;
  
  // mapping:
  // keycode 5a = KP 2 = down
  // keycode 5c = KP 4 = left
  // keycode 5e = KP 6 = right
  // keycode 60 = KP 8 = up
  // keycode 62 = KP 0 = fire
  // keycode 63 = KP . and delete = 2nd trigger button
  // keycode 44 = F11 = Restore Key
  // keycode 4b = Page Up = Tape Play Key
  
  if(state == 0)
    // start parsing a new set of keys
    kbd_joy_state = 0;
  else if(state == 1) {
    // collect key/btn states
    if(code == 0x5e) kbd_joy_state |= 0x01;
    if(code == 0x5c) kbd_joy_state |= 0x02;
    if(code == 0x5a) kbd_joy_state |= 0x04;
    if(code == 0x60) kbd_joy_state |= 0x08;
    if(code == 0x62) kbd_joy_state |= 0x10;
    if(code == 0x63) kbd_joy_state |= 0x20;
    if(code == 0x44) kbd_joy_state |= 0x40;
    if(code == 0x4b) kbd_joy_state |= 0x80;
  } else if(state == 2) {
    // submit if state has changed
    if(kbd_joy_state != kbd_joy_state_last) {
      
      usb_debugf("KP Joy: %02x\r\n", kbd_joy_state);
  
      mcu_hw_spi_begin();
      mcu_hw_spi_tx_u08(SPI_TARGET_HID);
      mcu_hw_spi_tx_u08(SPI_HID_JOYSTICK);
      mcu_hw_spi_tx_u08(0x80);  // report this as joystick 0x80 as js0-x are USB joysticks
      mcu_hw_spi_tx_u08(kbd_joy_state);
      mcu_hw_spi_end();
      
      kbd_joy_state_last = kbd_joy_state;
    }
  }
}
  
void kbd_parse(__attribute__((unused)) const hid_report_t *report, struct hid_kbd_state_S *state,
	       const unsigned char *buffer, int nbytes) {
  // we expect boot mode packets which are at least 8 bytes long
  if(nbytes < 8) return;
  
  // check if modifier have changed
  if((buffer[0] != state->last_report[0]) && !osd_is_visible()) {
    for(int i=0;i<8;i++) {
      if(core_map_modifier_key(i)) {      
	// modifier released?
	if((state->last_report[0] & (1<<i)) && !(buffer[0] & (1<<i)))
	  kbd_tx(0x80 | core_map_modifier_key(i));
	// modifier pressed?
	if(!(state->last_report[0] & (1<<i)) && (buffer[0] & (1<<i)))
	  kbd_tx(core_map_modifier_key(i));
      }
    }
  } 
  
  // prepare for parsing numpad joystick
  if(core_id == CORE_ID_C64||core_id == CORE_ID_VIC20||core_id == CORE_ID_ATARI_2600) kbd_num2joy(0, 0);
  
  // check if regular keys have changed
  for(int i=0;i<6;i++) {
    // C64 uses some keys for joystick emulation
    if(core_id == CORE_ID_C64||core_id == CORE_ID_VIC20||core_id == CORE_ID_ATARI_2600) kbd_num2joy(1, buffer[2+i]);
    
    if(buffer[2+i] != state->last_report[2+i]) {
      // key released?
      if(state->last_report[2+i] && !osd_is_visible() )
	kbd_tx(0x80 | core_map_key(state->last_report[2+i]));
      
      // key pressed?
      if(buffer[2+i])  {
	static unsigned long msg;
	msg = 0;
	
	// F12 toggles the OSD state. Therefore F12 must never be forwarded
	// to the core and thus must have an empty entry in the keymap. ESC
	// can only close the OSD.

	// Caution: Since the OSD closes on the press event, the following
	// release event will be sent into the core. The core should thus
	// cope with release events that did not have a press event before
	if(buffer[2+i] == 0x45 || (osd_is_visible() && buffer[2+i] == 0x29) )
	  msg = osd_is_visible()?MENU_EVENT_HIDE:MENU_EVENT_SHOW;
	else {
	  if(!osd_is_visible())
	    kbd_tx(core_map_key(buffer[2+i]));
	  else {
	    // check if cursor up/down or space has been pressed
	    if(buffer[2+i] == 0x51) msg = MENU_EVENT_DOWN;      
	    if(buffer[2+i] == 0x52) msg = MENU_EVENT_UP;
	    if(buffer[2+i] == 0x4e) msg = MENU_EVENT_PGDOWN;      
	    if(buffer[2+i] == 0x4b) msg = MENU_EVENT_PGUP;
	    if((buffer[2+i] == 0x2c) || (buffer[2+i] == 0x28))
	      msg = MENU_EVENT_SELECT;
	  }
	}

	// send message to menu task
	if(msg) menu_notify(msg);
      }   
    }
  }
  memcpy(state->last_report, buffer, 8);

  // check if numpad joystick has changed state and send message if so
  if(core_id == CORE_ID_C64||core_id == CORE_ID_VIC20||core_id == CORE_ID_ATARI_2600) kbd_num2joy(2, 0);
}

// collect bits from byte stream and assemble them into a signed word
static uint16_t collect_bits(const uint8_t *p, uint16_t offset, uint8_t size, bool is_signed) {
  // mask unused bits of first byte
  uint8_t mask = 0xff << (offset&7);
  uint8_t byte = offset/8;
  uint8_t bits = size;
  uint8_t shift = offset&7;
  
  //  iusb_debugf("0 m:%x by:%d bi=%d sh=%d ->", mask, byte, bits, shift);
  uint16_t rval = (p[byte++] & mask) >> shift;
  mask = 0xff;
  shift = 8-shift;
  bits -= shift;
  
  // first byte already contained more bits than we need
  if(shift > size) {
    // mask unused bits
    rval &= (1<<size)-1;
  } else {
    // further bytes if required
    while(bits) {
      mask = (bits<8)?(0xff>>(8-bits)):0xff;
      rval += (p[byte++] & mask) << shift;
      shift += 8;
      bits -= (bits>8)?8:bits;
    }
  }
  
  if(is_signed) {
    // do sign expansion
    uint16_t sign_bit = 1<<(size-1);
    if(rval & sign_bit) {
      while(sign_bit) {
	rval |= sign_bit;
	sign_bit <<= 1;
      }
    }
  }
  
  return rval;
}

void mouse_parse(const hid_report_t *report, __attribute__((unused)) struct hid_mouse_state_S *state,
		 const unsigned char *buffer, int nbytes) {
  // we expect at least three bytes:
  if(nbytes < 3) return;
  
  // collect info about the two axes
  int a[2];
  for(int i=0;i<2;i++) {  
    bool is_signed = report->joystick_mouse.axis[i].logical.min > 
      report->joystick_mouse.axis[i].logical.max;

    a[i] = collect_bits(buffer, report->joystick_mouse.axis[i].offset, 
			report->joystick_mouse.axis[i].size, is_signed);
  }

  // ... and two buttons
  uint8_t btns = 0;
  for(int i=0;i<2;i++)
    if(buffer[report->joystick_mouse.button[i].byte_offset] & 
       report->joystick_mouse.button[i].bitmask)
      btns |= (1<<i);

  mcu_hw_spi_begin();
  mcu_hw_spi_tx_u08(SPI_TARGET_HID);
  mcu_hw_spi_tx_u08(SPI_HID_MOUSE);
  mcu_hw_spi_tx_u08(btns);
  mcu_hw_spi_tx_u08(a[0]);
  mcu_hw_spi_tx_u08(a[1]);
  mcu_hw_spi_end();
}

static bool joy_btn(const hid_report_t *r, const unsigned char *b, int i) {
  return r->joystick_mouse.button[i].bitmask &&
    (b[r->joystick_mouse.button[i].byte_offset] & r->joystick_mouse.button[i].bitmask);
}

// Holding Select+Start (nothing else pressed) for OSD_HOLD_MS opens/closes the OSD.
// Select and Start keep reaching the core during the hold. The hold is timed with a
// one-shot timer since BLE pads send no reports while nothing changes.
#define OSD_HOLD_MS 1000
static TimerHandle_t osd_hold_timer = NULL;
static const void *osd_hold_owner = NULL;   // pad that currently runs the hold

static void osd_hold_cb(__attribute__((unused)) TimerHandle_t t) {
  menu_notify(osd_is_visible() ? MENU_EVENT_HIDE : MENU_EVENT_SHOW);
}

static void osd_hold_reset(void) {
  osd_hold_owner = NULL;
  if(osd_hold_timer) xTimerStop(osd_hold_timer, 0);
}

static void osd_hold_update(const void *owner, bool held) {
  if(!osd_hold_timer)
    osd_hold_timer = xTimerCreate("osdhold", pdMS_TO_TICKS(OSD_HOLD_MS), pdFALSE, NULL, osd_hold_cb);
  if(!osd_hold_timer) return;
  if(held) {
    if(!osd_hold_owner) {
      osd_hold_owner = owner;
      xTimerStart(osd_hold_timer, 0);
    }
  } else if(osd_hold_owner == owner) {
    osd_hold_owner = NULL;
    xTimerStop(osd_hold_timer, 0);
  }
}

void joystick_parse(const hid_report_t *report, struct hid_joystick_state_S *state,
		    const unsigned char *buffer, __attribute__((unused)) int nbytes) {
  //  usb_debugf("joystick: %d %02x %02x %02x %02x", nbytes,
  //  	 buffer[0]&0xff, buffer[1]&0xff, buffer[2]&0xff, buffer[3]&0xff);

  // collect info about the two axes
  int a[2];
  for(int i=0;i<2;i++) {  
    bool is_signed = report->joystick_mouse.axis[i].logical.min > 
      report->joystick_mouse.axis[i].logical.max;
    
    a[i] = collect_bits(buffer, report->joystick_mouse.axis[i].offset, 
			report->joystick_mouse.axis[i].size, is_signed);
  }

  // Layout: Xbox style pads (BLE Xbox) have a hat with a non-zero minimum.
  // Their buttons are numbered A=0 B=1 X=3 Y=4 LB=6 RB=7 View=10 Menu=11
  // LS=13 RS=14, so buttons 4-7 are NOT a D-pad there and 12-15 are not
  // the face buttons. Everything else keeps the DS3 style layout below.
  const bool xbox_layout = report->joystick_mouse.hat.size &&
                           report->joystick_mouse.hat.logical.min > 0;
  // PS4/PS5 style pads (DualShock 4, DualSense, over Bluetooth): hat starting at 0 and
  // 14-15 buttons, so button 13 exists but 15 does not (a DS3 reports 16+). Button order:
  // Square=0 Cross=1 Circle=2 Triangle=3 L1=4 R1=5 L2=6 R2=7 Share=8 Options=9
  // L3=10 R3=11 PS=12 Touchpad=13. From the documented descriptor, not yet tested
  // on a real pad.
  const bool ps_layout = !xbox_layout && report->joystick_mouse.hat.size &&
                         report->joystick_mouse.button[13].bitmask &&
                         !report->joystick_mouse.button[15].bitmask;
  unsigned char joy = 0;
  if(xbox_layout || ps_layout) {
    static const uint8_t xbox_face[4] = { 0, 1, 3, 4 };  // A B X Y
    static const uint8_t ps_face[4]   = { 1, 2, 0, 3 };  // Cross Circle Square Triangle
    const uint8_t *face = xbox_layout ? xbox_face : ps_face;
    for(int i=0;i<4;i++)
      if(joy_btn(report, buffer, face[i])) joy |= (0x10<<i);
  } else {
    // ... four action buttons (buttons 12-15: e.g. Triangle/Circle/Cross/Square on DS3)
    for(int i=12;i<16;i++)
      if(joy_btn(report, buffer, i)) joy |= (0x10<<(i-12));
    // fall back to buttons 0-3 if no action buttons were parsed (simpler controllers)
    if(!joy)
      for(int i=0;i<4;i++)
        if(joy_btn(report, buffer, i)) joy |= (0x10<<i);

    // ... D-pad buttons (4-7) drive directions: up, right, down, left
    // (common on DS3/Sixaxis)
    static const uint8_t dpad_joy[4] = { 0x08, 0x01, 0x04, 0x02 }; // up, right, down, left
    for(int i=0;i<4;i++)
      if(joy_btn(report, buffer, i+4)) joy |= dpad_joy[i];
  }

  // HAT switch → directions (e.g. Xbox BLE dpad)
  // When hat_min > 0, the minimum value is center/neutral (Xbox-style: min=1=neutral, 2-8=directions).
  // When hat_min == 0, values above hat_max are neutral (PS-style: 0-7=directions, 0xF=neutral).
  if(report->joystick_mouse.hat.size) {
    int hat_val = collect_bits(buffer, report->joystick_mouse.hat.offset,
                               report->joystick_mouse.hat.size, false);
    int hat_min = report->joystick_mouse.hat.logical.min;
    int hat_max = report->joystick_mouse.hat.logical.max;
    int pos = -1;
    if(hat_min > 0) {
      // Xbox-style: neutral=0 (below logical min); hat_min..hat_max = N,NE,E,SE,S,SW,W,NW
      if(hat_val >= hat_min && hat_val <= hat_max)
        pos = hat_val - hat_min;
    } else {
      // PS/standard: values in [min, max] are N,NE,E,SE,S,SW,W,NW; outside range = neutral
      if(hat_val >= hat_min && hat_val <= hat_max)
        pos = hat_val - hat_min;
    }
    if(pos >= 0 && pos < 8) {
      static const uint8_t hat_to_joy[8] = {
        0x08,       // N  = up
        0x08|0x01,  // NE = up+right
        0x01,       // E  = right
        0x04|0x01,  // SE = down+right
        0x04,       // S  = down
        0x04|0x02,  // SW = down+left
        0x02,       // W  = left
        0x08|0x02,  // NW = up+left
      };
      joy |= hat_to_joy[pos];
    }
  }

  { // log which parsed button numbers are pressed (pad button table)
    static uint16_t dbg_last = 0;
    uint16_t m = 0;
    for(int i=0;i<16;i++)
      if(joy_btn(report, buffer, i)) m |= 1<<i;
    if(m != dbg_last) {
      dbg_last = m;
      usb_debugf("JOYBTN: mask %04x layout %s", m, xbox_layout ? "xbox" : ps_layout ? "ps" : "other");
    }
  }

  // Extra buttons as the cores read them: bit0 = L, bit1 = R, bit2 = Select,
  // bit3 = Start. No pad button is ever swallowed: what the pad sends as
  // Select and Start reaches the core, the OSD is opened by holding them.
  unsigned char btn_extra = 0;
  int sel_idx = -1;   // optional extra OSD toggle button (Home/Guide where the pad has one)
  if(xbox_layout) {
    if(joy_btn(report, buffer, 6))  btn_extra |= 1;   // LB -> L
    if(joy_btn(report, buffer, 7))  btn_extra |= 2;   // RB -> R
    if(joy_btn(report, buffer, 10)) btn_extra |= 4;   // View -> Select
    if(joy_btn(report, buffer, 11)) btn_extra |= 8;   // Menu -> Start
    if(report->joystick_mouse.button[12].bitmask) sel_idx = 12;  // Xbox/Guide button
  } else if(ps_layout) {
    if(joy_btn(report, buffer, 4))  btn_extra |= 1;   // L1 -> L
    if(joy_btn(report, buffer, 5))  btn_extra |= 2;   // R1 -> R
    if(joy_btn(report, buffer, 8))  btn_extra |= 4;   // Share -> Select
    if(joy_btn(report, buffer, 9))  btn_extra |= 8;   // Options -> Start
    sel_idx = 12;                                     // PS button toggles the menu
  } else {
    // DS3 style: buttons 8-11 are forwarded as they are. PS4/PS5 BLE Options
    // (button 9) still toggles the OSD, but is forwarded as well.
    for(int i=8;i<12;i++)
      if(joy_btn(report, buffer, i)) btn_extra |= (1<<(i-8));
    sel_idx = report->joystick_mouse.button[9].bitmask  ? 9 :
              report->joystick_mouse.button[8].bitmask  ? 8 : -1;
  }

  // Map axis to digital directions, scaled to logical range (supports 8-bit and 16-bit axes)
  int ax_max = report->joystick_mouse.axis[0].logical.max;
  int ay_max = report->joystick_mouse.axis[1].logical.max;
  if(ax_max < 1) ax_max = 255;
  if(ay_max < 1) ay_max = 255;
  if(a[0] > ax_max * 3 / 4) joy |= 0x01;  // right
  if(a[0] < ax_max / 4)     joy |= 0x02;  // left
  if(a[1] > ay_max * 3 / 4) joy |= 0x04;  // down
  if(a[1] < ay_max / 4)     joy |= 0x08;  // up

  // Normalize axes to 0-255 for SPI and apply proportional deadzone
  int ax_center = ax_max / 2;
  int ay_center = ay_max / 2;
  int ax_dead = ax_max / 16;
  int ay_dead = ay_max / 16;
  int ax_raw = (a[0] > ax_center - ax_dead && a[0] < ax_center + ax_dead) ? ax_center : a[0];
  int ay_raw = (a[1] > ay_center - ay_dead && a[1] < ay_center + ay_dead) ? ay_center : a[1];
  uint8_t ax = (ax_max > 255) ? (uint8_t)((ax_raw * 255 + ax_max / 2) / ax_max) : (uint8_t)ax_raw;
  uint8_t ay = (ay_max > 255) ? (uint8_t)((ay_raw * 255 + ay_max / 2) / ay_max) : (uint8_t)ay_raw;

  unsigned char sel_btn = (sel_idx >= 0 && joy_btn(report, buffer, sel_idx)) ? 1 : 0;
  if(sel_btn && !state->last_select)
    menu_notify(osd_is_visible() ? MENU_EVENT_HIDE : MENU_EVENT_SHOW);
  state->last_select = sel_btn;

  // Select+Start held with nothing else pressed (L+R+Select+Start is the soft
  // reset of SNES games and must not open the menu)
  osd_hold_update(state, (btn_extra == 0x0c) && (joy == 0));

  // When OSD is open, route gamepad inputs to menu navigation
  if(osd_is_visible()) {
    if(!state->osd_neutral) {
      // release everything in the core so no button stays stuck while the menu is open
      state->osd_neutral = 1;
      mcu_hw_spi_begin();
      mcu_hw_spi_tx_u08(SPI_TARGET_HID);
      mcu_hw_spi_tx_u08(SPI_HID_JOYSTICK);
      mcu_hw_spi_tx_u08(state->js_index);
      mcu_hw_spi_tx_u08(0);
      mcu_hw_spi_tx_u08(ax);
      mcu_hw_spi_tx_u08(ay);
      mcu_hw_spi_tx_u08(0);
      mcu_hw_spi_end();
    }
    unsigned char newly_pressed = joy & ~state->last_state;
    if(newly_pressed & 0x08) menu_notify(MENU_EVENT_UP);
    if(newly_pressed & 0x04) menu_notify(MENU_EVENT_DOWN);
    if(newly_pressed & 0x02) menu_notify(MENU_EVENT_LEFT);
    if(newly_pressed & 0x01) menu_notify(MENU_EVENT_RIGHT);
    if(newly_pressed & (0x40|0x10)) menu_notify(MENU_EVENT_SELECT); // Cross(PS)/A(Xbox)
    if(newly_pressed & 0x20) menu_notify(MENU_EVENT_HIDE);   // Circle(PS)/B(Xbox)
    state->last_state = joy;
    state->last_state_x = ax;
    state->last_state_y = ay;
    state->last_state_btn_extra = btn_extra;
    return;
  }
  state->osd_neutral = 0;

  if((joy != state->last_state) || 
     (ax != state->last_state_x) || 
     (ay != state->last_state_y) || 
     (btn_extra != state->last_state_btn_extra))  {
    state->last_state = joy;
    state->last_state_x = ax;
    state->last_state_y = ay;
    state->last_state_btn_extra = btn_extra;
    // usb_debugf("JOY%d: D %02x A0 %02x A1 %02x B %02x", state->js_index, joy, ax, ay, btn_extra);

    mcu_hw_spi_begin();
    mcu_hw_spi_tx_u08(SPI_TARGET_HID);
    mcu_hw_spi_tx_u08(SPI_HID_JOYSTICK);
    mcu_hw_spi_tx_u08(state->js_index);
    mcu_hw_spi_tx_u08(joy);
    mcu_hw_spi_tx_u08(ax); // e.g. gamepad X
    mcu_hw_spi_tx_u08(ay); // e.g. gamepad Y
    mcu_hw_spi_tx_u08(btn_extra); // e.g. gamepad extra buttons
    mcu_hw_spi_end();
  }
}

void rii_joy_parse(const unsigned char *buffer) {
  unsigned char b = 0;
  if(buffer[0] == 0xcd && buffer[1] == 0x00) b = 0x10;      // cd == play/pause  -> center
  if(buffer[0] == 0xe9 && buffer[1] == 0x00) b = 0x08;      // e9 == V+          -> up
  if(buffer[0] == 0xea && buffer[1] == 0x00) b = 0x04;      // ea == V-          -> down
  if(buffer[0] == 0xb6 && buffer[1] == 0x00) b = 0x02;      // b6 == skip prev   -> left
  if(buffer[0] == 0xb5 && buffer[1] == 0x00) b = 0x01;      // b5 == skip next   -> right

  usb_debugf("RII Joy: %02x %02x", 0, b);
  
  mcu_hw_spi_begin();
  mcu_hw_spi_tx_u08(SPI_TARGET_HID);
  mcu_hw_spi_tx_u08(SPI_HID_JOYSTICK);
  mcu_hw_spi_tx_u08(0);  // Rii joystick always report as joystick 0
  mcu_hw_spi_tx_u08(b);
  mcu_hw_spi_end();
}

void hid_parse(const hid_report_t *report, hid_state_t *state, uint8_t const* data, uint16_t len) {
  if(!len) return;

  // the following is a hack for the Rii keyboard/touch combos to use the
  // left top multimedia pad as a joystick. These special keys are sent
  // via the mouse/touchpad part
  if(report->report_id_present &&
     report->type == REPORT_TYPE_MOUSE &&
     len == 3 &&
     data[0] != report->report_id) {
    rii_joy_parse(data+1);
    return;
  }

  // check and skip report id if present
  // Use >= so that devices sending larger-than-expected reports (e.g. DS3)
  // are still parsed — extra bytes at the end are simply ignored.
  if(report->report_id_present && (len-1 >= report->report_size)) {
    if(data[0] != report->report_id) {
      usb_debugf("FAIL %d != %d", data[0], report->report_id);
      return;
    }
        
    // skip report id
    data++; len--;
  }
  
  if(len >= report->report_size) {
    if(report->type == REPORT_TYPE_KEYBOARD)
      kbd_parse(report, &state->kbd, data, len);
    
    if(report->type == REPORT_TYPE_MOUSE)
      mouse_parse(report, &state->mouse, data, len);
    
    if(report->type == REPORT_TYPE_JOYSTICK)
      joystick_parse(report, &state->joystick, data, len);
  }
}

// hid event triggered by FPGA
void hid_handle_event(void) {
  mcu_hw_spi_begin();
  mcu_hw_spi_tx_u08(SPI_TARGET_HID);
  mcu_hw_spi_tx_u08(SPI_HID_GET_DB9);
  mcu_hw_spi_tx_u08(0x00);
  uint8_t db9 = mcu_hw_spi_tx_u08(0x00);
  mcu_hw_spi_end();

  debugf("DB9: %02x", db9);
}

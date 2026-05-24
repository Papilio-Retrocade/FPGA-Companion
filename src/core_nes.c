/*
  core_nes.c

  NES specific menus and input mapping
*/

#include "core_nes.h"
#include "sdc.h"
#include "debug.h"

#ifdef ESP_PLATFORM
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "driver/uart.h"

#define NES_UART_NUM      UART_NUM_1
#define NES_UART_TX_GPIO  43      /* ESP32-S3 SuperMini TX pad -> FPGA E14 */
#define NES_UART_RX_GPIO  44      /* ESP32-S3 SuperMini RX pad <- FPGA C9  */
#define NES_UART_BAUD     921600

/* Format one UART packet matching nes.py formatPacket().
 * n must be 1..256 (256 encodes as 0x00 on the wire).
 * out must hold at least n+3 bytes. Returns total packet length. */
static int nes_uart_format_packet(uint8_t *out, uint8_t address,
                                  const uint8_t *data, int n)
{
    uint8_t sum = 0;
    for (int i = 0; i < n; i++) sum += data[i];
    uint8_t cksum = (uint8_t)((address + n + sum) & 0xFF);
    out[0] = (uint8_t)((-cksum) & 0xFF);
    out[1] = address;
    out[2] = (uint8_t)(n & 0xFF);
    memcpy(out + 3, data, n);
    return 3 + n;
}

int core_nes_stream_rom(FIL *f, unsigned long file_size)
{
    debugf("NES: streaming %lu bytes to FPGA via UART @ %d baud",
           file_size, NES_UART_BAUD);

    const uart_config_t uart_cfg = {
        .baud_rate = NES_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity    = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
    };
    uart_driver_install(NES_UART_NUM, 256, 0, 0, NULL, 0);
    uart_param_config(NES_UART_NUM, &uart_cfg);
    uart_set_pin(NES_UART_NUM, NES_UART_TX_GPIO, NES_UART_RX_GPIO,
                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

    uint8_t pkt[259];   /* 3 header + 256 max data */
    int pkt_len;

    /* Reset: 0x35 <- 0x01, then 0x35 <- 0x00 (same as nes.py) */
    const uint8_t rst1[] = {0x01};
    const uint8_t rst0[] = {0x00};
    pkt_len = nes_uart_format_packet(pkt, 0x35, rst1, 1);
    uart_write_bytes(NES_UART_NUM, pkt, pkt_len);
    pkt_len = nes_uart_format_packet(pkt, 0x35, rst0, 1);
    uart_write_bytes(NES_UART_NUM, pkt, pkt_len);

    vTaskDelay(pdMS_TO_TICKS(100));

    /* Stream ROM data in up to 256-byte chunks to address 0x37 */
    uint8_t chunk[256];
    unsigned long remaining = file_size;
    unsigned int cnt;

    while (remaining > 0) {
        unsigned int to_read = remaining < 256 ? (unsigned int)remaining : 256;
        if (f_read(f, chunk, to_read, &cnt) != FR_OK || cnt == 0) {
            debugf("NES: file read error (%lu bytes left)", remaining);
            uart_driver_delete(NES_UART_NUM);
            return -1;
        }
        pkt_len = nes_uart_format_packet(pkt, 0x37, chunk, (int)cnt);
        uart_write_bytes(NES_UART_NUM, pkt, pkt_len);
        remaining -= cnt;
    }

    uart_wait_tx_done(NES_UART_NUM, pdMS_TO_TICKS(5000));
    uart_driver_delete(NES_UART_NUM);

    debugf("NES: stream complete");
    return 0;
}
#endif /* ESP_PLATFORM */

const char * core_nes_default_images[] = {
  NULL  // no default cartridge
};

static const char main_form_nes[] =
  "NEStang,;"                           // main form has no parent
  // --------
  "F,Cartridge:,0|NES;"                 // fileselector for ROM
  "S,System,1;"                         // System submenu is form 1
  "S,Storage,2;"                        // Storage submenu is form 2
  "S,Settings,3;"                       // Settings submenu is form 3
  "B,Reset,R;";                         // system reset

static const char system_form_nes[] =
  "System,0|2;"                         // return to form 0, entry 2
  // --------
  "L,Joyport 1:,USB #1 Joy|USB #2 Joy|Off,Q;"
  "L,Joyport 2:,USB #1 Joy|USB #2 Joy|Off,J;"
  "B,Reset,R;";

static const char storage_form_nes[] =
  "Storage,0|3;"                        // return to form 0, entry 3
  // --------
  "F,Cartridge:,0|NES;";               // fileselector

static const char settings_form_nes[] =
  "Settings,0|4;"                       // return to form 0, entry 4
  // --------
  "L,Scanlines:,None|25%|50%|75%,S;"
  "L,Volume:,Mute|33%|66%|100%,A;"
  "B,Save settings,S;";

const char *core_nes_forms[] = {
  main_form_nes,
  system_form_nes,
  storage_form_nes,
  settings_form_nes
};

// Q J S A
menu_legacy_variable_t core_nes_variables[] = {
  { 'Q', { 1 }},    // Joyport 1 = USB #1 Joy
  { 'J', { 6 }},    // Joyport 2 = Off
  { 'S', { 0 }},    // Scanlines = None
  { 'A', { 2 }},    // Volume = 66%
  { '\0',{ 0 }}
};

// NES uses gamepad only — no keyboard matrix
#define MISS (0)

const unsigned char core_nes_keymap[] = {
  MISS, // 00: NoEvent
  MISS, // 01: Overrun Error
  MISS, // 02: POST fail
  MISS, // 03: ErrorUndefined
  MISS, // 04: a
  MISS, // 05: b
  MISS, // 06: c
  MISS, // 07: d
  MISS, // 08: e
  MISS, // 09: f
  MISS, // 0a: g
  MISS, // 0b: h
  MISS, // 0c: i
  MISS, // 0d: j
  MISS, // 0e: k
  MISS, // 0f: l
  MISS, // 10: m
  MISS, // 11: n
  MISS, // 12: o
  MISS, // 13: p
  MISS, // 14: q
  MISS, // 15: r
  MISS, // 16: s
  MISS, // 17: t
  MISS, // 18: u
  MISS, // 19: v
  MISS, // 1a: w
  MISS, // 1b: x
  MISS, // 1c: y
  MISS, // 1d: z
  MISS, // 1e: 1
  MISS, // 1f: 2
  MISS, // 20: 3
  MISS, // 21: 4
  MISS, // 22: 5
  MISS, // 23: 6
  MISS, // 24: 7
  MISS, // 25: 8
  MISS, // 26: 9
  MISS, // 27: 0
  MISS, // 28: return
  MISS, // 29: escape
  MISS, // 2a: backspace
  MISS, // 2b: tab
  MISS, // 2c: space
  MISS, // 2d: -
  MISS, // 2e: =
  MISS, // 2f: [
  MISS, // 30: ]
  MISS, // 31: backslash
  MISS, // 32: EUR-1
  MISS, // 33: ;
  MISS, // 34: '
  MISS, // 35: `
  MISS, // 36: ,
  MISS, // 37: .
  MISS, // 38: /
  MISS, // 39: caps lock
  MISS, // 3a: F1
  MISS, // 3b: F2
  MISS, // 3c: F3
  MISS, // 3d: F4
  MISS, // 3e: F5
  MISS, // 3f: F6
  MISS, // 40: F7
  MISS, // 41: F8
  MISS, // 42: F9
  MISS, // 43: F10
  MISS, // 44: F11
  MISS, // 45: F12
  MISS, // 46: PrtScr
  MISS, // 47: scroll lock
  MISS, // 48: pause
  MISS, // 49: insert
  MISS, // 4a: home
  MISS, // 4b: page up
  MISS, // 4c: delete
  MISS, // 4d: end
  MISS, // 4e: page down
  MISS, // 4f: right
  MISS, // 50: left
  MISS, // 51: down
  MISS, // 52: up
  MISS, // 53: num lock
};

const unsigned char core_nes_modifier[] = {
  MISS, // 00: no modifier
  MISS, // 01: left ctrl
  MISS, // 02: left shift
  MISS, // 03: left ctrl + shift
  MISS, // 04: left alt
  MISS, // 05: left ctrl + alt
  MISS, // 06: left shift + alt
  MISS, // 07: left ctrl + shift + alt
  MISS, // 08: right ctrl
  MISS, // 09: right shift
  MISS, // 0a: right ctrl + shift
  MISS, // 0b: right alt
  MISS, // 0c: right ctrl + alt
  MISS, // 0d: right shift + alt
  MISS, // 0e: right ctrl + shift + alt
  MISS, // 0f: all modifiers
};

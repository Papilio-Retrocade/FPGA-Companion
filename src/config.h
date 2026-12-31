/*
  config.h - MiSTeryNano FPGA Companion

 */

#ifndef CONFIG_H
#define CONFIG_H

#include <stdarg.h>

#ifndef ESP_PLATFORM
#define CONFIG_MAX_PRIORITY          (32)
#else
#define CONFIG_MAX_PRIORITY          (25)
#endif

#define MAX_DRIVES                   (6)   // max disk floppy/hdd drives supported
#define MAX_IMAGES                   (8)   // max rom/memory images supported (8 = what sd_card.v can address)
#define MAX_HID_DEVICES              (4)
#define MAX_XBOX_DEVICES             (2)


/* ================== configuration as requested by the FPGA ================ */

#define CONFIG_ACTION_COMMAND_IDLE  0
#define CONFIG_ACTION_COMMAND_SET   1
#define CONFIG_ACTION_COMMAND_DELAY 2
#define CONFIG_ACTION_COMMAND_SAVE  3
#define CONFIG_ACTION_COMMAND_LOAD  4
#define CONFIG_ACTION_COMMAND_HIDE  5
#define CONFIG_ACTION_COMMAND_LINK  6

typedef struct {
  unsigned char code;
  union {
    struct {
      unsigned char id;
      unsigned char value;
    } set;
    struct {
      unsigned short ms;
    } delay;    
    char *filename;
    struct config_action_S *action;
  };
} config_action_command_t;

typedef struct config_action_S {
  char *name;
  config_action_command_t *commands;
} config_action_t;

typedef struct config_fsel_S {
  unsigned char index;
  char *label;
  char *def;
  char **ext;
  config_action_t *action;
  char *none_str;   // text of the "no disk" entry, NULL = "No Disk" (set for image selectors)
  char *dir;        // folder to open first, e.g. "/roms/pce"; the card root if it is missing
  int auto_src;     // auto="N": this selector follows the image on drive N: <its name>.sav in the same folder is
                    // created (zero filled, `size` bytes) if it is missing and mounted here; -1 = normal selector
  unsigned long auto_size;
} config_fsel_t;

// <image> entry: a rom/memory image that is streamed into the core
// over SPI (SPI_SDC_IMAGE) instead of being read by the core from the sd card
typedef struct {
  unsigned char index;     // image slot 0..MAX_IMAGES-1 (stored behind the drives)
  char *label;
  char **ext;
  char *def;               // file loaded at power-up, e.g. /sd/roms/nanomig/kick.rom
  char *none_str;          // text of the "no image" entry (default "No Image")
  unsigned char *none_icn; // unused for now, parsed for xml compatibility
  config_action_t *action;
  struct config_fsel_S *proxy; // fileselector used to pick the file, created by the menu
} config_image_t;

typedef struct {
  char *label;
  unsigned char value;
} config_listentry_t;

typedef struct {
  unsigned char id;
  char *label;
  unsigned char def;
  config_listentry_t **listentries;
  config_action_t *action;
} config_list_t;

typedef struct {
  char *label;
  config_action_t *action;
} config_button_t;

#define CONFIG_MENU_ENTRY_UNKNOWN       0
#define CONFIG_MENU_ENTRY_MENU          1
#define CONFIG_MENU_ENTRY_FILESELECTOR  2
#define CONFIG_MENU_ENTRY_LIST          3
#define CONFIG_MENU_ENTRY_BUTTON        4
#define CONFIG_MENU_ENTRY_IMAGE         5

typedef struct {
  unsigned char type;
  union {
    struct config_menu_S *menu;
    config_fsel_t *fsel;    
    config_list_t *list;    
    config_button_t *button;
    config_image_t *image;
  };  
} config_menu_entry_t;

typedef struct config_menu_S {
  char *label;
  config_menu_entry_t *entries;
} config_menu_t;

typedef struct {
  char *name;
  int version;
  char *version_str;   // <config version="..."> as written, reported on the network status page
  config_action_t **actions;
  config_menu_t *menu;
} config_t;

// the global config
extern config_t *cfg;

// auto save selectors (see config_fsel_t.auto_src): the drive that follows drive `src` (or -1), and its file size
int config_auto_sav_for(int src, unsigned long *size);
int config_is_auto_sav_drive(int drive);

void config_init(void);
config_action_t *config_get_action(const char *);
void config_dump(void);
const char *config_menuentry_get_type_str(config_menu_entry_t *);

#endif // CONFIG_H

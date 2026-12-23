#ifndef SDC_H
#define SDC_H

#include "config.h"
#include <stdbool.h>
#include <ff.h>
#include <diskio.h>   // for DEV_SD

// fatfs mounts the card under /sd
#ifdef DEV_SD
#define CARD_MOUNTPOINT "/sd"
#else
#define CARD_MOUNTPOINT ""
#endif

typedef struct {
  char *name;
  unsigned long len;
  int is_dir;
} sdc_dir_entry_t;

typedef struct {
  int len;
  sdc_dir_entry_t *files;
} sdc_dir_t;

int sdc_init(void);
int sdc_image_open(int drive, char *name);
sdc_dir_t *sdc_readdir(int drive, char *name, const char *exts);
int sdc_handle_event(void);
void sdc_lock(void);
void sdc_unlock(void);
char *sdc_get_image_name(int drive);
char *sdc_get_cwd(int drive);
int sdc_set_start_dir(int drive, const char *dir);  // 0 = done, -1 = not used
void sdc_set_default(int drive, const char *name);
unsigned long sdc_get_read_count(int drive);
int sdc_mount_defaults(void);   // returns number of images that could not be opened
bool sdc_image_upload_in_progress(void);
bool sdc_check_for_pending_image_uploads(void);
#ifdef ESP_PLATFORM
#endif

#endif // SDC_H

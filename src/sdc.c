//
// sdc.c - sd card access 
//
//


#include <ff.h>
#include <stdio.h>
#include <stdlib.h>
#include <diskio.h>
#include <string.h>

#include "sdc.h"
#include "core.h"
#include "sysctrl.h"

#ifdef ESP_PLATFORM
#ifndef CONFIG_FATFS_USE_FASTSEEK
#error "Please enable FATFS_USE_FASTSEEK!"
#error "Use 'idf.py menuconfig' and then navigate to"
#error "Component Config -> FAT Filesystem Support"
#error "and set 'Enable fast seek algorithm ...'"
#endif
#endif

// enable to use old way to determine cluster position
// #define USE_FSEEK

#include "debug.h"
#include "config.h"
#include "mcu_hw.h"
//#define SDC_VERIFY_BURST

static SemaphoreHandle_t sdc_sem;

static FATFS fs;

// disk images (0..MAX_DRIVES-1) followed by the rom images (MAX_DRIVES..)
#define SDC_SLOTS (MAX_DRIVES+MAX_IMAGES)
static FIL fil[SDC_SLOTS];
static DWORD *lktbl[MAX_DRIVES];

// rom image upload state, per image slot
static uint32_t image_bytes2send[MAX_IMAGES];
static uint32_t image_total[MAX_IMAGES];
static uint32_t image_logged[MAX_IMAGES];
static TickType_t image_start_tick[MAX_IMAGES];

// Platforms without burst transfers fall back to byte by byte
__attribute__((weak)) void mcu_hw_spi_tx_buf(const unsigned char *data, unsigned int len) {
  while(len--) mcu_hw_spi_tx_u08(*data++);
}
__attribute__((weak)) void mcu_hw_spi_rx_buf(unsigned char *data, unsigned int len) {
  while(len--) *data++ = mcu_hw_spi_tx_u08(0);
}

// set while a ROM image is being uploaded: sector reads then use bursts
static bool image_burst_read = false;
#ifdef SDC_VERIFY_BURST
static uint32_t crc32_upd(uint32_t c, const uint8_t *d, uint32_t n) {
  while(n--) { c ^= *d++; for(int k=0;k<8;k++) c = (c>>1) ^ (0xEDB88320u & -(c&1)); }
  return c;
}
static uint32_t verify_crc = 0xffffffffu;
#endif

static void sdc_spi_begin(void) {
  mcu_hw_spi_begin();  
  mcu_hw_spi_tx_u08(SPI_TARGET_SDC);
}

static LBA_t clst2sect(DWORD clst) {
  clst -= 2;
  if (clst >= fs.n_fatent - 2)   return 0;
  return fs.database + (LBA_t)fs.csize * clst;
}

int sdc_read_sector(unsigned long sector, unsigned char *buffer) {
  // check if sd card is still busy as it may
  // be reading a sector for the core. Forcing a MCU read
  // may change the data direction from core to mcu while
  // the core is still reading
  unsigned char status;
  do {
    sdc_spi_begin();  
    mcu_hw_spi_tx_u08(SPI_SDC_STATUS);
    status = mcu_hw_spi_tx_u08(0);
    mcu_hw_spi_end();  
  } while(status & 0x02);   // card busy?

  sdc_spi_begin();  
  mcu_hw_spi_tx_u08(SPI_SDC_MCU_READ);
  mcu_hw_spi_tx_u08((sector >> 24) & 0xff);
  mcu_hw_spi_tx_u08((sector >> 16) & 0xff);
  mcu_hw_spi_tx_u08((sector >> 8) & 0xff);
  mcu_hw_spi_tx_u08(sector & 0xff);

  // todo: add timeout
  while(mcu_hw_spi_tx_u08(0));  // wait for ready

  // read 512 bytes sector data
  if(image_burst_read) mcu_hw_spi_rx_buf(buffer, 512);
  else for(int i=0;i<512;i++) buffer[i] = mcu_hw_spi_tx_u08(0);

  mcu_hw_spi_end();

  //  sdc_debugf("sector %ld", sector);
  //  hexdump(buffer, 512);

  return 0;
}

int sdc_write_sector(unsigned long sector, const unsigned char *buffer) {
  // check if sd card is still busy as it may
  // be reading a sector for the core.
  unsigned char status;
  do {
    sdc_spi_begin();  
    mcu_hw_spi_tx_u08(SPI_SDC_STATUS);
    status = mcu_hw_spi_tx_u08(0);
    mcu_hw_spi_end();  
  } while(status & 0x02);   // card busy?

  sdc_spi_begin();  
  mcu_hw_spi_tx_u08(SPI_SDC_MCU_WRITE);
  mcu_hw_spi_tx_u08((sector >> 24) & 0xff);
  mcu_hw_spi_tx_u08((sector >> 16) & 0xff);
  mcu_hw_spi_tx_u08((sector >> 8) & 0xff);
  mcu_hw_spi_tx_u08(sector & 0xff);

  // write sector data
  for(int i=0;i<512;i++) mcu_hw_spi_tx_u08(buffer[i]);  

  // todo: add timeout
  while(mcu_hw_spi_tx_u08(0));  // wait for ready

  mcu_hw_spi_end();

  return 0;
}

// -------------------- fatfs read/write interface to sd card connected to fpga -------------------

#ifdef DEV_SD
#define SDC_RESULT int
#else
#define SDC_RESULT DRESULT
#endif

static SDC_RESULT sdc_read(BYTE *buff, LBA_t sector, UINT count) {
  // sdc_debugf("sdc_read(%p,%lu,%u)", buff, sector, count);  
  // fatfs issues multi-sector transfers for large reads; transfer every sector
  for(UINT i=0;i<count;i++)
    sdc_read_sector(sector+i, buff+512*i);
  return 0;
}

static SDC_RESULT sdc_write(const BYTE *buff, LBA_t sector, UINT count) {
  // sdc_debugf("sdc_write(%p,%lu,%u)", buff, sector, count);  
  // fatfs issues multi-sector transfers for large writes; transfer every sector
  for(UINT i=0;i<count;i++)
    sdc_write_sector(sector+i, buff+512*i);
  return 0;
}

static SDC_RESULT sdc_ioctl(BYTE cmd, void *buff) {
  // sdc_debugf("sdc_ioctl(%d,%p)", cmd, buff);

  switch(cmd) {
  case GET_SECTOR_SIZE:
    *((WORD*) buff) = 512;
    return RES_OK;
    break;
  }
  
  return RES_ERROR;
}

#ifdef ESP_PLATFORM

#if !FF_USE_STRFUNC
#error "FatFS string functions are not enabled!"
#error "Please set FF_USE_STRFUNC to 1 in esp-idf/components/fatfs/src/ffconf.h"
#endif

#if !FF_FS_EXFAT
#error "FatFS exFAT support is not enabled!"
#error "Please set FF_FS_EXFAT to 1 in esp-idf/components/fatfs/src/ffconf.h"
#endif

#if CONFIG_WL_SECTOR_SIZE != 512
#error "Please set wear levelling sector size to 512!"
#endif

#include <diskio_impl.h>
DRESULT sdc_disk_ioctl(__attribute__((unused)) BYTE pdrv, BYTE cmd, void *buff) { return sdc_ioctl(cmd, buff); }
DRESULT sdc_disk_read(__attribute__((unused)) BYTE pdrv, BYTE *buff, LBA_t sector, UINT count) { return sdc_read(buff, sector, count); }
DRESULT sdc_disk_write(__attribute__((unused)) BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count) { return sdc_write(buff, sector, count); }
DSTATUS sdc_disk_status(BYTE pdrv) { return 0; }
DSTATUS sdc_disk_initialize(BYTE pdrv) { sdc_debugf("sdc_initialize(%d)", pdrv); return 0; }

#else
#ifndef DEV_SD  // bouffalo sdk sets DEV_SD
// FatFS variant in bouffalo SDK defines DEV_SD
DRESULT disk_ioctl(__attribute__((unused)) BYTE pdrv, BYTE cmd, void *buff) { return sdc_ioctl(cmd, buff); }
DRESULT disk_read(__attribute__((unused)) BYTE pdrv, BYTE *buff, LBA_t sector, UINT count) { return sdc_read(buff, sector, count); }
DRESULT disk_write(__attribute__((unused)) BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count) { return sdc_write(buff, sector, count); }
DSTATUS disk_status(__attribute__((unused)) BYTE pdrv) { return 0; }
DSTATUS disk_initialize(__attribute__((unused)) BYTE pdrv) { return 0; }
#else
static int sdc_status() { return 0; }
static int sdc_initialize() { return 0; }
static DSTATUS Translate_Result_Code(int result) { return result; }
#endif
#endif

static int fs_init() {
  FRESULT res_msc;

  for(int i=0;i<MAX_DRIVES;i++)
    lktbl[i] = NULL;

#ifdef DEV_SD
  FATFS_DiskioDriverTypeDef MSC_DiskioDriver = { NULL };
  MSC_DiskioDriver.disk_status = sdc_status;
  MSC_DiskioDriver.disk_initialize = sdc_initialize;
  MSC_DiskioDriver.disk_write = sdc_write;
  MSC_DiskioDriver.disk_read = sdc_read;
  MSC_DiskioDriver.disk_ioctl = sdc_ioctl;
  MSC_DiskioDriver.error_code_parsing = Translate_Result_Code;
  
  disk_driver_callback_init(DEV_SD, &MSC_DiskioDriver);
#endif

#ifdef ESP_PLATFORM
  const ff_diskio_impl_t sdc_impl = {
    .init = sdc_disk_initialize,
    .status = sdc_disk_status,
    .read = sdc_disk_read,
    .write = sdc_disk_write,
    .ioctl = sdc_disk_ioctl,
  };
  
  ff_diskio_register(0, &sdc_impl);
#endif
    
  // wait for SD card to become available
  // TODO: display error in OSD
  unsigned char status;
  int timeout = 200;
  do {
    sdc_spi_begin();  
    mcu_hw_spi_tx_u08(SPI_SDC_STATUS);
    status = mcu_hw_spi_tx_u08(0);
    mcu_hw_spi_end();

    if((status & 0xf0) != 0x80) {
      timeout--;
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  } while(timeout && ((status & 0xf0) != 0x80));
  // getting here with a timeout either means that there
  // is no matching core on the FPGA or that there is no
  // SD card inserted
  
  // switch rgb led to green
  if(!timeout) {
    sdc_debugf("SD not ready, status = %d", status);
    sys_set_rgb(0x400000);  // red, failed
    return -1;
  }
  
  char *type[] = { "UNKNOWN", "SDv1", "SDv2", "SDHCv2" };
  sdc_debugf("SDC status: %02x", status);
  sdc_debugf("  card status: %d", (status >> 4)&15);
  sdc_debugf("  card type: %s", type[(status >> 2)&3]);

  res_msc = f_mount(&fs, CARD_MOUNTPOINT, 1);
  if (res_msc != FR_OK) {
    sdc_debugf("mount fail,res:%d", res_msc);
    sys_set_rgb(0x400000);  // red, failed
    return -1;
  }
  
  sys_set_rgb(0x004000);  // green, ok
  return 0;
}

// -------------- higher layer routines provided to the firmware ----------------
 
// keep track of working directory for each drive
static char *cwd[SDC_SLOTS];
static char *image_name[SDC_SLOTS];
static int lba_offset[MAX_DRIVES];  // sectors to skip at start of file (copier header)

// sector requests served per drive; lets callers tell when a core's drive
// has gone quiet (e.g. a C64 LOAD has finished)
static volatile unsigned long read_count[MAX_DRIVES];

unsigned long sdc_get_read_count(int drive) {
  return (drive >= 0 && drive < MAX_DRIVES) ? read_count[drive] : 0;
}

void sdc_set_default(int drive, const char *name) {
  if(drive < 0 || drive >= SDC_SLOTS) return;
  sdc_debugf("set default %d: %s", drive, name);
  
  // A valid filename will currently always begin with the mount point
  // This is actually handled differently with different firmware variants (bl616/pico/...)
  // and the settings are thus not portable
  if(strncasecmp(name, CARD_MOUNTPOINT, strlen(CARD_MOUNTPOINT)) == 0) {
    // name should consist of path and image name
    char *p = strrchr(name+strlen(CARD_MOUNTPOINT), '/');
    if(p && *p) {
      if(cwd[drive]) free(cwd[drive]);
      cwd[drive] = strndup(name, p-name);
      if(image_name[drive]) free(image_name[drive]);
      image_name[drive] = strdup(p+1);
    }
  }
}

char *sdc_get_image_name(int drive) {
  if(drive < 0 || drive >= SDC_SLOTS) return NULL;
  return image_name[drive];
}

char *sdc_get_cwd(int drive) {
  if(drive < 0 || drive >= SDC_SLOTS) return NULL;
  return cwd[drive];
}

// Make "dir" (relative to the card root, e.g. "/roms/pce") the folder a file
// selector opens in. Only done while the selector still sits at the card root
// and has no image; once a game was picked the browser keeps that folder.
// A folder that is missing leaves the card root as it was.
int sdc_set_start_dir(int drive, const char *dir) {
  if(drive < 0 || drive >= SDC_SLOTS || !dir || dir[0] != '/' || !cwd[drive]) return -1;
  if(strcmp(cwd[drive], CARD_MOUNTPOINT) != 0 || image_name[drive]) return -1;

  char *path = malloc(strlen(CARD_MOUNTPOINT) + strlen(dir) + 1);
  if(!path) return -1;
  strcpy(path, CARD_MOUNTPOINT); strcat(path, dir);
  // a trailing '/' would give an empty name when going up
  size_t l = strlen(path);
  while(l > strlen(CARD_MOUNTPOINT) + 1 && path[l-1] == '/') path[--l] = 0;

#ifdef ESP_PLATFORM
  FF_DIR d;
#else
  DIR d;
#endif
  sdc_lock();
  int ret = f_opendir(&d, path);
  if(ret == 0) f_closedir(&d);
  sdc_unlock();

  sdc_debugf("start dir %s: opendir=%d%s", path, ret, ret?" (staying at the card root)":"");
  if(ret != 0) { free(path); return -1; }

  free(cwd[drive]);
  cwd[drive] = path;
  return 0;
}

#ifndef USE_FSEEK
// this function has been taken from fatfs ff.c as it's static there
static DWORD clmt_clust(FIL *fp, FSIZE_t ofs) {
  DWORD cl, ncl;
  DWORD *tbl;
  FATFS *fs = fp->obj.fs;
  
  tbl = fp->cltbl + 1;                    /* Top of CLMT */
  cl = (DWORD)(ofs / FF_MAX_SS / fs->csize); /* Cluster order from top of the file */
  for (;;) {
    ncl = *tbl++; /* Number of cluters in the fragment */
    if (ncl == 0)
      return 0; /* End of table? (error) */
    if (cl < ncl)
      break; /* In this fragment? */
    cl -= ncl;
    tbl++; /* Next fragment */
  }
  return cl + *tbl; /* Return the cluster number */
}
#endif


// ------------------------- rom image upload (SPI_SDC_IMAGE) -------------------------
//
// A rom image is streamed to the core over SPI instead of being read by the core
// from the sd card. The protocol is the one of MiSTle-Dev's sd_card.v (ENABLE_ROM_LOADER):
//   SELECT  : 8, 1, image, size[31:0]      core answers with rom_image_accepted
//   STATUS  : 8, 0, image -> status(bit7=accepted), fifo space[15:0]
//   WRITE   : 8, 2, image, data ...        at most the space reported by STATUS
// The core raises the SDC irq whenever it wants more data.

bool sdc_image_upload_in_progress(void) {
  for(int image=0;image<MAX_IMAGES;image++)
    if(fil[MAX_DRIVES+image].flag && image_bytes2send[image])
      return true;
  return false;
}

static int sdc_rom_image_get_buffer(int image) {
  sdc_spi_begin();
  mcu_hw_spi_tx_u08(SPI_SDC_IMAGE);
  mcu_hw_spi_tx_u08(SPI_SDC_IMAGE_STATUS);
  mcu_hw_spi_tx_u08(image);

  uint8_t status = mcu_hw_spi_tx_u08(0);
  uint16_t buffer = mcu_hw_spi_tx_u08(0);
  buffer = (buffer << 8) + mcu_hw_spi_tx_u08(0);
  mcu_hw_spi_end();

  // bit 7 clear: the core has not accepted the image (e.g. wrong size, or the
  // core was built without ENABLE_ROM_LOADER)
  if(!(status & 0x80)) return -1;
  return buffer;
}

static void sdc_rom_image_selected(int image, unsigned long size) {
  if(!fil[MAX_DRIVES+image].flag && !size) return;   // nothing to de-select

  if(size) sdc_debugf("IMG %d: selected. Size = %lu", image, size);
  else     sdc_debugf("IMG %d: deselected", image);

  sdc_spi_begin();
  mcu_hw_spi_tx_u08(SPI_SDC_IMAGE);
  mcu_hw_spi_tx_u08(SPI_SDC_IMAGE_SELECT);
  mcu_hw_spi_tx_u08(image);
  mcu_hw_spi_tx_u08((size >> 24) & 0xff);
  mcu_hw_spi_tx_u08((size >> 16) & 0xff);
  mcu_hw_spi_tx_u08((size >> 8) & 0xff);
  mcu_hw_spi_tx_u08(size & 0xff);
  mcu_hw_spi_end();
}

static void sdc_rom_image_close(int image) {
  f_close(&fil[MAX_DRIVES+image]);
  memset(&fil[MAX_DRIVES+image], 0, sizeof(FIL));
  image_bytes2send[image] = 0;
}

// called with the upload finished (done != 0) or aborted; implemented in menu.c
extern void menu_image_upload_finished(int image, int ok);

static void image_send_chunk(int image, uint32_t len) {
  // piece size: small static buffer, the com task stack is only 4k. A WRITE
  // command may be split into several SPI transactions, the fifo doesn't care.
  static uint8_t buf[512];

  sdc_lock();

  if(!image_bytes2send[image] || !fil[MAX_DRIVES+image].flag || !len) {
    sdc_unlock();
    return;
  }

  if(len > image_bytes2send[image]) len = image_bytes2send[image];
  image_bytes2send[image] -= len;
  bool failed = false;

  while(len) {
    UINT want = (len > sizeof(buf)) ? sizeof(buf) : len, got = 0;
    image_burst_read = true;
    FRESULT fr = f_read(&fil[MAX_DRIVES+image], buf, want, &got);
    image_burst_read = false;
#ifdef SDC_VERIFY_BURST
    if(fr == FR_OK && got == want) verify_crc = crc32_upd(verify_crc, buf, got);
#endif
    if(fr != FR_OK || got != want) {
      // short read: the file shrank or the card failed. Don't leave the core waiting.
      failed = true;
      break;
    }

    sdc_spi_begin();
    mcu_hw_spi_tx_u08(SPI_SDC_IMAGE);
    mcu_hw_spi_tx_u08(SPI_SDC_IMAGE_WRITE);
    mcu_hw_spi_tx_u08(image);
    mcu_hw_spi_tx_buf(buf, got);
    mcu_hw_spi_end();
    len -= got;
  }

  {
    uint32_t sent = image_total[image] - image_bytes2send[image];
    if((sent >> 16) != (image_logged[image] >> 16)) {
      image_logged[image] = sent;
      sdc_debugf("IMG %d: %lu/%lu bytes sent, MCU tick %lu ms", image, (unsigned long)sent,
		 (unsigned long)image_total[image], (unsigned long)(xTaskGetTickCount() * 1000UL / configTICK_RATE_HZ));
    }
  }
  bool done = failed || !image_bytes2send[image];
  if(done && !failed) {
#ifdef SDC_VERIFY_BURST
    uint32_t c2 = 0xffffffffu; UINT g;
    f_lseek(&fil[MAX_DRIVES+image], 0);
    while(f_read(&fil[MAX_DRIVES+image], buf, sizeof(buf), &g) == FR_OK && g) c2 = crc32_upd(c2, buf, g);
    sdc_debugf("VERIFY: burst crc %08lx, byte-wise crc %08lx -> %s", (unsigned long)~verify_crc, (unsigned long)~c2, verify_crc==c2?"MATCH":"MISMATCH");
    verify_crc = 0xffffffffu;
#endif
  }
  if(done) {
    unsigned long ms = (xTaskGetTickCount() - image_start_tick[image]) * 1000UL / configTICK_RATE_HZ;
    if(failed)
      debugf("ERROR: ROM image %d: read error from SD card while uploading '%s' (%lu of %lu bytes sent)",
	     image, image_name[MAX_DRIVES+image]?image_name[MAX_DRIVES+image]:"?",
	     (unsigned long)(image_total[image]-image_bytes2send[image]), (unsigned long)image_total[image]);
    else
      sdc_debugf("IMG %d: upload done, %lu bytes in %lu ms", image, (unsigned long)image_total[image], ms);

    sdc_rom_image_close(image);

    // tell the core that the image "has been removed", i.e. no more data follows
    sdc_spi_begin();
    mcu_hw_spi_tx_u08(SPI_SDC_IMAGE);
    mcu_hw_spi_tx_u08(SPI_SDC_IMAGE_SELECT);
    mcu_hw_spi_tx_u08(image);
    for(int i=0;i<4;i++) mcu_hw_spi_tx_u08(0);
    mcu_hw_spi_end();
  }

  sdc_unlock();

  // done without the lock: the menu runs actions and may start the next upload
  if(done) menu_image_upload_finished(image, !failed);
}

static bool sdc_image_start_transfer(int image) {
  image_total[image] = image_bytes2send[image] = fil[MAX_DRIVES+image].obj.objsize;
  image_start_tick[image] = xTaskGetTickCount();
  image_logged[image] = 0;
  sdc_rom_image_selected(image, image_total[image]);

  if(sdc_rom_image_get_buffer(image) < 0) {
    debugf("ERROR: ROM image %d ('%s', %lu bytes) was rejected by the core. "
	   "The core either does not accept this size or was built without ENABLE_ROM_LOADER; "
	   "it will use its built-in/flash ROM instead.",
	   image, image_name[MAX_DRIVES+image]?image_name[MAX_DRIVES+image]:"?",
	   (unsigned long)image_total[image]);
    sdc_rom_image_close(image);
    return false;
  }
  return true;
}

// start the next opened but not yet started upload. True if one was started.
bool sdc_check_for_pending_image_uploads(void) {
  bool started = false;
  sdc_lock();
  for(int image=0;image<MAX_IMAGES && !started;image++) {
    if(fil[MAX_DRIVES+image].flag && !image_bytes2send[image]) {
      sdc_debugf("IMG %d: starting upload", image);
      started = sdc_image_start_transfer(image);
    }
  }
  sdc_unlock();
  return started;
}

int sdc_handle_event(void) {  
  // read sd status
  sdc_spi_begin();  
  mcu_hw_spi_tx_u08(SPI_SDC_STATUS);
  mcu_hw_spi_tx_u08(0);
  unsigned char request = mcu_hw_spi_tx_u08(0);
  unsigned long rsector = 0;
  for(int i=0;i<4;i++) rsector = (rsector << 8) | mcu_hw_spi_tx_u08(0); 
  mcu_hw_spi_end();

  if(request) {
    int drive = 0;
    while(!(request & (1<<drive))) drive++;

    if(!fil[drive].flag) {
      // no file selected
      // this should actually never happen as the core won't request
      // data if it hasn't been told that an image is inserted
      sdc_debugf("event drive %d but no file open (req=%02x)", drive, request);
      return -1;
    }
    
    // ---- figure out which physical sector to use ----
  
    // translate sector into a cluster number inside image
    // add lba_offset to skip any copier header (e.g. 512-byte SMC/SMD header)
    unsigned long esector = rsector + lba_offset[drive];
    sdc_lock();
#ifdef USE_FSEEK
    f_lseek(&fil[drive], (esector+1)*512);
    // and add sector offset within cluster    
    unsigned long dsector = clst2sect(fil[drive].clust) + esector%fs.csize;    
#else
    // derive cluster directly from table
    unsigned long dsector = clst2sect(clmt_clust(&fil[drive], esector*512)) + esector%fs.csize;
#endif
    
    // per-sector log disabled: over the WiFi UDP log it slows disk access badly
    // sdc_debugf("drive %d lba %lu = %lu", drive, rsector, dsector);
    read_count[drive]++;

    // send sector number to core, so it can read or write the right
    // sector from/to its local sd card
    sdc_spi_begin();  
    mcu_hw_spi_tx_u08(SPI_SDC_CORE_RW);
    mcu_hw_spi_tx_u08((dsector >> 24) & 0xff);
    mcu_hw_spi_tx_u08((dsector >> 16) & 0xff);
    mcu_hw_spi_tx_u08((dsector >> 8) & 0xff);
    mcu_hw_spi_tx_u08(dsector & 0xff);

    // wait while core is busy to make sure we don't start
    // requesting data for ourselves while the core is still
    // doing its own io
    while(mcu_hw_spi_tx_u08(0) & 1);
    
    mcu_hw_spi_end();

    sdc_unlock();
  } else {
    // no sd card request: the core may be asking for more rom image data. Only one
    // upload is served at a time as there is only one fifo on the fpga side.
    for(int i=0;i<MAX_IMAGES;i++) {
      if(fil[MAX_DRIVES+i].flag && image_bytes2send[i]) {
	int buffer = sdc_rom_image_get_buffer(i);
	// keep feeding while the core has room: waiting for the next IRQ costs
	// more than the transfer itself
	while(buffer > 0) {
	  image_send_chunk(i, buffer);
	  if(!fil[MAX_DRIVES+i].flag || !image_bytes2send[i]) break;
	  buffer = sdc_rom_image_get_buffer(i);
	}
	if(buffer > 0 || !image_bytes2send[i]) break;
      }
    }
  }

  return 0;
}

static int sdc_image_inserted(char drive, unsigned long size, char *ext) {
  // report the size of the inserted image to the core. This is needed
  // to guess sector/track/side information for floppy disk images, so the
  // core can translate from floppy disk to LBA

  if(size) sdc_debugf("drive %d inserted. Size = %lu", drive, size);
  else     sdc_debugf("drive %d ejected", drive);
  
  sdc_spi_begin();
  mcu_hw_spi_tx_u08(SPI_SDC_INSERTED);
  mcu_hw_spi_tx_u08(drive);

  // send file length
  mcu_hw_spi_tx_u08((size >> 24) & 0xff);
  mcu_hw_spi_tx_u08((size >> 16) & 0xff);
  mcu_hw_spi_tx_u08((size >> 8) & 0xff);
  mcu_hw_spi_tx_u08(size & 0xff);

  // send nul teminated
  if(ext)
    while(*ext)
      mcu_hw_spi_tx_u08(*ext++);

  // send termination character, even if no image is selected
  mcu_hw_spi_tx_u08(0);
  
  mcu_hw_spi_end();

  return 0;
}

// open a rom image and start uploading it to the core (or queue it behind a running upload)
static int sdc_rom_image_open(int image, char *name) {
  int slot = MAX_DRIVES+image;

  // a running upload of this slot is cancelled: the core is told the image is gone
  if(fil[slot].flag) {
    sdc_lock();
    sdc_rom_image_selected(image, 0);
    sdc_rom_image_close(image);
    sdc_unlock();
  }
  image_bytes2send[image] = 0;

  if(image_name[slot]) { free(image_name[slot]); image_name[slot] = NULL; }

  // nothing to load: the image has been de-selected
  if(!name) return 0;

  char fname[strlen(cwd[slot]) + strlen(name) + 2];
  strcpy(fname, cwd[slot]); strcat(fname, "/"); strcat(fname, name);

  sdc_lock();
  FRESULT r = f_open(&fil[slot], fname, FA_OPEN_EXISTING | FA_READ);
  if(r != FR_OK) {
    memset(&fil[slot], 0, sizeof(FIL));
    sdc_unlock();

    // This line is meant to be found by whoever debugs a core that doesn't start:
    // an agent reading the WiFi log can grep for ROM-MISSING.
    if(r == FR_NO_FILE || r == FR_NO_PATH)
      debugf("ERROR: ROM-MISSING: image %d file '%s' not found on the SD card. "
	     "Copy the ROM file to exactly this path on the SD card (ROMs live in /roms/<core>/). "
	     "The core will use the ROM stored in flash instead, if it has one.", image, fname);
    else
      debugf("ERROR: ROM-UNREADABLE: image %d file '%s' could not be opened (FatFs error %d). "
	     "Check the SD card. The core will use the ROM stored in flash instead, if it has one.",
	     image, fname, (int)r);
    return -1;
  }
  sdc_unlock();

  image_name[slot] = strdup(name);
  sdc_debugf("IMG %d: uploading %s (%lu bytes)", image, fname, (unsigned long)f_size(&fil[slot]));

  // One image is transferred at a time (one fifo on the fpga side). Others wait
  // until the running one is done and are started by sdc_check_for_pending_image_uploads().
  for(int i=0;i<MAX_IMAGES;i++)
    if(i != image && fil[MAX_DRIVES+i].flag && image_bytes2send[i]) {
      sdc_debugf("IMG %d: delayed, image %d is still uploading", image, i);
      return 0;
    }

  sdc_lock();
  bool ok = sdc_image_start_transfer(image);
  sdc_unlock();
  return ok ? 0 : -1;
}

static int sdc_image_open_one(int drive, char *name) {
  if(drive < 0 || drive >= SDC_SLOTS) return -1;
  if(drive >= MAX_DRIVES) return sdc_rom_image_open(drive-MAX_DRIVES, name);

  // tell core that the "disk" has been removed
  sdc_image_inserted(drive, 0, NULL);

  // forget about any previous name
  if(image_name[drive]) {
    free(image_name[drive]);
    image_name[drive] = NULL;
  }
  
  // nothing to be inserted? Reset offset and do nothing!
  if(!name) { lba_offset[drive] = 0; return 0; }

  // assemble full name incl. path
  char fname[strlen(cwd[drive]) + strlen(name) + 2];
  strcpy(fname, cwd[drive]);
  strcat(fname, "/");
  strcat(fname, name);
  
  sdc_lock();
  
  // close any previous image, especially free the link table
  if(fil[drive].cltbl) {
    sdc_debugf("freeing link table");
    free(lktbl[drive]);
    lktbl[drive] = NULL;
    fil[drive].cltbl = NULL;
  }
  
  sdc_debugf("Mounting %s", fname);

  if(f_open(&fil[drive], fname, FA_OPEN_EXISTING | FA_READ) != 0) {
    sdc_debugf("file open failed");
    sdc_unlock();
    return -1;
  } else {
    sdc_debugf("file opened, cl=%lu(%lu)",
	   fil[drive].obj.sclust, clst2sect(fil[drive].obj.sclust));
    sdc_debugf("File len = %ld, spc = %d, clusters = %lu",
	   (unsigned long)fil[drive].obj.objsize, fs.csize,
	   (unsigned long)fil[drive].obj.objsize / 512 / fs.csize);      
    
    // try with a 16 entry link table
    lktbl[drive] = malloc(16 * sizeof(DWORD));    
    fil[drive].cltbl = lktbl[drive];
    lktbl[drive][0] = 16;
    
    if(f_lseek(&fil[drive], CREATE_LINKMAP)) {
      // this isn't really a problem. But sector access will
      // be slower
      sdc_debugf("Link table creation failed, "
	     "required size: %lu", lktbl[drive][0]);

      // re-alloc sufficient memory
      lktbl[drive] = realloc(lktbl[drive], sizeof(DWORD) * lktbl[drive][0]);

      // and retry link table creation
      if(f_lseek(&fil[drive], CREATE_LINKMAP)) {
	sdc_debugf("Link table creation finally failed, "
	       "required size: %lu", lktbl[drive][0]);
	free(lktbl[drive]);
	lktbl[drive] = NULL;
	fil[drive].cltbl = NULL;

	sdc_unlock();
	return -1;
      } else 
	sdc_debugf("Link table ok");
    }
  }

  sdc_unlock();

  // remember current image name
  image_name[drive] = strdup(name);

  // skip to file extensoin to be able to send it
  char *ext = name;
  while(*ext) ext++;                        // skip to end of name
  while(*ext != '.' && ext != name) ext--;  // skip to last '.' (or begin)
  if(*ext == '.') ext++;                    // ext starts after '.'
  
  // detect 512-byte copier header (SMC, SMD): file_size % 1024 == 512.
  // Only for the cores with built-in menus: cores bringing their own XML menu
  // (e.g. NanoApple2) get the file unchanged. An Apple II .nib is 35 * 6656 =
  // 232960 bytes, which matches the test, and stripping 512 bytes from it
  // shifts every track.
  unsigned long obj_size = fil[drive].obj.objsize;
  if (obj_size % 1024 == 512 && core_has_legacy_menu()) {
    sdc_debugf("drive %d: stripping 512-byte copier header", drive);
    lba_offset[drive] = 1;
    obj_size -= 512;
  } else {
    lba_offset[drive] = 0;
  }

  // image has successfully been opened, so report image size to core
  sdc_image_inserted(drive, obj_size, ext);
  
  return 0;
}

// ---- automatic save file ------------------------------------------------------------------------------------------
// A core's xml can say <fileselector index="1" ext="sav" auto="0" size="131072"/>: the file on drive 1 then follows
// the image on drive 0. Whenever drive 0 gets an image, "<same name without extension>.sav" in the same folder is
// mounted on drive 1; if it does not exist it is created first, zero filled to `size` bytes. The core writes the
// sectors itself (the image is only used to find them), so the file only has to exist at full size.
// Creating the file must happen before the cartridge is mounted: while the core is reading the cartridge sectors
// the card is busy and the final flush of a 128 KB write fails with a disk error.
static bool sdc_auto_sav_create(int src, const char *rom, unsigned long size, char **savname_out) {
  if(!rom || !cwd[src]) return false;

  const char *dot = strrchr(rom, '.');
  size_t base = dot ? (size_t)(dot - rom) : strlen(rom);
  char *savname = malloc(base + 5);
  memcpy(savname, rom, base);
  strcpy(savname + base, ".sav");

  char path[strlen(cwd[src]) + strlen(savname) + 2];
  strcpy(path, cwd[src]);
  strcat(path, "/");
  strcat(path, savname);

  sdc_lock();
  FILINFO fno;
  bool ok = true;
  if(f_stat(path, &fno) != FR_OK) {
    sdc_debugf("auto save: creating %s (%lu bytes)", path, size);
    unsigned char *zero = calloc(1, 4096);   // heap: the SD driver cannot DMA from flash-mapped rodata
    if(!zero) ok = false;
    FIL f;
    FRESULT fr = ok ? f_open(&f, path, FA_CREATE_NEW | FA_WRITE) : FR_NOT_ENOUGH_CORE;
    if(fr != FR_OK) { sdc_debugf("auto save: f_open error %d", (int)fr); ok = false; }
    else {
      for(unsigned long done = 0; ok && done < size; done += 4096) {
        UINT bw = 0;
        UINT n = (size - done < 4096) ? (UINT)(size - done) : 4096u;
        fr = f_write(&f, zero, n, &bw);
        if(fr != FR_OK || bw != n) { sdc_debugf("auto save: f_write error %d at %lu", (int)fr, done); ok = false; }
      }
      fr = f_close(&f);
      if(fr != FR_OK) {
        // f_close can report a disk error from the final CTRL_SYNC although everything is written (the same
        // happens, unnoticed, on ROM upload): trust the directory entry
        FILINFO chk;
        if(ok && f_stat(path, &chk) == FR_OK && chk.fsize == size) sdc_debugf("auto save: f_close error %d ignored, file complete", (int)fr);
        else { sdc_debugf("auto save: f_close error %d", (int)fr); ok = false; }
      }
      if(!ok) f_unlink(path);
    }
    free(zero);
  } else if(fno.fsize < size) {
    sdc_debugf("auto save: %s is only %lu bytes, mounting as it is", path, (unsigned long)fno.fsize);
  }
  sdc_unlock();

  if(!ok) { free(savname); return false; }
  *savname_out = savname;
  return true;
}

int sdc_image_open(int drive, char *name) {
  unsigned long size = 0;
  int dst = (drive >= 0 && drive < MAX_DRIVES) ? config_auto_sav_for(drive, &size) : -1;
  bool auto_sav = (dst >= 0 && dst < MAX_DRIVES && dst != drive);

  char *savname = NULL;
  bool have_sav = false;
  if(auto_sav && name) {
    char *keep = strdup(name);                    // name may point at the image name freed by the eject
    sdc_image_open_one(drive, NULL);              // card quiet while the file is created
    have_sav = sdc_auto_sav_create(drive, keep, size, &savname);
    free(keep);
    if(!have_sav) sdc_debugf("auto save: could not create the save file");
  }

  int r = sdc_image_open_one(drive, name);

  if(auto_sav) {
    if(r != 0 || !name || !have_sav) sdc_image_open_one(dst, NULL);   // no cartridge or no file: no save
    else {
      if(cwd[dst]) free(cwd[dst]);
      cwd[dst] = strdup(cwd[drive]);
      sdc_debugf("auto save: drive %d follows drive %d: %s", dst, drive, savname);
      sdc_image_open_one(dst, savname);
    }
  }
  free(savname);
  return r;
}

sdc_dir_t *sdc_readdir(int drive, char *name, const char *ext) {
  static sdc_dir_t sdc_dir = { 0, NULL };

  int dir_compare(const void *p1, const void *p2) {
    sdc_dir_entry_t *d1 = (sdc_dir_entry_t *)p1;
    sdc_dir_entry_t *d2 = (sdc_dir_entry_t *)p2;

    // comparing directory with regular file?
    if(d1->is_dir != d2->is_dir)
      return d2->is_dir - d1->is_dir;

    return strcasecmp(d1->name, d2->name);    
  }

  void append(sdc_dir_t *dir, FILINFO *fno) {
    if(!(dir->len%8))
      // allocate room for 8 more entries
      dir->files = reallocarray(dir->files, dir->len + 8, sizeof(sdc_dir_entry_t));
      
    dir->files[dir->len].name = strdup(fno->fname);
    dir->files[dir->len].len = fno->fsize;
    dir->files[dir->len].is_dir = (fno->fattrib & AM_DIR)?1:0;
    dir->len++;
  }
  
  // check if a file name matches any of the extensions given
  char ext_match(char *name, const char *exts) {
    // check if name has an extension at all
    char *dot = strrchr(name, '.');
    if(!dot) return 0;

    if(cfg) {
      char **ext = (char**)exts;
      
      for(int i=0;ext[i];i++)
	if(!strcasecmp(dot+1, ext[i]))
	  return 1;

    } else {    
      // iterate over all extensions
      const char *ext = exts;
      while(1) {
	const char *p = ext;
	while(*p && *p != '+' && *p != ';') p++;  // search of end of ext
	unsigned int len = p-ext;
	
	// check if length would match
	if(strlen(dot+1) == len)
	  if(!strncasecmp(dot+1, ext, len))
	    return 1;  // it's a match
	
	// end of extension string reached: nothing found
	if(!*p) return 0;
	
	ext = p+1;
      }
    }
    return 0;
  }

#ifdef ESP_PLATFORM
  FF_DIR dir;
#else
  DIR dir;
#endif
  
  FILINFO fno;

  // assemble name before we free it
  if(name) {
    if(strcmp(name, "..")) {
      // alloc a longer string to fit new cwd
      char *n = malloc(strlen(cwd[drive])+strlen(name)+2);  // both strings + '/' and '\0'
      strcpy(n, cwd[drive]); strcat(n, "/"); strcat(n, name);
      free(cwd[drive]);
      cwd[drive] = n;
    } else {
      // no real need to free here, the unused parts will be free'd
      // once the cwd length increases. The menu relies on this!!!!!
      strrchr(cwd[drive], '/')[0] = 0;
    }
  }
  
  // free existing file names
  if(sdc_dir.files) {
    for(int i=0;i<sdc_dir.len;i++)
      free(sdc_dir.files[i].name);

    free(sdc_dir.files);
    sdc_dir.len = 0;
    sdc_dir.files = NULL;
  }

  // add "<UP>" entry for anything but root
  if(strcmp(cwd[drive], CARD_MOUNTPOINT) != 0) {
    strcpy(fno.fname, "..");
    fno.fattrib = AM_DIR;
    append(&sdc_dir, &fno);
  } else {
    // the root also gets a special entry for "eject" or No Disk
    // It's identified by the leading /, so the name can be changed
    strcpy(fno.fname, "/No Disk");
    fno.fattrib = AM_DIR;
    append(&sdc_dir, &fno);    
  }

  sdc_debugf("max name len = %d", FF_LFN_BUF);

  sdc_lock();
  
  int ret = f_opendir(&dir, cwd[drive]);
  sdc_debugf("opendir(%s)=%d", cwd[drive], ret);
  
  if(ret == 0) {  
    do {
      f_readdir(&dir, &fno);
      if(fno.fname[0] != 0 && !(fno.fattrib & (AM_HID|AM_SYS)) ) {
	sdc_debugf("%s %s, len=%lld", (fno.fattrib & AM_DIR) ? "dir: ":"file:", fno.fname, fno.fsize);

	// only accept directories or .ST/.HD files
	if((fno.fattrib & AM_DIR) || ext_match(fno.fname, ext)) 
	  append(&sdc_dir, &fno);
      }
    } while(fno.fname[0] != 0);

    f_closedir(&dir);

    qsort(sdc_dir.files, sdc_dir.len, sizeof(sdc_dir_entry_t), dir_compare);
  }
    
  sdc_unlock();

  return &sdc_dir;
}

int sdc_init(void) {
  sdc_sem = xSemaphoreCreateMutex();

  sdc_debugf("---- SDC init ----");

  if(fs_init() == 0) {
    // setup paths
    for(int d=0;d<SDC_SLOTS;d++) {
      cwd[d] = strdup(CARD_MOUNTPOINT);
      image_name[d] = NULL;
      if(d < MAX_DRIVES) lba_offset[d] = 0;
    }
    sdc_debugf("SD card is ready");
  }
    
  return 0;
}

int sdc_mount_defaults(void) {
  int failed = 0;
  sdc_debugf("Mounting all default images ...");

  // try to mount (default) images, drives first, then the rom images
  for(int drive=0;drive<SDC_SLOTS;drive++) {
    // an auto save follows its cartridge: mounted when the cartridge is, never from the ini file
    if(drive < MAX_DRIVES && config_is_auto_sav_drive(drive)) continue;
    char *name = sdc_get_image_name(drive);
    sdc_debugf("Processing %s %d: %s", (drive<MAX_DRIVES)?"drive":"image",
	       (drive<MAX_DRIVES)?drive:(drive-MAX_DRIVES), name?name:"<no image>");
    
    if(name) {
      // create a local copy as sdc_image_open frees its own copy
      char local_name[strlen(name)+1];
      strcpy(local_name, name);
      
      if(sdc_image_open(drive, local_name) != 0) {
	// open failed, also reset the path
	if(cwd[drive]) free(cwd[drive]);
	cwd[drive] = strdup(CARD_MOUNTPOINT);
	failed++;
      }
    }
  }
  return failed;
}

// use a locking mechanism to make sure the file system isn't modified
// by two threads at the same time
void sdc_lock(void) {
  xSemaphoreTake(sdc_sem, 0xffffffffUL); // wait forever
}

void sdc_unlock(void) {
  xSemaphoreGive(sdc_sem);
}

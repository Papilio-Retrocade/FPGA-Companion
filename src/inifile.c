/*
  inifile.c  
 */

#include "inifile.h"
#include "ff.h"
#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include "sysctrl.h"  // for core_id
#include "sdc.h"      // for CARD_MOUNTPOINT
#include "menu.h"     // to access menu variables
#include "config.h"
#include "debug.h"
#include "overlay.h"

static const char *settings_file[] = {
  NULL,
  CARD_MOUNTPOINT "/atarist.ini",  // core id = 1
  CARD_MOUNTPOINT "/c64.ini",      // core id = 2
  CARD_MOUNTPOINT "/vic20.ini",    // core id = 3
  CARD_MOUNTPOINT "/amiga.ini",    // core id = 4
  CARD_MOUNTPOINT "/atari2600.ini" // core id = 5
};

static int iswhite(char c) {
  return c == ' ' || c == '\r' || c == '\n' || c == '\t';
}
  
int inifile_read(char *name) {
  if(!core_id && !name) {
    ini_debugf("Unable to load core specific setting as no core has been identified");
    return -1;
  }

  char *filename = (char*)settings_file[core_id];
  if(name) {
    filename = malloc(strlen(CARD_MOUNTPOINT) + strlen(name) + 2);  // MP+'/'+name+'\0'
    strcpy(filename, CARD_MOUNTPOINT);
    strcat(filename, "/");
    strcat(filename, name);
  }
  
  ini_debugf("Reading settings from '%s'", settings_file[core_id]);

  sdc_lock();  // get exclusive access to the file system

  FIL fil;
  if(f_open(&fil, filename, FA_OPEN_EXISTING | FA_READ) == FR_OK) {
    char buffer[FF_LFN_BUF+10];

    ini_debugf("Settings file opened");
    // read file line by line
    while(f_gets(buffer, sizeof(buffer), &fil) != NULL) {
      // ignore everything after semicolon
      char *pos = strchr(buffer, ';');
      if(pos) *pos = '\0';

      // also skip all trailing white space
      while(strlen(buffer) > 0 && iswhite(buffer[strlen(buffer)-1]))
	buffer[strlen(buffer)-1] = 0;

      // ini_debugf("Line = '%s'\n", buffer);
      // check for drives and rom images
      if(strncasecmp(buffer, "drive", 5) == 0 || strncasecmp(buffer, "image", 5) == 0) {
	char is_drive = buffer[0] == 'd' || buffer[0] == 'D';
	char * p = buffer+5;  // skip 'drive'/'image'
	while(*p && iswhite(*p)) p++;
	if(*p) {
	  int drive = *p-'0';
	  if(drive < 0 || drive > 9) drive = -1;
	  // skip after '='
	  while(*p && *p != '=') p++;
	  p++;
	  if(*p) {
	    // skip to begin of filename
	    while(*p && iswhite(*p)) p++;
	    if(*p) {
	      // tell SDC layer what images to use as default
	      ini_debugf("%s %d = %s", is_drive?"drive":"image", drive, p);
	      if(drive >= 0 && drive < (is_drive?MAX_DRIVES:MAX_IMAGES))
		sdc_set_default(is_drive?drive:(drive+MAX_DRIVES), p);
	    }
	  }
	}
      }

      // check for variables
      if(strncasecmp(buffer, "var ", 4) == 0) {
	
	// --- parse 'var x=0` style lines ---
	// skip "var"
	char *p = buffer+4;
	// skip to first char
	while(*p && iswhite(*p)) p++;
	if(*p) {	  
	  char id = *p++;
	    // skip until '='
	  while(*p && *p != '=') p++;
	  p++;  // skip =
	  if(*p) {
	    // skip all whites
	    while(*p && iswhite(*p)) p++;
	    if(*p) {
	      int value = atoi(p);
	      ini_debugf("var %c = %d", id, value);
	      
	      // overlay settings live in /companion.ini, not in the core files
	      if(!overlay_is_id(id))
		menu_set_value(id, value);
	    }
	  }
	}
      }
    }
    f_close(&fil);
  } else {
    if(name) free(filename);
    ini_debugf("Error opening file %s", filename);
    sdc_unlock();
    return -1;
  }
  if(name) free(filename);
  sdc_unlock();
  return 0;
}

void inifile_write(char *name) {
  char *filename = (char*)settings_file[core_id];
  if(name) {
    filename = malloc(strlen(CARD_MOUNTPOINT) + strlen(name) + 2);  // MP+'/'+name+'\0'
    strcpy(filename, CARD_MOUNTPOINT);
    strcat(filename, "/");
    strcat(filename, name);
  }

  ini_debugf("Write settings to %s", filename);
  
  sdc_lock();  // get exclusive access to the file system
  
  // saving does not work, yet, as there is no SD card write support by now
  FIL file;
  if(f_open(&file, filename, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {    
    f_puts("; FPGA Companion settings\n", &file);

    // write variable values
    f_puts("\n; variables\n", &file);

    if(!cfg) {    
      menu_legacy_variable_t *vars = menu_get_vars();
      for(int i=0;vars[i].id;i++) {
	if(overlay_is_id(vars[i].id)) continue;
	char str[10];
	sprintf(str, "var %c=%d\n", vars[i].id, vars[i].value);
	f_puts(str, &file);
      }
    } else {
      menu_variable_t **vars = menu_get_variables();
      for(int i=0;vars[i];i++) {
	if(overlay_is_id(vars[i]->id)) continue;
	char str[10];
	sprintf(str, "var %c=%d\n", vars[i]->id, vars[i]->value);
	f_puts(str, &file);
      }
    }

    // write image file names
    f_puts("\n; image files\n", &file);

    for(int drive=0;drive<MAX_DRIVES+MAX_IMAGES;drive++) {
      char *cwd = sdc_get_cwd(drive);
      char *image = sdc_get_image_name(drive);

      if(cwd && image) {
	char str[strlen(cwd) + strlen(image) + 12];
	sprintf(str, "%s%d=%s/%s\n", (drive<MAX_DRIVES)?"drive":"image",
		(drive<MAX_DRIVES)?drive:(drive-MAX_DRIVES), cwd, image);
	f_puts(str, &file);
      }      
    }
    
    f_puts("\n", &file);
    
    f_close(&file);  
  } else
    ini_debugf("Error opening file");
  
  if(name) free(filename);
  sdc_unlock();
}

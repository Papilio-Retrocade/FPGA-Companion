/*
  overlay.c - "Overlays" menu and /companion.ini for papilio_overlay

  Two values, kept for all cores (not per core):
    s  status overlay: Off | On activity | Always
    d  debug overlay:  Off | On
  They are loaded at boot, sent to the core after core detection (the
  Companion restarts on every core switch) and saved when changed in the menu.
  Cores without the overlay ignore the ids.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <ff.h>

#include "overlay.h"
#include "sdc.h"
#include "sysctrl.h"
#include "debug.h"

#define OVERLAY_INI CARD_MOUNTPOINT "/companion.ini"

static int ov_status = 0;
static int ov_debug  = 0;

bool overlay_is_id(int id) {
  return id == OVERLAY_ID_STATUS || id == OVERLAY_ID_DEBUG;
}

int overlay_get(int id) {
  return id == OVERLAY_ID_STATUS ? ov_status : ov_debug;
}

static void overlay_save(void) {
  FIL f;
  sdc_lock();
  if(f_open(&f, OVERLAY_INI, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
    char str[64];
    f_puts("; FPGA Companion settings (all cores)\n", &f);
    sprintf(str, "status=%d\n", ov_status);
    f_puts(str, &f);
    sprintf(str, "debug=%d\n", ov_debug);
    f_puts(str, &f);
    f_close(&f);
    debugf("OVL: saved %s status=%d debug=%d", OVERLAY_INI, ov_status, ov_debug);
  } else
    debugf("OVL: cannot write %s", OVERLAY_INI);
  sdc_unlock();
}

void overlay_changed(int id, int value) {
  if(id == OVERLAY_ID_STATUS) ov_status = value;
  else if(id == OVERLAY_ID_DEBUG) ov_debug = value;
  else return;
  overlay_save();
}

void overlay_load(void) {
  ov_status = ov_debug = 0;   // default: both off

  FIL f;
  sdc_lock();
  if(f_open(&f, OVERLAY_INI, FA_OPEN_EXISTING | FA_READ) == FR_OK) {
    char line[64];
    while(f_gets(line, sizeof(line), &f)) {
      char *c = strchr(line, ';');
      if(c) *c = 0;
      char *eq = strchr(line, '=');
      if(!eq) continue;
      *eq = 0;
      char *key = line;
      while(*key && isspace((unsigned char)*key)) key++;
      for(char *e = key + strlen(key); e > key && isspace((unsigned char)e[-1]); ) *--e = 0;
      int v = atoi(eq + 1);
      if(strcasecmp(key, "status") == 0)     ov_status = (v < 0 || v > 2) ? 0 : v;
      else if(strcasecmp(key, "debug") == 0) ov_debug  = (v < 0 || v > 1) ? 0 : v;
    }
    f_close(&f);
    debugf("OVL: loaded status=%d debug=%d", ov_status, ov_debug);
  } else
    debugf("OVL: no %s, overlays off", OVERLAY_INI);
  sdc_unlock();
}

void overlay_send(void) {
  sys_set_val(OVERLAY_ID_STATUS, ov_status);
  sys_set_val(OVERLAY_ID_DEBUG, ov_debug);
}

/* ---------------- built-in string menus ---------------- */

// highest form number any "S,label,n" entry points to, starting from form 0
static int legacy_form_count(const char **forms) {
  int count = 1;
  for(int f = 0; f < count; f++) {
    for(const char *s = forms[f]; s && *s; ) {
      if(s[0] == 'S' && s[1] == ',') {
        const char *p = strchr(s + 2, ',');
        if(p) { int n = atoi(p + 1); if(n + 1 > count) count = n + 1; }
      }
      s = strchr(s, ';');
      if(!s) break;
      s++;
    }
  }
  return count;
}

void overlay_extend_legacy(const char ***forms, menu_legacy_variable_t **vars) {
  const char **old = *forms;
  int n = legacy_form_count(old);

  // entry number of the new item in the main form (title is entry 0)
  int entry = 0;
  for(const char *s = old[0]; (s = strchr(s, ';')); s++) entry++;

  // main form + "S,Overlays,<n>;" at the end
  char tail[24];
  sprintf(tail, "S,Overlays,%d;", n);
  char *main_form = malloc(strlen(old[0]) + strlen(tail) + 1);
  strcpy(main_form, old[0]);
  strcat(main_form, tail);

  char *ov_form = malloc(160);
  sprintf(ov_form, "Overlays,0|%d;"
          "L,Status overlay:,Off|On activity|Always,%c;"
          "L,Debug overlay:,Off|On,%c;", entry, OVERLAY_ID_STATUS, OVERLAY_ID_DEBUG);

  const char **nf = malloc((n + 1) * sizeof(char *));
  for(int i = 0; i < n; i++) nf[i] = old[i];
  nf[0] = main_form;
  nf[n] = ov_form;
  *forms = nf;

  int nv = 0; while((*vars)[nv].id) nv++;
  menu_legacy_variable_t *v = malloc((nv + 3) * sizeof(menu_legacy_variable_t));
  int k = 0;
  for(int i = 0; i < nv; i++)
    if(!overlay_is_id((*vars)[i].id))
      memcpy(&v[k++], &(*vars)[i], sizeof(menu_legacy_variable_t));
  // the id member is const: fill new entries from initialised temporaries
  const menu_legacy_variable_t vs = { OVERLAY_ID_STATUS, { ov_status } };
  const menu_legacy_variable_t vd = { OVERLAY_ID_DEBUG,  { ov_debug } };
  const menu_legacy_variable_t ve = { 0, { 0 } };
  memcpy(&v[k++], &vs, sizeof(vs));
  memcpy(&v[k++], &vd, sizeof(vd));
  memcpy(&v[k],   &ve, sizeof(ve));
  *vars = v;
}

/* ---------------- XML menus ---------------- */

static config_list_t *xml_list(unsigned char id, const char *label, const char **opts, int cnt, int def) {
  config_list_t *l = calloc(1, sizeof(config_list_t));
  l->id = id;
  l->label = strdup(label);
  l->def = def;
  l->listentries = calloc(cnt + 1, sizeof(config_listentry_t *));
  for(int i = 0; i < cnt; i++) {
    l->listentries[i] = malloc(sizeof(config_listentry_t));
    l->listentries[i]->label = strdup(opts[i]);
    l->listentries[i]->value = i;
  }
  return l;
}

void overlay_extend_xml(config_t *c) {
  if(!c || !c->menu) return;

  static const char *st[] = { "Off", "On activity", "Always" };
  static const char *db[] = { "Off", "On" };

  config_menu_t *sub = malloc(sizeof(config_menu_t));
  sub->label = strdup("Overlays");
  sub->entries = calloc(3, sizeof(config_menu_entry_t));
  sub->entries[0].type = CONFIG_MENU_ENTRY_LIST;
  sub->entries[0].list = xml_list(OVERLAY_ID_STATUS, "Status overlay:", st, 3, ov_status);
  sub->entries[1].type = CONFIG_MENU_ENTRY_LIST;
  sub->entries[1].list = xml_list(OVERLAY_ID_DEBUG, "Debug overlay:", db, 2, ov_debug);
  sub->entries[2].type = CONFIG_MENU_ENTRY_UNKNOWN;

  int cnt = 0; while(c->menu->entries[cnt].type != CONFIG_MENU_ENTRY_UNKNOWN) cnt++;
  c->menu->entries = reallocarray(c->menu->entries, cnt + 2, sizeof(config_menu_entry_t));
  c->menu->entries[cnt].type = CONFIG_MENU_ENTRY_MENU;
  c->menu->entries[cnt].menu = sub;
  c->menu->entries[cnt + 1].type = CONFIG_MENU_ENTRY_UNKNOWN;
}

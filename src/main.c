/*
  main.c - MiSTeryNano FPGA Companion Pi Pico variant

*/

#include "../mcu_hw.h"

#ifdef ESP_PLATFORM
#include "wifi_log.h"
#include "usb_host_ctrl.h"
#endif

#include "../config.h"
#include "../sysctrl.h"
#include "../sdc.h"
#include "../osd.h"
#include "../menu.h"
#include "../core.h"
#include "../inifile.h"
#include "../debug.h"
#include "../xml.h"

/*-----------------------------------------------------------*/
/*---            main FPGA communication task            ----*/
/*-----------------------------------------------------------*/

TaskHandle_t com_task_handle;

static void com_task(__attribute__((unused)) void *p ) {
  debugf("Starting main communication task");
  
  // startup FPGA, this will also put the core into reset
  if(sys_wait4fpga()) {
    // FPGA is ready and can be talked to

    // initialitze SD card
    sdc_init();
    
    // try to load a config .xml from sd card. If the core has identified itself,
    // then e.g. atarist.xml will be read. otherwise config.xml
    FIL fil;
    if(f_open(&fil, sys_get_config_name(), FA_OPEN_EXISTING | FA_READ) == FR_OK) {
      config_init();

      UINT br; char c;
      debugf("XML config open");

      // read byte by byte. Slow but that doesn't hurt ...
      FRESULT r = f_read(&fil, &c, 1, &br);
      while(r == FR_OK && br) {
	xml_parse(c);      
	r = f_read(&fil, &c, 1, &br);
      }    
      f_close(&fil);

      config_dump();
    } else {
      // no XML on SD card, try to load the menu the core carries itself
      // (e.g. NanoApple2's apple2_xml.hex; ported from MiSTle FPGA-Companion).
      // Only for cores without a built-in legacy menu: the C64, 2600, ...
      // cores don't implement SPI_SYS_READ_CFG, so they keep v2.2.8 behaviour.
      char *cfg_str = core_has_legacy_menu() ? NULL : sys_get_config();
      if(cfg_str) {
	debugf("Loading XML config from core");
	config_init();
	char *c = cfg_str;
	while(*c) xml_parse(*c++);
	config_dump();
      } else
	debugf("No XML config, neither on sd card nor in core");
    }

    // process any pending interrupt. Filter out irq 1 which is the
    // FPGA cold boot event which we ignore since we just booted outselves
    sys_handle_interrupts(sys_irq_ctrl(0xff) & 0xfe);
    
    // by default, DB9 interrupts are disabled. Reading
    // the DB9 state enables them. This is what hid_handle_event
    // does.
    hid_handle_event();

    if(!cfg) {
      // finally release FPGA from reset
      sys_set_val('R', 0);
    }
      
    // initialize on-screen-display and menu system
    osd_init();    
    menu_init();

    // open disk images, either defaults set in sdc_init or
    // user configure ones from the ini file
    sdc_mount_defaults();

    if(menu_boot_hold_active()) {
      // The core is held in reset for its rom images. They are uploaded while the main
      // loop below serves the core's requests, the ready action releases the reset
      // when that is done. If nothing needs to be uploaded the core is released here.
      menu_boot_check_uploads();
    } else {
      // cold reset so the C64 boots with default images (especially CRT) already loaded.
      // Without this, the CPU starts before the CRT ROM is in SDRAM and ignores it.
      sys_set_val('R', 3);
      sys_set_val('R', 0);
    }
  }

  debugf("Entering main loop");

#ifdef ESP_PLATFORM
  usb_host_ctrl_update_led();
#endif
  
  for(;;) {
    mcu_hw_irq_ack();  // re-enable interrupt
    
    ulTaskNotifyTake( pdTRUE, portMAX_DELAY);    
    sys_handle_interrupts(sys_irq_ctrl(0xff));      
  }
}

#ifdef ESP_PLATFORM
void app_main( void )
#else
int main( void )
#endif
{
  mcu_hw_init();
  
  // run FPGA com thread
  xTaskCreate( com_task, "FPGA Com", 4096, NULL, CONFIG_MAX_PRIORITY-1, &com_task_handle );

  mcu_hw_main_loop();

#ifndef ESP_PLATFORM
  return 0;
#endif
}
/*-----------------------------------------------------------*/


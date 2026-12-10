/**
 * @file "epd_board_specific.h"
 * @brief Board-specific functions that are only conditionally defined.
 */

#pragma once

#include <stdint.h>
#include <esp_err.h>

/** Power up a V7 board, shutting down the panel if its power rails fail to start. */
esp_err_t epd_poweron_v7_checked(void);

/** Power controller registers at the end of a V7 power-on attempt, or -1 on read error. */
typedef struct {
    int enable;
    int power_good;
    int interrupt1;
    int interrupt2;
} EpdV7PowerStatus;
/** Capture status before shutting down the power rails on failure. */
esp_err_t epd_poweron_v7_with_status(EpdV7PowerStatus* status);
/** Sample the active power rails and clear-on-read fault registers before poweroff. */
esp_err_t epd_v7_read_temperature(int* degrees);
esp_err_t epd_v7_read_power_status(EpdV7PowerStatus* status);

/** This is a Lilygo47 specific function

  This is a work around a hardware issue with the Lilygo47 epd_poweroff() turns off the epaper
 completely however the hardware of the Lilygo47 is different than the official boards. Which means
 that on the Lilygo47 this disables power to the touchscreen.

  This is a workaround to allow to disable display power but not the touch screen.
  On the Lilygo the epd power flag was re-purposed as power enable
  for everything. This is a hardware thing.
 \warning This workaround may still leave power on to epd and as such may cause other problems such
 as grey screen.

  Please use epd_poweroff() and epd_deinit() whenever you sleep the system.
  The following code can be used to sleep the lilygo and power down the peripherals and wake the
 unit on touch. However is should be noted that the touch controller is not powered and as such the
 touch coordinates will not be captured. Arduino specific code: \code{.c} epd_poweroff();
  epd_deinit();
  esp_sleep_enable_ext1_wakeup(GPIO_SEL_13, ESP_EXT1_WAKEUP_ANY_HIGH);
  esp_deep_sleep_start();
  \endcode
*/
void epd_powerdown_lilygo_t5_47();
void epd_powerdown() __attribute__((deprecated));

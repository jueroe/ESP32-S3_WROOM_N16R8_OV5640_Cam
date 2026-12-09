/*
 * Chip temperature of the ESP32-S3 itself.  Shown on the configuration page and
 * in the status JSON: together with the copper foil on the sensor it is the
 * number to watch when the camera runs at 1920x1080.
 */

#pragma once

#include <stdbool.h>

#include "esp_err.h"

/** Install and enable the sensor; call once at start. */
esp_err_t thermal_init(void);

/** Current die temperature in degrees Celsius; false while unavailable. */
bool thermal_read(float *celsius);

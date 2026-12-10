/*
 * Illumination switched together with the camera sensor.
 *
 * The LED string hangs on a low-side Darlington switch driven by
 * BOARD_LAMP_GPIO (see board.h).  The output is high exactly while the sensor
 * is powered: camera.c switches it on after esp_camera_init() succeeded and off
 * before esp_camera_deinit(), so the lamp follows the idle timeout and never
 * burns while nobody looks.  Whether the lamp is used at all is a setting on
 * the configuration page (netcfg_t.lamp).
 */

#pragma once

#include <stdbool.h>

#include "esp_err.h"

/**
 * Configure the output and leave it off.  Call it early in app_main() so the
 * lamp cannot glow during boot; repeated calls are free.
 */
esp_err_t lamp_init(void);

/** Switch on - only if the setting allows it. */
void lamp_on(void);

/** Switch off. */
void lamp_off(void);

/** True while the output drives the transistor. */
bool lamp_is_on(void);

/**
 * Level actually present on the lamp pin (0/1), or -1 when no lamp is fitted.
 * Reads the pad back, so a dark LED with "on" in the status means the supply
 * collapsed rather than the firmware giving up.
 */
int lamp_read_level(void);

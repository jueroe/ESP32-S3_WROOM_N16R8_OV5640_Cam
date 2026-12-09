/*
 * The OV5640, switched on demand.
 *
 * The sensor is only powered while somebody looks at the stream: the web
 * server takes a reference with camera_acquire() before the first frame and
 * gives it back when the last viewer is gone.  main.c calls camera_tick() once
 * per second; when no viewer is left for `timeout_s` seconds the driver is
 * shut down completely (XCLK stopped, DMA stopped, frame buffer freed).  That
 * is the main lever against the self-heating of the sensor and the PSRAM
 * traffic of a continuously running camera.
 *
 * All access to the driver is serialised through one mutex, so a settings
 * change from the configuration page never lands in the middle of a frame.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_camera.h"
#include "esp_err.h"

/** One selectable resolution, in the order the configuration page shows it. */
typedef struct {
    const char *label; /* "1920x1080 (Full HD)" */
    framesize_t value;
} camera_framesize_t;

/** Table of the supported resolutions; `count` may be NULL. */
const camera_framesize_t *camera_framesizes(size_t *count);

/** Create the mutex.  No hardware is touched. */
esp_err_t camera_init_module(void);

/**
 * Take a reference and start the sensor if it is off.
 *
 * Every successful call has to be paired with camera_release().
 */
esp_err_t camera_acquire(void);

/** Give a reference back; the sensor keeps running until it idles out. */
void camera_release(void);

/** True while the sensor is powered and streaming. */
bool camera_is_active(void);

/** Number of streams/snapshots currently holding a reference. */
int camera_viewer_count(void);

/** Detected sensor ("OV5640") or "-" while the sensor is off. */
const char *camera_sensor_name(void);

/** Push the settings from NVS into the running sensor (no-op while off). */
esp_err_t camera_apply_settings(void);

/** Call once per second: powers the sensor down after the idle timeout. */
void camera_tick(void);

/** Next JPEG frame, or NULL.  Pair with camera_give(). */
camera_fb_t *camera_grab(void);
void camera_give(camera_fb_t *fb);

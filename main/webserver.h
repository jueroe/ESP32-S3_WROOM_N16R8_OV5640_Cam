/*
 * The web server: camera page, MJPEG stream, snapshot, settings and status.
 *
 *   GET  /                camera page with the live picture and the gear button
 *   GET  /stream          MJPEG stream (multipart/x-mixed-replace)
 *   GET  /capture         single JPEG frame
 *   GET  /config          settings page
 *   GET  /config/scan     fresh network scan, then back to the settings page
 *   POST /config/save     store the settings
 *   POST /config/cancel   back to the camera page without changes
 *   GET  /api/status      JSON for scripts and for the camera page
 *
 * The camera is started by the first request for /stream or /capture and kept
 * running while a viewer holds the connection (see camera.c).
 */

#pragma once

#include "esp_err.h"

/** Start the server on port 80.  Call after the network or the access point is up. */
esp_err_t webserver_start(void);

/** Stop the server again. */
void webserver_stop(void);

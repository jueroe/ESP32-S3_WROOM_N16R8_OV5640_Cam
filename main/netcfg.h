/*
 * All settings that survive a reboot: WLAN, device name and the camera
 * parameters.
 *
 * The compile time values in netcfg_defaults.h are only the defaults; as soon
 * as the configuration page stored something in NVS, that wins.
 * netcfg_defaults.h is optional: without it the device starts without network
 * and opens its own access point for the first setup (see
 * netcfg_defaults.example.h).
 *
 * NVS namespace "cam".
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/* Optional per-installation defaults; every value has a fallback below. */
#if defined(__has_include)
#if __has_include("netcfg_defaults.h")
#include "netcfg_defaults.h"
#endif
#endif

#ifndef NETCFG_DEFAULT_SSID
#define NETCFG_DEFAULT_SSID ""
#endif
#ifndef NETCFG_DEFAULT_PASSWORD
#define NETCFG_DEFAULT_PASSWORD ""
#endif
#ifndef NETCFG_DEFAULT_NAME
#define NETCFG_DEFAULT_NAME "ESP32-Cam"
#endif
#ifndef NETCFG_DEFAULT_AP_PASSWORD
#define NETCFG_DEFAULT_AP_PASSWORD "esp32cam"
#endif
#ifndef NETCFG_WIFI_TIMEOUT_MS
#define NETCFG_WIFI_TIMEOUT_MS 20000
#endif

#define NETCFG_SSID_MAX      32
#define NETCFG_PASSWORD_MAX  64
#define NETCFG_NAME_MAX      32
#define NETCFG_HOSTNAME_MAX  32

/* Limits of the values the configuration page accepts */
#define NETCFG_QUALITY_MIN   6
#define NETCFG_QUALITY_MAX   40
#define NETCFG_FPS_MIN       1
#define NETCFG_FPS_MAX       20
#define NETCFG_TIMEOUT_MAX   600 /* seconds, 0 = never switch the sensor off */
#define NETCFG_LEVEL_MIN     (-2)
#define NETCFG_LEVEL_MAX     2

typedef struct {
    char ssid[NETCFG_SSID_MAX + 1];
    char password[NETCFG_PASSWORD_MAX + 1];
    char name[NETCFG_NAME_MAX + 1]; /* shown in the browser, router and log */
    char hostname[NETCFG_HOSTNAME_MAX + 1]; /* mDNS/DHCP name, empty = from name */
    uint8_t framesize;              /* index into camera_framesizes() */
    uint8_t quality;                /* JPEG quality, smaller is better */
    uint8_t fps;                    /* frames per second sent to the browser */
    uint16_t timeout_s;             /* idle time until the sensor powers down */
    int8_t brightness;              /* -2 .. +2 */
    int8_t contrast;
    int8_t saturation;
    bool hflip;
    bool vflip;
    bool lamp; /* illumination follows the sensor */
} netcfg_t;

/** Bring up the NVS partition.  Call once before anything else touches NVS. */
esp_err_t netcfg_init(void);

/**
 * Fill `out` with the settings in use: the defaults first, then whatever NVS
 * holds.
 *
 * @return true when the values came from NVS (configured on the device)
 */
bool netcfg_load(netcfg_t *out);

/** Store the settings. */
esp_err_t netcfg_save(const netcfg_t *cfg);

/** Name of this unit for the browser, the router and the log. */
const char *netcfg_device_name(void);

/**
 * Host name for DHCP/mDNS, derived from the device name: ASCII, lower case,
 * spaces and punctuation replaced by "-" ("Garten Kamera" -> "garten-kamera").
 * An explicitly configured host name wins over that.  Falls back to "esp32cam".
 */
void netcfg_hostname(char *out, size_t size);

/** SSID of the setup access point, built from the name and the chip id. */
const char *netcfg_ap_ssid(void);

/** Password of the setup access point, "" opens it. */
const char *netcfg_ap_password(void);

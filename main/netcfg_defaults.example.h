/*
 * Template for main/netcfg_defaults.h - copy it and fill in your own values:
 *
 *     Copy-Item main\netcfg_defaults.example.h main\netcfg_defaults.h
 *
 * main/netcfg_defaults.h is listed in .gitignore, so the WiFi password never
 * lands in the repository.  The file is optional: without it the device starts
 * without network and opens its setup access point, where the WLAN data is
 * entered in the browser.
 */

#pragma once

#define NETCFG_DEFAULT_SSID       "your-network-name"
#define NETCFG_DEFAULT_PASSWORD   "your-password"
#define NETCFG_DEFAULT_NAME       "ESP32-Cam"

/* Setup access point: the name gets the last two bytes of the MAC appended
 * ("ESP32-Cam-A1B2").  A password shorter than 8 characters opens the access
 * point. */
#define NETCFG_DEFAULT_AP_PASSWORD "esp32cam"

/* Time to wait for an IP address before the setup access point is opened */
#define NETCFG_WIFI_TIMEOUT_MS     20000

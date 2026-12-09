/*
 * WLAN station and the setup access point.
 *
 * The device logs into the network from NVS (see netcfg.h); netcfg_defaults.h
 * only holds the values for the very first start.  When there is no network
 * data or the network cannot be reached, main.c opens the access point of
 * this module and the same web server answers on 192.168.4.1.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/* One entry of a scan result */
typedef struct {
    char ssid[33];
    int8_t rssi;
    bool secured; /* needs a password */
} wifi_ap_info_t;

/** Bring up NVS-backed WiFi in station mode, register the handlers.  Idempotent. */
esp_err_t wifi_init(void);

/**
 * Log into `ssid`.
 *
 * Blocks until an IP address was obtained or the retries are used up.
 *
 * @param timeout_ms total time to wait for an address
 * @return true when the device has an IP address
 */
bool wifi_connect(const char *ssid, const char *password, uint32_t timeout_ms);

/**
 * Scan for networks and copy the strongest `max` into `out` (strongest first,
 * hidden and nameless entries skipped).  Returns the number of entries written.
 */
int wifi_scan_networks(wifi_ap_info_t *out, int max);

/**
 * Start the setup access point next to the (idle) station interface, so that
 * scanning keeps working.
 *
 * @param password NULL or shorter than 8 characters opens the access point
 * @param ip       receives the address of the access point, e.g. "192.168.4.1"
 */
esp_err_t wifi_start_ap(const char *ssid, const char *password, char *ip, size_t ip_size);

/** True while an IP address is assigned. */
bool wifi_is_connected(void);

/** Current IPv4 address as text, or "-" while not connected. */
const char *wifi_ip_address(void);

/** Signal strength of the current link in dBm, 0 while not connected. */
int wifi_rssi(void);

/** Log the negotiated link parameters (channel, protocol, power save, TX power). */
void wifi_log_link(void);

/**
 * Details of the current link: name of the access point the unit is associated
 * with and its channel.
 *
 * @return false while not connected
 */
bool wifi_link_info(char *ssid, size_t ssid_size, int *channel);

/** Address of the setup access point, "-" while it is not running. */
const char *wifi_ap_ip_address(void);

/** True while the setup access point is running. */
bool wifi_ap_active(void);

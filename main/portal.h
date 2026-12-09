/*
 * Captive portal DNS for the setup access point.
 *
 * While the access point is open, every name is answered with the address of
 * the device, so phones and laptops open the configuration page by themselves
 * instead of showing "no internet".
 */

#pragma once

#include "esp_err.h"

/** Start the responder task; call it once after wifi_start_ap(). */
esp_err_t portal_dns_start(void);

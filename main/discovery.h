/*
 * mDNS announcement: the camera is reachable as http://<hostname>.local, which
 * survives a new DHCP lease and does not depend on the router's DNS.
 */

#pragma once

#include "esp_err.h"

/** Start the responder.  Safe to call more than once. */
esp_err_t discovery_start(void);

/** Stop the responder (not used while the device runs). */
void discovery_stop(void);

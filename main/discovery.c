#include "discovery.h"

#include <stdbool.h>

#include "esp_log.h"
#include "mdns.h"

#include "netcfg.h"

static const char *TAG = "discovery";

static bool s_started;

esp_err_t discovery_start(void)
{
    if (s_started) {
        return ESP_OK;
    }

    esp_err_t err = mdns_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mdns_init: %s", esp_err_to_name(err));
        return err;
    }

    char hostname[33];
    netcfg_hostname(hostname, sizeof(hostname));

    if ((err = mdns_hostname_set(hostname)) != ESP_OK ||
        (err = mdns_instance_name_set(netcfg_device_name())) != ESP_OK ||
        (err = mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0)) != ESP_OK) {
        ESP_LOGW(TAG, "the mDNS announcement is incomplete: %s", esp_err_to_name(err));
        return err;
    }

    s_started = true;
    ESP_LOGI(TAG, "reachable as http://%s.local", hostname);
    return ESP_OK;
}

void discovery_stop(void)
{
    if (!s_started) {
        return;
    }
    mdns_free();
    s_started = false;
}

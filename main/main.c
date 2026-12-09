#include <stdbool.h>
#include <stdint.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "camera.h"
#include "discovery.h"
#include "lamp.h"
#include "netcfg.h"
#include "portal.h"
#include "thermal.h"
#include "webserver.h"
#include "wifi.h"

static const char *TAG = "webcam";

/* 1 = switch the camera on at boot, grab one frame and log its size.  Useful
 * after a change of the pin mapping in board.h; leave it at 0 in normal use. */
#define APP_CAMERA_SELFTEST 0

#if APP_CAMERA_SELFTEST
static void camera_selftest(void)
{
    if (camera_acquire() != ESP_OK) {
        ESP_LOGE(TAG, "self test: the camera did not start");
        return;
    }
    camera_fb_t *frame = camera_grab();
    if (frame == NULL) {
        ESP_LOGE(TAG, "self test: the sensor delivered no frame");
    } else {
        ESP_LOGI(TAG, "self test: %ux%u JPEG, %u bytes", (unsigned)frame->width,
                 (unsigned)frame->height, (unsigned)frame->len);
        camera_give(frame);
    }
    camera_release();
}
#endif

/*
 * Start behaviour: log into the configured network and serve the camera page
 * there.  When there is no network data or the network is not reachable, the
 * device opens its own access point, so the WLAN data can be entered in the
 * browser on the phone (http://192.168.4.1/).
 *
 * The camera itself is not started here: the web server switches it on with
 * the first viewer and camera_tick() switches it off again afterwards, which
 * keeps the sensor (and the board) at ambient temperature while nobody looks.
 */

void app_main(void)
{
    ESP_LOGI(TAG, "ESP32-S3-WROOM-1 N16R8 camera, OV5640");
    ESP_LOGI(TAG, "PSRAM: %u bytes free of %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM));

    ESP_ERROR_CHECK(netcfg_init());
    /* first, so the illumination stays dark from the very first moment */
    lamp_init();
    ESP_ERROR_CHECK(camera_init_module());
    thermal_init(); /* the die temperature is nice to know, not required */

    netcfg_t cfg;
    netcfg_load(&cfg);

    ESP_ERROR_CHECK(wifi_init());

    bool online = false;
    if (cfg.ssid[0] != '\0') {
        online = wifi_connect(cfg.ssid, cfg.password, NETCFG_WIFI_TIMEOUT_MS);
    } else {
        ESP_LOGW(TAG, "no network configured yet");
    }

    if (online) {
        discovery_start();
    } else {
        ESP_LOGW(TAG, "opening the setup access point");
        char ip[16];
        if (wifi_start_ap(netcfg_ap_ssid(), netcfg_ap_password(), ip, sizeof(ip)) == ESP_OK) {
            ESP_LOGI(TAG, "connect to \"%s\" (password \"%s\") and open http://%s/",
                     netcfg_ap_ssid(), netcfg_ap_password(), ip);
            portal_dns_start();
        } else {
            ESP_LOGE(TAG, "the setup access point is not available either");
        }
    }

    ESP_ERROR_CHECK(webserver_start());
    ESP_LOGI(TAG, "camera off until the page is opened (idle timeout %u s)",
             (unsigned)cfg.timeout_s);

#if APP_CAMERA_SELFTEST
    camera_selftest();
#endif

    while (true) {
        camera_tick();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

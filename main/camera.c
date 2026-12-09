#include "camera.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "board.h"
#include "lamp.h"
#include "netcfg.h"

static const char *TAG = "camera";

/* The frame buffer is allocated once with this size and has to cover the
 * largest JPEG the sensor can produce at the worst quality setting: a
 * 1920x1080 frame at quality 6 is roughly 500 KB.  The automatic default of
 * the driver (width * height / 5) is too tight for that, and it would not
 * follow a resolution change made on the configuration page. */
#define CAMERA_JPEG_BUFFER_BYTES (768 * 1024)

/* Two frame buffers: one being sent, one being filled.  Two viewers therefore
 * do not block each other (see the .fb_count comment in start_locked()). */
#define CAMERA_FRAME_BUFFERS 2

static const camera_framesize_t k_framesizes[] = {
    {"1920x1080 (Full HD)", FRAMESIZE_FHD},
    {"1280x720 (HD)", FRAMESIZE_HD},
    {"1024x768 (XGA)", FRAMESIZE_XGA},
    {"800x600 (SVGA)", FRAMESIZE_SVGA},
    {"640x480 (VGA)", FRAMESIZE_VGA},
};

static SemaphoreHandle_t s_lock;
static int s_viewers;
static bool s_running;
static int64_t s_last_used_us;
static char s_sensor_name[16] = "-";

const camera_framesize_t *camera_framesizes(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(k_framesizes) / sizeof(k_framesizes[0]);
    }
    return k_framesizes;
}

static void apply_sensor(sensor_t *s, const netcfg_t *cfg)
{
    const camera_framesize_t *sizes = camera_framesizes(NULL);
    const camera_framesize_t *size = &sizes[cfg->framesize];

    if (s->set_framesize != NULL && s->set_framesize(s, size->value) != 0) {
        ESP_LOGW(TAG, "the sensor rejected %s", size->label);
    }
    if (s->set_quality != NULL) {
        s->set_quality(s, cfg->quality);
    }
    if (s->set_brightness != NULL) {
        s->set_brightness(s, cfg->brightness);
    }
    if (s->set_contrast != NULL) {
        s->set_contrast(s, cfg->contrast);
    }
    if (s->set_saturation != NULL) {
        s->set_saturation(s, cfg->saturation);
    }
    if (s->set_hmirror != NULL) {
        s->set_hmirror(s, cfg->hflip ? 1 : 0);
    }
    if (s->set_vflip != NULL) {
        s->set_vflip(s, cfg->vflip ? 1 : 0);
    }
}

/* Called with the mutex held. */
static esp_err_t start_locked(void)
{
    if (s_running) {
        return ESP_OK;
    }

    netcfg_t cfg;
    netcfg_load(&cfg);
    const camera_framesize_t *sizes = camera_framesizes(NULL);

    const camera_config_t config = {
        .pin_pwdn = BOARD_CAM_PIN_PWDN,
        .pin_reset = BOARD_CAM_PIN_RESET,
        .pin_xclk = BOARD_CAM_PIN_XCLK,
        .pin_sccb_sda = BOARD_CAM_PIN_SIOD,
        .pin_sccb_scl = BOARD_CAM_PIN_SIOC,
        .pin_d7 = BOARD_CAM_PIN_D7,
        .pin_d6 = BOARD_CAM_PIN_D6,
        .pin_d5 = BOARD_CAM_PIN_D5,
        .pin_d4 = BOARD_CAM_PIN_D4,
        .pin_d3 = BOARD_CAM_PIN_D3,
        .pin_d2 = BOARD_CAM_PIN_D2,
        .pin_d1 = BOARD_CAM_PIN_D1,
        .pin_d0 = BOARD_CAM_PIN_D0,
        .pin_vsync = BOARD_CAM_PIN_VSYNC,
        .pin_href = BOARD_CAM_PIN_HREF,
        .pin_pclk = BOARD_CAM_PIN_PCLK,
        .xclk_freq_hz = BOARD_CAM_XCLK_HZ,
        .ledc_timer = LEDC_TIMER_0,
        .ledc_channel = LEDC_CHANNEL_0,
        .pixel_format = PIXFORMAT_JPEG,
        .frame_size = sizes[cfg.framesize].value,
        /* Two buffers so that two viewers (browser + phone) get the latest
         * complete frame instead of fighting over a single one.  The driver
         * then captures continuously while the sensor is on; the idle timeout
         * below still switches it off completely, which is what keeps the board
         * cool when nobody looks. */
        .jpeg_quality = cfg.quality,
        .fb_count = CAMERA_FRAME_BUFFERS,
        .fb_location = CAMERA_FB_IN_PSRAM,
        .grab_mode = CAMERA_GRAB_LATEST,
        .sccb_i2c_port = -1,
        .jpeg_buffer_size = CAMERA_JPEG_BUFFER_BYTES,
    };

    ESP_LOGI(TAG, "powering the sensor up (%s, quality %d)", sizes[cfg.framesize].label,
             cfg.quality);
    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_camera_init: %s", esp_err_to_name(err));
        return err;
    }

    s_running = true;
    sensor_t *sensor = esp_camera_sensor_get();
    if (sensor != NULL) {
        snprintf(s_sensor_name, sizeof(s_sensor_name), "%s",
                 sensor->id.PID == OV5640_PID ? "OV5640" : "unbekannt");
        if (sensor->id.PID != OV5640_PID) {
            ESP_LOGW(TAG, "unexpected sensor id 0x%02x (expected OV5640 = 0x%02x)", sensor->id.PID,
                     OV5640_PID);
        }
        apply_sensor(sensor, &cfg);
    }

    ESP_LOGI(TAG, "sensor ready, PSRAM free: %u bytes", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    /* The illumination is on exactly while the sensor is: it comes up with the
     * first viewer and goes dark with the idle timeout below. */
    lamp_on();
    return ESP_OK;
}

/* Called with the mutex held. */
static void stop_locked(void)
{
    if (!s_running) {
        return;
    }

    const unsigned free_before = (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    /* before the deinit: the lamp must never stay on for a sensor that is gone */
    lamp_off();
    const esp_err_t err = esp_camera_deinit();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_camera_deinit: %s", esp_err_to_name(err));
    }
    s_running = false;
    snprintf(s_sensor_name, sizeof(s_sensor_name), "%s", "-");

    ESP_LOGI(TAG, "sensor off, internal RAM free again: %u bytes",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL) - free_before);
}

esp_err_t camera_init_module(void)
{
    if (s_lock != NULL) {
        return ESP_OK;
    }
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        ESP_LOGE(TAG, "no memory for the mutex");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t camera_acquire(void)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    const esp_err_t err = start_locked();
    if (err == ESP_OK) {
        s_viewers++;
        s_last_used_us = esp_timer_get_time();
    }
    xSemaphoreGive(s_lock);
    return err;
}

void camera_release(void)
{
    if (s_lock == NULL) {
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_viewers > 0) {
        s_viewers--;
    }
    s_last_used_us = esp_timer_get_time();
    xSemaphoreGive(s_lock);
}

bool camera_is_active(void)
{
    return s_running;
}

int camera_viewer_count(void)
{
    return s_viewers;
}

const char *camera_sensor_name(void)
{
    return s_sensor_name;
}

esp_err_t camera_apply_settings(void)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (s_running) {
        sensor_t *sensor = esp_camera_sensor_get();
        if (sensor == NULL) {
            err = ESP_ERR_INVALID_STATE;
        } else {
            netcfg_t cfg;
            netcfg_load(&cfg);
            apply_sensor(sensor, &cfg);
        }
    }
    xSemaphoreGive(s_lock);
    return err;
}

void camera_tick(void)
{
    if (s_lock == NULL) {
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_running && s_viewers == 0) {
        netcfg_t cfg;
        netcfg_load(&cfg);
        const int64_t idle_s = (esp_timer_get_time() - s_last_used_us) / 1000000;
        if (cfg.timeout_s > 0 && idle_s >= (int64_t)cfg.timeout_s) {
            ESP_LOGI(TAG, "no viewer for %lld s, switching the sensor off", (long long)idle_s);
            stop_locked();
        }
    }
    xSemaphoreGive(s_lock);
}

camera_fb_t *camera_grab(void)
{
    if (s_lock == NULL) {
        return NULL;
    }

    /* The mutex also serialises the frame against a settings change from the
     * configuration page; a second viewer waits for the frame in progress. */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    camera_fb_t *fb = s_running ? esp_camera_fb_get() : NULL;
    xSemaphoreGive(s_lock);
    return fb;
}

void camera_give(camera_fb_t *fb)
{
    if (fb == NULL || s_lock == NULL) {
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_camera_fb_return(fb);
    s_last_used_us = esp_timer_get_time();
    xSemaphoreGive(s_lock);
}

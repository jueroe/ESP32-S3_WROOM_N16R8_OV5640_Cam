#include "netcfg.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "camera.h"

static const char *TAG = "netcfg";

#define NETCFG_NAMESPACE "cam"
#define KEY_SSID         "ssid"
#define KEY_PASSWORD     "pass"
#define KEY_NAME         "name"
#define KEY_HOST         "host"
#define KEY_FRAMESIZE    "size"
#define KEY_QUALITY      "qual"
#define KEY_FPS          "fps"
#define KEY_TIMEOUT      "idle"
#define KEY_BRIGHTNESS   "bri"
#define KEY_CONTRAST     "con"
#define KEY_SATURATION   "sat"
#define KEY_HFLIP        "hmir"
#define KEY_VFLIP        "vflip"
#define KEY_LAMP         "lamp"

/* Long enough for the longest value (password: 63 characters plus NUL) */
#define NETCFG_VALUE_MAX 80

static bool s_ready;
static bool s_loaded;
static bool s_from_nvs;
static netcfg_t s_cfg;
static char s_ap_ssid[33];

esp_err_t netcfg_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS had to be erased (%s)", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init: %s", esp_err_to_name(err));
        return err;
    }

    s_ready = true;
    return ESP_OK;
}

static uint8_t clamp_u8(int value, int low, int high)
{
    if (value < low) {
        return (uint8_t)low;
    }
    if (value > high) {
        return (uint8_t)high;
    }
    return (uint8_t)value;
}

static void set_defaults(netcfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->ssid, sizeof(cfg->ssid), "%s", NETCFG_DEFAULT_SSID);
    snprintf(cfg->password, sizeof(cfg->password), "%s", NETCFG_DEFAULT_PASSWORD);
    snprintf(cfg->name, sizeof(cfg->name), "%s", NETCFG_DEFAULT_NAME);
    cfg->framesize = 0; /* 1920x1080, see camera_framesizes() */
    cfg->quality = 12;
    cfg->fps = 10;
    cfg->timeout_s = 10;
    cfg->lamp = true;
}

/* Read one string key into `out`.  A missing or empty key keeps the default. */
static void read_string(nvs_handle_t handle, const char *key, char *out, size_t size)
{
    char value[NETCFG_VALUE_MAX];
    size_t length = sizeof(value);
    if (nvs_get_str(handle, key, value, &length) == ESP_OK && value[0] != '\0') {
        strlcpy(out, value, size);
    }
}

static void load_once(void)
{
    if (s_loaded) {
        return;
    }
    s_loaded = true;
    set_defaults(&s_cfg);

    nvs_handle_t handle;
    if (netcfg_init() != ESP_OK || nvs_open(NETCFG_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        return;
    }

    char ssid[NETCFG_VALUE_MAX];
    size_t length = sizeof(ssid);
    if (nvs_get_str(handle, KEY_SSID, ssid, &length) == ESP_OK && ssid[0] != '\0') {
        strlcpy(s_cfg.ssid, ssid, sizeof(s_cfg.ssid));
        s_from_nvs = true;
        read_string(handle, KEY_PASSWORD, s_cfg.password, sizeof(s_cfg.password));
    }
    read_string(handle, KEY_NAME, s_cfg.name, sizeof(s_cfg.name));
    read_string(handle, KEY_HOST, s_cfg.hostname, sizeof(s_cfg.hostname));

    size_t framesizes = 0;
    camera_framesizes(&framesizes);

    uint8_t value8 = 0;
    if (nvs_get_u8(handle, KEY_FRAMESIZE, &value8) == ESP_OK) {
        s_cfg.framesize = value8 < framesizes ? value8 : 0;
    }
    if (nvs_get_u8(handle, KEY_QUALITY, &value8) == ESP_OK) {
        s_cfg.quality = clamp_u8(value8, NETCFG_QUALITY_MIN, NETCFG_QUALITY_MAX);
    }
    if (nvs_get_u8(handle, KEY_FPS, &value8) == ESP_OK) {
        s_cfg.fps = clamp_u8(value8, NETCFG_FPS_MIN, NETCFG_FPS_MAX);
    }

    uint16_t value16 = 0;
    if (nvs_get_u16(handle, KEY_TIMEOUT, &value16) == ESP_OK) {
        s_cfg.timeout_s = value16 > NETCFG_TIMEOUT_MAX ? NETCFG_TIMEOUT_MAX : value16;
    }

    int8_t level = 0;
    if (nvs_get_i8(handle, KEY_BRIGHTNESS, &level) == ESP_OK) {
        s_cfg.brightness = (int8_t)clamp_u8(level, NETCFG_LEVEL_MIN, NETCFG_LEVEL_MAX);
    }
    if (nvs_get_i8(handle, KEY_CONTRAST, &level) == ESP_OK) {
        s_cfg.contrast = (int8_t)clamp_u8(level, NETCFG_LEVEL_MIN, NETCFG_LEVEL_MAX);
    }
    if (nvs_get_i8(handle, KEY_SATURATION, &level) == ESP_OK) {
        s_cfg.saturation = (int8_t)clamp_u8(level, NETCFG_LEVEL_MIN, NETCFG_LEVEL_MAX);
    }

    if (nvs_get_u8(handle, KEY_HFLIP, &value8) == ESP_OK) {
        s_cfg.hflip = value8 != 0;
    }
    if (nvs_get_u8(handle, KEY_VFLIP, &value8) == ESP_OK) {
        s_cfg.vflip = value8 != 0;
    }
    if (nvs_get_u8(handle, KEY_LAMP, &value8) == ESP_OK) {
        s_cfg.lamp = value8 != 0;
    }

    nvs_close(handle);
}

bool netcfg_load(netcfg_t *out)
{
    load_once();
    if (out != NULL) {
        *out = s_cfg;
    }
    return s_from_nvs;
}

esp_err_t netcfg_save(const netcfg_t *cfg)
{
    if (cfg == NULL || cfg->ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (netcfg_init() != ESP_OK) {
        return ESP_FAIL;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NETCFG_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open: %s", esp_err_to_name(err));
        return err;
    }

    if (err == ESP_OK) err = nvs_set_str(handle, KEY_SSID, cfg->ssid);
    if (err == ESP_OK) err = nvs_set_str(handle, KEY_PASSWORD, cfg->password);
    if (err == ESP_OK) err = nvs_set_str(handle, KEY_NAME, cfg->name);
    if (err == ESP_OK) err = nvs_set_str(handle, KEY_HOST, cfg->hostname);
    if (err == ESP_OK) err = nvs_set_u8(handle, KEY_FRAMESIZE, cfg->framesize);
    if (err == ESP_OK) err = nvs_set_u8(handle, KEY_QUALITY, cfg->quality);
    if (err == ESP_OK) err = nvs_set_u8(handle, KEY_FPS, cfg->fps);
    if (err == ESP_OK) err = nvs_set_u16(handle, KEY_TIMEOUT, cfg->timeout_s);
    if (err == ESP_OK) err = nvs_set_i8(handle, KEY_BRIGHTNESS, cfg->brightness);
    if (err == ESP_OK) err = nvs_set_i8(handle, KEY_CONTRAST, cfg->contrast);
    if (err == ESP_OK) err = nvs_set_i8(handle, KEY_SATURATION, cfg->saturation);
    if (err == ESP_OK) err = nvs_set_u8(handle, KEY_HFLIP, cfg->hflip ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_u8(handle, KEY_VFLIP, cfg->vflip ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_u8(handle, KEY_LAMP, cfg->lamp ? 1 : 0);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "storing the settings failed: %s", esp_err_to_name(err));
        return err;
    }

    s_cfg = *cfg;
    s_from_nvs = true;
    s_loaded = true;
    s_ap_ssid[0] = '\0'; /* rebuilt from the possibly new name */
    char host[NETCFG_HOSTNAME_MAX + 1];
    netcfg_hostname(host, sizeof(host));
    ESP_LOGI(TAG, "stored \"%s\" (%s.local): WLAN \"%s\", %s, quality %d, %d B/s, idle %d s",
             s_cfg.name, host, s_cfg.ssid, camera_framesizes(NULL)[s_cfg.framesize].label,
             s_cfg.quality, s_cfg.fps, s_cfg.timeout_s);
    return ESP_OK;
}

/* Lower case letters and digits stay, everything else becomes a single
 * separating "-" (never two in a row, never at the end). */
static void sanitize(const char *source, char *out, size_t size, size_t limit, bool lower)
{
    size_t used = 0;
    for (size_t i = 0; source[i] != '\0' && used < limit; i++) {
        char byte = source[i];
        const bool letter = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
        if (letter && lower) {
            byte = (char)(byte | 0x20);
            out[used++] = byte;
        } else if (letter || (byte >= '0' && byte <= '9')) {
            out[used++] = byte;
        } else if (used > 0 && out[used - 1] != '-') {
            out[used++] = '-';
        }
    }
    while (used > 0 && out[used - 1] == '-') {
        used--;
    }
    out[used] = '\0';
}

const char *netcfg_device_name(void)
{
    load_once();
    return s_cfg.name;
}

void netcfg_hostname(char *out, size_t size)
{
    load_once();
    if (out == NULL || size == 0) {
        return;
    }

    /* An explicit name from the configuration page wins; it was validated
     * there already (lower case ASCII, digits and "-"). */
    if (s_cfg.hostname[0] != '\0') {
        snprintf(out, size, "%s", s_cfg.hostname);
        return;
    }

    const size_t limit = size > 33 ? 32 : size - 1;
    sanitize(s_cfg.name, out, size, limit, true);
    if (out[0] == '\0') {
        snprintf(out, size, "%s", "esp32cam");
    }
}

const char *netcfg_ap_ssid(void)
{
    load_once();
    if (s_ap_ssid[0] == '\0') {
        char base[24];
        sanitize(s_cfg.name, base, sizeof(base), sizeof(base) - 1, false);
        if (base[0] == '\0') {
            snprintf(base, sizeof(base), "%s", "ESP32-Cam");
        }

        /* two bytes of the MAC keep several cameras apart in the same room */
        uint8_t mac[6] = {0};
        esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
        snprintf(s_ap_ssid, sizeof(s_ap_ssid), "%s-%02X%02X", base, mac[4], mac[5]);
    }
    return s_ap_ssid;
}

const char *netcfg_ap_password(void)
{
    return NETCFG_DEFAULT_AP_PASSWORD;
}

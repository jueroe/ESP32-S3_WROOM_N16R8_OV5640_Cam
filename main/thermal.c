#include "thermal.h"

#include <stddef.h>

#include "driver/temperature_sensor.h"
#include "esp_log.h"

static const char *TAG = "thermal";

static temperature_sensor_handle_t s_sensor;

esp_err_t thermal_init(void)
{
    if (s_sensor != NULL) {
        return ESP_OK;
    }

    /* The S3 calibration covers roughly -10..80 °C; a wider request is
     * rejected with "Out of testing range". */
    const temperature_sensor_config_t config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    esp_err_t err = temperature_sensor_install(&config, &s_sensor);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "temperature_sensor_install: %s", esp_err_to_name(err));
        s_sensor = NULL;
        return err;
    }

    err = temperature_sensor_enable(s_sensor);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "temperature_sensor_enable: %s", esp_err_to_name(err));
        temperature_sensor_uninstall(s_sensor);
        s_sensor = NULL;
    }
    return err;
}

bool thermal_read(float *celsius)
{
    if (s_sensor == NULL || celsius == NULL) {
        return false;
    }

    float value = 0.0f;
    if (temperature_sensor_get_celsius(s_sensor, &value) != ESP_OK) {
        return false;
    }
    *celsius = value;
    return true;
}

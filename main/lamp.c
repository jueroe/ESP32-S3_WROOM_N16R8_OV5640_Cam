#include "lamp.h"

#include "driver/gpio.h"
#include "esp_log.h"

#include "board.h"
#include "netcfg.h"

static const char *TAG = "lamp";

static bool s_ready;
static bool s_on;

esp_err_t lamp_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
#if BOARD_LAMP_GPIO < 0
    ESP_LOGI(TAG, "no illumination on this board");
    s_ready = true;
    return ESP_OK;
#else
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << BOARD_LAMP_GPIO,
        /* input as well: the pad level can be read back, which tells a dead
         * output apart from a supply that collapses under load */
        .mode = GPIO_MODE_INPUT_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    /* The output latch is written before the pad drives it, so switching the
     * pin to output cannot produce a short flash of light. */
    gpio_set_level(BOARD_LAMP_GPIO, 0);
    const esp_err_t err = gpio_config(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "gpio_config(%d): %s", BOARD_LAMP_GPIO, esp_err_to_name(err));
        return err;
    }

    s_ready = true;
    ESP_LOGI(TAG, "illumination on GPIO%d, off", BOARD_LAMP_GPIO);
    return ESP_OK;
#endif
}

void lamp_on(void)
{
    if (lamp_init() != ESP_OK) {
        return;
    }
#if BOARD_LAMP_GPIO >= 0
    netcfg_t cfg;
    netcfg_load(&cfg);
    if (!cfg.lamp) {
        return;
    }
    gpio_set_level(BOARD_LAMP_GPIO, 1);
    if (!s_on) {
        s_on = true;
        ESP_LOGI(TAG, "illumination on (pad level %d)", gpio_get_level(BOARD_LAMP_GPIO));
    }
#endif
}

void lamp_off(void)
{
    if (lamp_init() != ESP_OK) {
        return;
    }
#if BOARD_LAMP_GPIO >= 0
    gpio_set_level(BOARD_LAMP_GPIO, 0);
    if (s_on) {
        s_on = false;
        ESP_LOGI(TAG, "illumination off");
    }
#endif
}

bool lamp_is_on(void)
{
    return s_on;
}

int lamp_read_level(void)
{
#if BOARD_LAMP_GPIO >= 0
    return gpio_get_level(BOARD_LAMP_GPIO);
#else
    return -1;
#endif
}

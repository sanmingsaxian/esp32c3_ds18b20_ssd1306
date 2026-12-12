#include "ds18b20.h"
#include <string.h>
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ds18b20";

static int s_data_gpio  = -1;
static int s_power_gpio = -1;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

/* 开漏总线：写 0 拉低，写 1 释放（由上拉电阻拉高） */
static inline void bus_low(void)     { gpio_set_level(s_data_gpio, 0); }
static inline void bus_release(void) { gpio_set_level(s_data_gpio, 1); }

static bool ow_reset(void)
{
    bool present;
    portENTER_CRITICAL(&s_mux);
    bus_low();
    esp_rom_delay_us(480);
    bus_release();
    esp_rom_delay_us(70);
    present = (gpio_get_level(s_data_gpio) == 0); /* 低电平 = 器件在线 */
    esp_rom_delay_us(410);
    portEXIT_CRITICAL(&s_mux);
    return present;
}

static void ow_write_bit(int bit)
{
    portENTER_CRITICAL(&s_mux);
    bus_low();
    if (bit) {
        esp_rom_delay_us(6);
        bus_release();
        esp_rom_delay_us(64);
    } else {
        esp_rom_delay_us(60);
        bus_release();
        esp_rom_delay_us(10);
    }
    portEXIT_CRITICAL(&s_mux);
}

static int ow_read_bit(void)
{
    int bit;
    portENTER_CRITICAL(&s_mux);
    bus_low();
    esp_rom_delay_us(3);
    bus_release();
    esp_rom_delay_us(10);
    bit = gpio_get_level(s_data_gpio);
    esp_rom_delay_us(50);
    portEXIT_CRITICAL(&s_mux);
    return bit;
}

static void ow_write_byte(uint8_t b)
{
    for (int i = 0; i < 8; i++) {
        ow_write_bit(b & 1);
        b >>= 1;
    }
}

static uint8_t ow_read_byte(void)
{
    uint8_t b = 0;
    for (int i = 0; i < 8; i++) {
        b >>= 1;
        if (ow_read_bit()) b |= 0x80;
    }
    return b;
}

static uint8_t crc8(const uint8_t *data, int len)
{
    uint8_t crc = 0;
    while (len--) {
        uint8_t in = *data++;
        for (int i = 0; i < 8; i++) {
            uint8_t mix = (crc ^ in) & 0x01;
            crc >>= 1;
            if (mix) crc ^= 0x8C;
            in >>= 1;
        }
    }
    return crc;
}

esp_err_t ds18b20_init(int power_gpio, int data_gpio)
{
    s_power_gpio = power_gpio;
    s_data_gpio  = data_gpio;

    /* 用 GPIO 给传感器 VCC 供电：输出高电平 */
    gpio_config_t pwr = {
        .pin_bit_mask = 1ULL << power_gpio,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&pwr));
    gpio_set_level(power_gpio, 1);

    /* 数据线：开漏输入输出，开内部上拉（仍建议外部 4.7k 上拉到 3.3V） */
    gpio_config_t dat = {
        .pin_bit_mask = 1ULL << data_gpio,
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&dat));
    bus_release();

    vTaskDelay(pdMS_TO_TICKS(20)); /* 上电稳定 */
    ESP_LOGI(TAG, "init: power=GPIO%d data=GPIO%d", power_gpio, data_gpio);
    return ESP_OK;
}

esp_err_t ds18b20_read_celsius(float *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;

    if (!ow_reset()) return ESP_ERR_NOT_FOUND;
    ow_write_byte(0xCC); /* Skip ROM */
    ow_write_byte(0x44); /* Convert T */

    vTaskDelay(pdMS_TO_TICKS(760)); /* 12 位转换最长 750ms */

    if (!ow_reset()) return ESP_ERR_NOT_FOUND;
    ow_write_byte(0xCC);
    ow_write_byte(0xBE); /* Read Scratchpad */

    uint8_t sp[9];
    for (int i = 0; i < 9; i++) sp[i] = ow_read_byte();

    if (crc8(sp, 8) != sp[8]) {
        ESP_LOGW(TAG, "CRC error");
        return ESP_ERR_INVALID_CRC;
    }

    int16_t raw = (int16_t)((sp[1] << 8) | sp[0]);
    if (raw == 0x0550) { /* 85.0 度 = 上电复位默认值，说明转换未完成 */
        return ESP_ERR_INVALID_STATE;
    }
    *out = raw / 16.0f;
    return ESP_OK;
}

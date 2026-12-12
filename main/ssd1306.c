#include "ssd1306.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ssd1306";
#define ADDR 0x3C
#define W 128
#define H 64

static i2c_port_t s_port;
static uint8_t s_fb[W * H / 8]; /* 页式显存 */

/* 5x7 字模，仅包含需要的字符 */
typedef struct { char ch; uint8_t col[5]; } glyph_t;
static const glyph_t s_font[] = {
    {' ', {0x00,0x00,0x00,0x00,0x00}},
    {'-', {0x08,0x08,0x08,0x08,0x08}},
    {'.', {0x60,0x60,0x00,0x00,0x00}},
    {'0', {0x3E,0x51,0x49,0x45,0x3E}},
    {'1', {0x00,0x42,0x7F,0x40,0x00}},
    {'2', {0x42,0x61,0x51,0x49,0x46}},
    {'3', {0x21,0x41,0x45,0x4B,0x31}},
    {'4', {0x18,0x14,0x12,0x7F,0x10}},
    {'5', {0x27,0x45,0x45,0x45,0x39}},
    {'6', {0x3C,0x4A,0x49,0x49,0x30}},
    {'7', {0x01,0x71,0x09,0x05,0x03}},
    {'8', {0x36,0x49,0x49,0x49,0x36}},
    {'9', {0x06,0x49,0x49,0x49,0x36}},
    {'C', {0x3E,0x41,0x41,0x41,0x22}},
    {'E', {0x7F,0x49,0x49,0x49,0x41}},
    {'R', {0x7F,0x09,0x19,0x29,0x46}},
    {'T', {0x01,0x01,0x7F,0x01,0x01}},
    {'M', {0x7F,0x02,0x0C,0x02,0x7F}},
    {'P', {0x7F,0x09,0x09,0x09,0x06}},
};

static const uint8_t *find_glyph(char c)
{
    for (size_t i = 0; i < sizeof(s_font)/sizeof(s_font[0]); i++)
        if (s_font[i].ch == c) return s_font[i].col;
    return s_font[0].col;
}

static esp_err_t cmd(uint8_t c)
{
    uint8_t buf[2] = {0x00, c};
    return i2c_master_write_to_device(s_port, ADDR, buf, 2, pdMS_TO_TICKS(100));
}

static void flush(void)
{
    cmd(0x21); cmd(0); cmd(W - 1);   /* 列地址 */
    cmd(0x22); cmd(0); cmd(H/8 - 1); /* 页地址 */
    uint8_t buf[1 + sizeof(s_fb)];
    buf[0] = 0x40;
    memcpy(buf + 1, s_fb, sizeof(s_fb));
    esp_err_t err = i2c_master_write_to_device(s_port, ADDR, buf, sizeof(buf), pdMS_TO_TICKS(200));
    if (err != ESP_OK) ESP_LOGE(TAG, "flush failed: %s", esp_err_to_name(err));
}

static void draw_char(int x, int y, char c, int scale)
{
    const uint8_t *g = find_glyph(c);
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (1 << row)) {
                for (int sx = 0; sx < scale; sx++)
                    for (int sy = 0; sy < scale; sy++) {
                        int px = x + col*scale + sx, py = y + row*scale + sy;
                        if (px < 0 || px >= W || py < 0 || py >= H) continue;
                        s_fb[px + (py/8)*W] |= (1 << (py%8));
                    }
            }
        }
    }
}

static void draw_str(int x, int y, const char *s, int scale)
{
    while (*s) { draw_char(x, y, *s++, scale); x += 6*scale; }
}

esp_err_t ssd1306_init(i2c_port_t port, int sda_gpio, int scl_gpio)
{
    s_port = port;
    i2c_config_t cfg = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = sda_gpio,
        .scl_io_num = scl_gpio,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 400000,
    };
    ESP_ERROR_CHECK(i2c_param_config(port, &cfg));
    ESP_ERROR_CHECK(i2c_driver_install(port, I2C_MODE_MASTER, 0, 0, 0));

    const uint8_t init[] = {
        0xAE,       /* display off */
        0xD5, 0x80,
        0xA8, 0x3F, /* 1/64 duty */
        0xD3, 0x00,
        0x40,
        0x8D, 0x14, /* charge pump */
        0x20, 0x00, /* horizontal addr mode */
        0xA1, 0xC8, /* 翻转方向，按常见模块接线 */
        0xDA, 0x12,
        0x81, 0xCF,
        0xD9, 0xF1,
        0xDB, 0x40,
        0xA4, 0xA6,
    };
    for (size_t i = 0; i < sizeof(init); i++) cmd(init[i]);

    memset(s_fb, 0, sizeof(s_fb));
    flush();
    ESP_LOGI(TAG, "init ok, SDA=GPIO%d SCL=GPIO%d (display off)", sda_gpio, scl_gpio);
    return ESP_OK;
}

void ssd1306_display_on(bool on)
{
    cmd(on ? 0xAF : 0xAE);
}

void ssd1306_clear(void)
{
    memset(s_fb, 0, sizeof(s_fb));
    flush();
}

void ssd1306_show_temp(float temp_c)
{
    char line[16];
    snprintf(line, sizeof(line), "%.1fC", temp_c);
    int len = (int)strlen(line);
    int scale = 2;
    int x = (W - len*6*scale) / 2;
    if (x < 0) { scale = 1; x = (W - len*6) / 2; }
    memset(s_fb, 0, sizeof(s_fb));
    draw_str((W - 4*6)/2, 4, "TEMP", 1);
    draw_str(x, 26, line, scale);
    flush();
}

void ssd1306_show_err(void)
{
    memset(s_fb, 0, sizeof(s_fb));
    draw_str((W - 3*12)/2, 26, "ERR", 2);
    flush();
}

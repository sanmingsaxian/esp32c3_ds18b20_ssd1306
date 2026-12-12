#pragma once
#include "esp_err.h"
#include "driver/i2c.h"

/** 初始化 I2C 与 SSD1306（128x64，地址 0x3C），初始状态为熄屏 */
esp_err_t ssd1306_init(i2c_port_t port, int sda_gpio, int scl_gpio);

/** 开/关显示（0xAF / 0xAE），关显示即"熄屏"，显存内容保留 */
void ssd1306_display_on(bool on);

/** 清显存并刷屏 */
void ssd1306_clear(void);

/** 在屏幕上显示温度，如 "-13.5C"，自动居中、2 倍字号 */
void ssd1306_show_temp(float temp_c);

/** 显示错误提示 "ERR" */
void ssd1306_show_err(void);

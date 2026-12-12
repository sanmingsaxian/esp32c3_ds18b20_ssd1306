#pragma once
#include "esp_err.h"

/**
 * 初始化 DS18B20。
 * @param power_gpio 给传感器 VCC 供电的 GPIO（输出高电平）
 * @param data_gpio  1-Wire 数据 GPIO（开漏，需外部 4.7k 上拉到 3.3V）
 */
esp_err_t ds18b20_init(int power_gpio, int data_gpio);

/** 触发一次转换并读取温度（摄氏度），阻塞约 800ms */
esp_err_t ds18b20_read_celsius(float *out);

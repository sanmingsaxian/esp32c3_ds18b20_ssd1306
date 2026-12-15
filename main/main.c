/*
 * ESP32C3_DS18B20 
 *by ChenhaoZhang
 *2262881823@qq.com
 *2026.12.10
 *
 * 接线：
 *   DS18B20 VCC  -> SPIHD (GPIO12)，由 GPIO 供电，初始化后拉高
 *   DS18B20 DATA -> SPIWP (GPIO13)，建议外部 4.7k 上拉到 3.3V
 *   SSD1306 SDA  -> GPIO3
 *   SSD1306 SCL  -> GPIO4
 *   BOOT 按键    -> GPIO9（板载）
 *
 * 功能：
 *   1. 按一次 BOOT：读温度并点亮屏幕显示，5 秒后自动熄屏，平时熄屏
 *   2. 每 10 分钟采样一次温度并打日志记录
 *   3. 连续 3 次采样温度 > -13.0℃：向配置的 URL POST 报警 JSON
 */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_http_client.h"
#include "nvs_flash.h"
#include "driver/gpio.h"
#include "cJSON.h"

#include "ds18b20.h"
#include "ssd1306.h"

static const char *TAG = "temp_monitor";

/* ---- 引脚定义 ---- */
#define PIN_DS_POWER   12   //you can delete this
#define PIN_DS_DATA    13
#define PIN_OLED_SDA   3
#define PIN_OLED_SCL   4
#define PIN_BOOT_BTN   9

/* ---- 业务参数 ---- */
#define SAMPLE_PERIOD_US   (10LL * 60 * 1000000)  /* 10 分钟 */
#define SCREEN_ON_US       (5LL * 1000000)        /* 亮屏 5 秒 */
#define ALARM_STREAK       3                      /* 连续超标次数 */
#define TEMP_THRESHOLD     (CONFIG_APP_TEMP_THRESHOLD_X10 / 10.0f)

/* ---- 事件 ---- */
typedef enum {
    EVT_BUTTON,      /* BOOT 按下 */
    EVT_SAMPLE,      /* 10 分钟周期采样 */
    EVT_SCREEN_OFF,  /* 5 秒到，熄屏 */
} app_evt_t;

static QueueHandle_t s_evt_queue;
static esp_timer_handle_t s_screen_timer;
static EventGroupHandle_t s_wifi_eg;
#define WIFI_CONNECTED_BIT BIT0

/* ================= WiFi ================= */
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_wifi_eg, WIFI_CONNECTED_BIT);
        ESP_LOGW(TAG, "WiFi disconnected, retrying...");
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_wifi_eg, WIFI_CONNECTED_BIT);
        ESP_LOGI(TAG, "WiFi connected");
    }
}

static void wifi_init_sta(void)
{
    if (strlen(CONFIG_APP_WIFI_SSID) == 0) {
        ESP_LOGW(TAG, "WiFi SSID 未配置（menuconfig），报警功能不可用");
        return;
    }
    s_wifi_eg = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                    &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                    &wifi_event_handler, NULL, NULL));

    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, CONFIG_APP_WIFI_SSID, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, CONFIG_APP_WIFI_PASSWORD, sizeof(wc.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
}

/* ================= 报警 ================= */
static void send_alarm(float temp, int streak)
{
    if (!s_wifi_eg ||
        !(xEventGroupGetBits(s_wifi_eg) & WIFI_CONNECTED_BIT)) {
        ESP_LOGE(TAG, "WiFi 未连接，报警发送失败 (temp=%.2f)", temp);
        return;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "device", "esp32c3-temp");
    cJSON_AddStringToObject(root, "event", "high_temp_alarm");
    cJSON_AddNumberToObject(root, "temp", temp);
    cJSON_AddNumberToObject(root, "threshold", TEMP_THRESHOLD);
    cJSON_AddNumberToObject(root, "consecutive", streak);
    cJSON_AddNumberToObject(root, "uptime_s", (double)(esp_timer_get_time() / 1000000));
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    esp_http_client_config_t hc = {
        .url = CONFIG_APP_ALARM_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 5000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&hc);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, body, strlen(body));
    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "alarm sent, HTTP %d, body=%s",
                 esp_http_client_get_status_code(client), body);
    } else {
        ESP_LOGE(TAG, "alarm send failed: %s", esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
    free(body);
}

/* ================= 采样与显示 ================= */
static int s_high_streak = 0;

static void do_sample(bool from_button)
{
    float t;
    esp_err_t err = ds18b20_read_celsius(&t);

    if (from_button) {
        if (err == ESP_OK) {
            ssd1306_show_temp(t);
            ESP_LOGI(TAG, "button read: %.2f C", t);
        } else {
            ssd1306_show_err();
            ESP_LOGE(TAG, "button read failed: %s", esp_err_to_name(err));
        }
        ssd1306_display_on(true);
        /* 重复按键时重置 5 秒计时 */
        esp_timer_stop(s_screen_timer);
        esp_timer_start_once(s_screen_timer, SCREEN_ON_US);
        return;
    }

    /* 周期采样：记录 + 报警判断 */
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sample failed: %s", esp_err_to_name(err));
        s_high_streak = 0; /* 读取失败不算连续超标 */
        return;
    }
    ESP_LOGI(TAG, "RECORD temp=%.2f C threshold=%.1f streak=%d",
             t, TEMP_THRESHOLD, s_high_streak);

    if (t > TEMP_THRESHOLD) {
        s_high_streak++;
        if (s_high_streak >= ALARM_STREAK) {
            send_alarm(t, s_high_streak);
            s_high_streak = 0; /* 报警后重新计数，避免每 10 分钟重复轰炸 */
        }
    } else {
        s_high_streak = 0;
    }
}

static void worker_task(void *arg)
{
    app_evt_t evt;
    for (;;) {
        if (xQueueReceive(s_evt_queue, &evt, portMAX_DELAY) != pdTRUE) continue;
        switch (evt) {
        case EVT_BUTTON:     do_sample(true);  break;
        case EVT_SAMPLE:     do_sample(false); break;
        case EVT_SCREEN_OFF: ssd1306_display_on(false); break;
        }
    }
}

/* ================= 定时器 / 按键 ================= */
static void sample_timer_cb(void *arg)
{
    app_evt_t e = EVT_SAMPLE;
    xQueueSend(s_evt_queue, &e, 0);
}

static void screen_timer_cb(void *arg)
{
    app_evt_t e = EVT_SCREEN_OFF;
    xQueueSend(s_evt_queue, &e, 0);
}

static void IRAM_ATTR boot_isr(void *arg)
{
    static int64_t last_us = 0;
    int64_t now = esp_timer_get_time();
    if (now - last_us < 300000) return; /* 300ms 消抖 */
    last_us = now;
    app_evt_t e = EVT_BUTTON;
    xQueueSendFromISR(s_evt_queue, &e, NULL);
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    s_evt_queue = xQueueCreate(8, sizeof(app_evt_t));

    ds18b20_init(PIN_DS_POWER, PIN_DS_DATA);
    ssd1306_init(I2C_NUM_0, PIN_OLED_SDA, PIN_OLED_SCL); /* 初始熄屏 */

    /* BOOT 键：GPIO9，内部上拉，下降沿触发 */
    gpio_config_t btn = {
        .pin_bit_mask = 1ULL << PIN_BOOT_BTN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&btn));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_BOOT_BTN, boot_isr, NULL));

    /* 5 秒熄屏定时器（单次） */
    const esp_timer_create_args_t st = {
        .callback = screen_timer_cb, .name = "screen_off",
    };
    ESP_ERROR_CHECK(esp_timer_create(&st, &s_screen_timer));

    /* 10 分钟采样定时器（周期） */
    esp_timer_handle_t sample_timer;
    const esp_timer_create_args_t pt = {
        .callback = sample_timer_cb, .name = "sample",
    };
    ESP_ERROR_CHECK(esp_timer_create(&pt, &sample_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(sample_timer, SAMPLE_PERIOD_US));

    xTaskCreate(worker_task, "worker", 6144, NULL, 5, NULL);

    wifi_init_sta();

    ESP_LOGI(TAG, "started. BOOT=show temp, sample every 10min, alarm after %d consecutive > %.1f C",
             ALARM_STREAK, TEMP_THRESHOLD);
}

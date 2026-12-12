idf_component_register(
    SRCS "main.c" "ds18b20.c" "ssd1306.c"
    INCLUDE_DIRS "."
    REQUIRES driver esp_wifi esp_event esp_netif esp_http_client json nvs_flash esp_timer lwip
)

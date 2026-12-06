idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES esp32-camera esp_psram mbedtls esp_driver_uart esp_driver_gpio esp_wifi esp_event esp_netif esp_http_server nvs_flash)

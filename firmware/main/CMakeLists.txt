idf_component_register(SRCS "main.c" "wireless.c" "modules.c" "camera_link.c" "audio_meter.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_uart esp_driver_i2s
                                     esp_lcd esp_wifi esp_event esp_netif esp_timer
                                     nvs_flash bt mbedtls)

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "sdkconfig.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "camera_link.h"

static const char *TAG = "CAMERA_LINK";
static camera_link_state_t state = CAMERA_LINK_DISABLED;
static int64_t next_ping_us;
static int64_t last_reply_us;
static char line[32];
static size_t used;
static bool overflow;

camera_link_state_t camera_link_state(void)
{
    return state;
}

void camera_link_init(void)
{
#if defined(CONFIG_ESP_CONSOLE_UART) && CONFIG_ESP_CONSOLE_UART
    /* GPIO43/44 are UART0 console pads. Refuse to take them over while
       the standard console uses a UART. Switch the S3 console to USB. */
    ESP_LOGW(TAG, "Select USB Serial/JTAG console in menuconfig to enable camera UART");
    return;
#else
    const uart_config_t cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_param_config(UART_NUM_1, &cfg);
    if (err == ESP_OK) err = uart_set_pin(UART_NUM_1, 43, 44,
                                          UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err == ESP_OK) err = gpio_pullup_en(GPIO_NUM_44);
    if (err == ESP_OK) err = uart_driver_install(UART_NUM_1, 512, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        state = CAMERA_LINK_UART_ERROR;
        ESP_LOGE(TAG, "UART setup failed: %s", esp_err_to_name(err));
        return;
    }
    state = CAMERA_LINK_WAITING;
    ESP_LOGI(TAG, "UART1 TX=43 RX=44, 115200 8N1");
#endif
}

static void set_state(camera_link_state_t next)
{
    if (state == next) return;
    state = next;
    ESP_LOGI(TAG, "%s", next == CAMERA_LINK_READY ? "CAMERA READY" :
                        next == CAMERA_LINK_SENSOR_ERROR ? "CAMERA SENSOR ERROR" :
                        "WAITING FOR CAMERA");
}

void camera_link_tick(void)
{
    if (state == CAMERA_LINK_DISABLED || state == CAMERA_LINK_UART_ERROR) return;
    int64_t now = esp_timer_get_time();
    uint8_t bytes[64];
    int n = uart_read_bytes(UART_NUM_1, bytes, sizeof(bytes), 0);
    for (int i = 0; i < n; ++i) {
        if (bytes[i] == '\r') continue;
        if (bytes[i] == '\n') {
            if (!overflow && used == sizeof("CAMERA_READY") - 1 &&
                memcmp(line, "CAMERA_READY", used) == 0) {
                last_reply_us = now;
                set_state(CAMERA_LINK_READY);
            } else if (!overflow && used == sizeof("CAMERA_ERROR") - 1 &&
                       memcmp(line, "CAMERA_ERROR", used) == 0) {
                last_reply_us = now;
                set_state(CAMERA_LINK_SENSOR_ERROR);
            }
            used = 0;
            overflow = false;
        } else if (used < sizeof(line)) {
            line[used++] = (char)bytes[i];
        } else {
            overflow = true;
        }
    }
    if (last_reply_us && now - last_reply_us >= 3000000) {
        last_reply_us = 0;
        set_state(CAMERA_LINK_WAITING);
    }
    if (now >= next_ping_us) {
        static const char ping[] = "MODULINK_HELLO\n";
        uart_write_bytes(UART_NUM_1, ping, sizeof(ping) - 1);
        next_ping_us = now + 1000000;
    }
}

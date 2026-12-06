#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "driver/uart.h"
#include "driver/gpio.h"
#include "mbedtls/base64.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "esp_camera.h"
#include "sensor.h"
#include "img_converters.h"
#include "esp_log.h"
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM
#include "esp_psram.h"
#endif
#include "camera_board_pins.h"

static const char *TAG = "MODULINK_CAMERA";

static bool camera_has_psram(void)
{
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM
    return esp_psram_is_initialized();
#else
    /* Keep the default build linkable when PSRAM support is not configured. */
    return false;
#endif
}

static esp_err_t camera_start(void)
{
    const bool has_psram = camera_has_psram();

    camera_config_t config = {
        .ledc_channel = LEDC_CHANNEL_0,
        .ledc_timer = LEDC_TIMER_0,
        .pin_d0 = CAM_PIN_D0,
        .pin_d1 = CAM_PIN_D1,
        .pin_d2 = CAM_PIN_D2,
        .pin_d3 = CAM_PIN_D3,
        .pin_d4 = CAM_PIN_D4,
        .pin_d5 = CAM_PIN_D5,
        .pin_d6 = CAM_PIN_D6,
        .pin_d7 = CAM_PIN_D7,
        .pin_xclk = CAM_PIN_XCLK,
        .pin_pclk = CAM_PIN_PCLK,
        .pin_vsync = CAM_PIN_VSYNC,
        .pin_href = CAM_PIN_HREF,
        .pin_sccb_sda = CAM_PIN_SIOD,
        .pin_sccb_scl = CAM_PIN_SIOC,
        .pin_pwdn = CAM_PIN_PWDN,
        .pin_reset = CAM_PIN_RESET,
        .xclk_freq_hz = 10000000, /* Verified on the GC2145 prototype. */
        .pixel_format = PIXFORMAT_RGB565,
        .frame_size = has_psram ? FRAMESIZE_QVGA : FRAMESIZE_QQVGA,
        .fb_location = has_psram ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM,
        .grab_mode = CAMERA_GRAB_WHEN_EMPTY,
        .fb_count = 1,
    };

    ESP_LOGI(TAG, "PSRAM: %s", has_psram ? "available" : "not configured/available");
    ESP_LOGI(TAG, "Starting sensor in RGB565; native JPEG mode is intentionally disabled");

    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Camera init failed: %s (0x%x)", esp_err_to_name(err), (unsigned)err);
        return err;
    }

    sensor_t *sensor = esp_camera_sensor_get();
    if (sensor == NULL) {
        ESP_LOGE(TAG, "Camera driver initialised but sensor handle is unavailable");
        esp_camera_deinit();
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Detected sensor PID=0x%04x", (unsigned)sensor->id.PID);
    if (sensor->id.PID != 0x2145) {
        ESP_LOGW(TAG, "Sensor PID is not GC2145 (0x2145); confirm RHYX module silicon/driver match");
    }
    return ESP_OK;
}

static void send_jpeg_to_pc(const uint8_t *jpeg, size_t len)
{
    /* 192 input bytes produce at most 256 Base64 characters.
       Each non-final chunk is divisible by three. */
    unsigned char encoded[257];
    printf("\nJPEG_BEGIN:%u\n", (unsigned)len);
    for (size_t offset = 0; offset < len;) {
        size_t n = len - offset;
        if (n > 192) n = 192;
        size_t out = 0;
        if (mbedtls_base64_encode(encoded, sizeof(encoded), &out,
                                  jpeg + offset, n) != 0) {
            printf("JPEG_ABORT\n");
            fflush(stdout);
            return;
        }
        fwrite(encoded, 1, out, stdout);
        putchar('\n');
        offset += n;
    }
    printf("JPEG_END\n");
    fflush(stdout);
}

static void capture_test(void)
{
    for (unsigned attempt = 1; attempt <= 3; ++attempt) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (fb == NULL) {
            ESP_LOGE(TAG, "Capture %u failed: no framebuffer", attempt);
            vTaskDelay(pdMS_TO_TICKS(1500));
            continue;
        }

        ESP_LOGI(TAG, "Capture %u: %ux%u, %u bytes, format=%d",
                 attempt, (unsigned)fb->width, (unsigned)fb->height,
                 (unsigned)fb->len, (int)fb->format);

        uint8_t *jpeg = NULL;
        size_t jpeg_len = 0;
        bool converted = frame2jpg(fb, 80, &jpeg, &jpeg_len);
        if (converted && jpeg != NULL && jpeg_len > 0) {
            ESP_LOGI(TAG, "Software JPEG conversion succeeded: %u bytes",
                     (unsigned)jpeg_len);
            send_jpeg_to_pc(jpeg, jpeg_len);
            free(jpeg);
        } else {
            ESP_LOGE(TAG, "RGB565-to-JPEG software conversion failed");
            free(jpeg);
        }

        esp_camera_fb_return(fb);
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
}

/* Dedicated companion UART; UART0 remains the USB programmer/diagnostic console.
   GPIO13/14 are SD-card signals on this board: do not use an SD card. */
static void companion_link(bool sensor_ready)
{
    const uart_config_t cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_param_config(UART_NUM_1, &cfg);
    if (err == ESP_OK) err = uart_set_pin(UART_NUM_1, 13, 14,
                                          UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err == ESP_OK) err = gpio_pullup_en(GPIO_NUM_14);
    if (err == ESP_OK) err = uart_driver_install(UART_NUM_1, 512, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Companion UART setup failed: %s", esp_err_to_name(err));
        return;
    }

    ESP_LOGI(TAG, "Companion UART listening: TX=13 RX=14, 115200 8N1");
    const char *reply = sensor_ready ? "CAMERA_READY\n" : "CAMERA_ERROR\n";
    char line[32];
    size_t used = 0;
    bool overflow = false;
    uint8_t bytes[32];
    bool reported = false;
    for (;;) {
        int n = uart_read_bytes(UART_NUM_1, bytes, sizeof(bytes), pdMS_TO_TICKS(100));
        for (int i = 0; i < n; ++i) {
            if (bytes[i] == '\r') continue;
            if (bytes[i] == '\n') {
                if (!overflow && used == sizeof("MODULINK_HELLO") - 1 &&
                    memcmp(line, "MODULINK_HELLO", used) == 0) {
                    uart_write_bytes(UART_NUM_1, reply, strlen(reply));
                    if (!reported) {
                        ESP_LOGI(TAG, "MODULINK handshake: %s", sensor_ready ? "READY" : "SENSOR ERROR");
                        reported = true;
                    }
                }
                used = 0;
                overflow = false;
            } else if (used < sizeof(line)) {
                line[used++] = (char)bytes[i];
            } else {
                overflow = true;
            }
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "MODULINK RHYX M21-45 camera companion starting");

    if (camera_start() != ESP_OK) {
        ESP_LOGE(TAG, "Camera not ready; check board target, pin map, ribbon seating and sensor ID");
        companion_link(false);
        return;
    }

    ESP_LOGI(TAG, "Waiting five seconds for PC receiver");
    vTaskDelay(pdMS_TO_TICKS(5000));
    capture_test();
    ESP_LOGI(TAG, "Standalone still-capture test finished; starting UART handshake");
    companion_link(true);
}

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
#include "../../common/camera_protocol.h"
#include "esp_timer.h"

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

/* UART0 stays available for diagnostics. UART1 carries commands and JPEG chunks.
 * Each chunk is requested separately, keeping the receiver's UART buffer bounded. */
static uint8_t *jpeg;
static size_t jpeg_len;
static unsigned capture_id;
static int64_t expires_us;

static void release_photo(void)
{
    free(jpeg);
    jpeg = NULL;
    jpeg_len = 0;
    capture_id = 0;
}

static void send_line(const char *line)
{
    uart_write_bytes(UART_NUM_1, line, strlen(line));
}

static void capture_error(unsigned id)
{
    char msg[48];
    snprintf(msg, sizeof(msg), "JPEG_ERROR %u\n", id);
    send_line(msg);
}

static void take_photo(unsigned id, bool sensor_ready)
{
    release_photo();
    if (!sensor_ready) { capture_error(id); return; }
    /* With one framebuffer, drop the queued/stale image before requesting a fresh one. */
    camera_fb_t *old = esp_camera_fb_get();
    if (old) esp_camera_fb_return(old);
    vTaskDelay(pdMS_TO_TICKS(250));
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) { capture_error(id); return; }
    bool ok = frame2jpg(fb, 80, &jpeg, &jpeg_len);
    esp_camera_fb_return(fb);
    if (!ok || !jpeg || jpeg_len < 4 || jpeg_len > ML_CAM_MAX_JPEG) {
        release_photo();
        capture_error(id);
        ESP_LOGE(TAG, "JPEG conversion failed or exceeded limit");
        return;
    }
    capture_id = id;
    expires_us = esp_timer_get_time() + 15000000;
    char msg[80];
    snprintf(msg, sizeof(msg), "JPEG_INFO %u %u %08x\n", id,
             (unsigned)jpeg_len, (unsigned)ml_cam_crc32(jpeg, jpeg_len));
    send_line(msg);
    ESP_LOGI(TAG, "Captured JPEG %u: %u bytes", id, (unsigned)jpeg_len);
}

static void send_chunk(unsigned id, unsigned offset)
{
    if (!jpeg || id != capture_id || offset >= jpeg_len ||
        offset % ML_CAM_CHUNK != 0) {
        capture_error(id);
        return;
    }
    size_t count = jpeg_len - offset;
    if (count > ML_CAM_CHUNK) count = ML_CAM_CHUNK;
    /* Base64 keeps the line protocol self-resynchronizing after resets. */
    static unsigned char encoded[ML_CAM_B64_MAX + 1];
    size_t out = 0;
    if (mbedtls_base64_encode(encoded, sizeof(encoded), &out, jpeg + offset, count)) {
        capture_error(id);
        return;
    }
    char header[64];
    snprintf(header, sizeof(header), "JPEG_DATA %u %u ", id, offset);
    send_line(header);
    uart_write_bytes(UART_NUM_1, encoded, out);
    send_line("\n");
    expires_us = esp_timer_get_time() + 15000000;
}

static void companion_link(bool sensor_ready)
{
    const uart_config_t cfg = {
        .baud_rate = 115200, .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_param_config(UART_NUM_1, &cfg);
    if (err == ESP_OK) err = uart_set_pin(UART_NUM_1, 13, 14,
                                          UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err == ESP_OK) err = gpio_pullup_en(GPIO_NUM_14);
    if (err == ESP_OK) err = uart_driver_install(UART_NUM_1, 1024, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Companion UART setup failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "Companion UART listening: TX=13 RX=14, 115200 8N1");
    char line[80];
    size_t used = 0;
    bool overflow = false, reported = false;
    uint8_t bytes[64];
    for (;;) {
        if (jpeg && esp_timer_get_time() >= expires_us) release_photo();
        int n = uart_read_bytes(UART_NUM_1, bytes, sizeof(bytes), pdMS_TO_TICKS(100));
        for (int i = 0; i < n; ++i) {
            if (bytes[i] == '\r') continue;
            if (bytes[i] == '\n') {
                line[used] = 0;
                unsigned id, offset;
                int end = 0;
                if (!overflow) {
                    if (!strcmp(line, "MODULINK_HELLO")) {
                        send_line(sensor_ready ? "CAMERA_READY\n" : "CAMERA_ERROR\n");
                        if (!reported) {
                            ESP_LOGI(TAG, "MODULINK handshake: %s", sensor_ready ? "READY" : "SENSOR ERROR");
                            reported = true;
                        }
                    } else if (sscanf(line, "CAMERA_CAPTURE %u%n", &id, &end) == 1 &&
                               end > 0 && !line[end] && id) {
                        take_photo(id, sensor_ready);
                    } else if (sscanf(line, "CAMERA_GET %u %u%n", &id, &offset, &end) == 2 &&
                               end > 0 && !line[end]) {
                        send_chunk(id, offset);
                    } else if (sscanf(line, "CAMERA_DONE %u%n", &id, &end) == 1 &&
                               end > 0 && !line[end] && id == capture_id) {
                        release_photo();
                    }
                }
                used = 0;
                overflow = false;
            } else if (used < sizeof(line) - 1) {
                line[used++] = (char)bytes[i];
            } else {
                overflow = true;
            }
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "MODULINK v0.6 UART camera companion starting");
    bool ready = camera_start() == ESP_OK;
    if (ready) {
        /* Let auto-exposure settle before enabling the shutter. */
        vTaskDelay(pdMS_TO_TICKS(700));
    }
    companion_link(ready);
}

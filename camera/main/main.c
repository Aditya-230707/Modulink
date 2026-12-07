#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "driver/uart.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "nvs_flash.h"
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

/* Wi-Fi camera companion. No GPIO UART connection is required.
 * Credentials are demonstration-only; replace before using publicly. */
#define CAM_AP_SSID "MODULINK-CAMERA"
#define CAM_AP_PASS "ModulinkCam26"

static bool sensor_ready;

static esp_err_t status_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, sensor_ready ?
        "{\"camera\":\"ready\",\"capture\":\"/capture\"}" :
        "{\"camera\":\"error\"}");
}

static esp_err_t capture_get(httpd_req_t *req)
{
    if (!sensor_ready) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "Camera sensor unavailable");
    }
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "Capture failed");
    }
    uint8_t *jpg = NULL;
    size_t jpg_len = 0;
    bool ok = frame2jpg(fb, 75, &jpg, &jpg_len);
    esp_camera_fb_return(fb);
    if (!ok || !jpg || !jpg_len) {
        free(jpg);
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "JPEG conversion failed");
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, (const char *)jpg, jpg_len);
    ESP_LOGI(TAG, "HTTP capture: %u JPEG bytes, result=%s",
             (unsigned)jpg_len, esp_err_to_name(err));
    free(jpg);
    return err;
}

static esp_err_t start_camera_ap(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGE(TAG, "NVS requires maintenance; refusing to erase existing data automatically");
        return err;
    }
    if (err != ESP_OK) return err;
    if ((err = esp_netif_init()) != ESP_OK) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    if (!esp_netif_create_default_wifi_ap()) return ESP_FAIL;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if ((err = esp_wifi_init(&cfg)) != ESP_OK) return err;
    wifi_config_t ap = {
        .ap = {
            .ssid = CAM_AP_SSID,
            .ssid_len = sizeof(CAM_AP_SSID) - 1,
            .password = CAM_AP_PASS,
            .channel = 6,
            .max_connection = 2,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = { .required = true },
        },
    };
    if ((err = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK) return err;
    if ((err = esp_wifi_set_mode(WIFI_MODE_AP)) != ESP_OK) return err;
    if ((err = esp_wifi_set_config(WIFI_IF_AP, &ap)) != ESP_OK) return err;
    ESP_LOGI(TAG, "Starting Wi-Fi RF calibration before camera initialization");
    if ((err = esp_wifi_start()) != ESP_OK) return err;
    /* ESP-IDF uses quarter-dBm units; the limit applies after Wi-Fi starts. */
    err = esp_wifi_set_max_tx_power(40);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Unable to limit Wi-Fi TX power: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "Wi-Fi TX power limited to 10 dBm");
    }
    ESP_LOGI(TAG, "Camera Wi-Fi AP started: SSID=%s, IP=192.168.4.1", CAM_AP_SSID);
    return ESP_OK;
}

static esp_err_t start_http(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.lru_purge_enable = true;
    httpd_handle_t server = NULL;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) return err;
    const httpd_uri_t status_uri = {
        .uri = "/status", .method = HTTP_GET, .handler = status_get,
    };
    const httpd_uri_t capture_uri = {
        .uri = "/capture", .method = HTTP_GET, .handler = capture_get,
    };
    if ((err = httpd_register_uri_handler(server, &status_uri)) != ESP_OK) return err;
    if ((err = httpd_register_uri_handler(server, &capture_uri)) != ESP_OK) return err;
    ESP_LOGI(TAG, "Camera HTTP ready: http://192.168.4.1/status and /capture");
    return ESP_OK;
}

void app_main(void)
{
    ESP_LOGI(TAG, "MODULINK Wi-Fi camera companion starting");
    /* Keep the sensor in power-down while the radio performs calibration.
       The camera driver handles releasing PWDN during its normal probe. */
    if (CAM_PIN_PWDN >= 0) {
        esp_err_t pwdn_err = gpio_set_direction(CAM_PIN_PWDN, GPIO_MODE_OUTPUT);
        if (pwdn_err == ESP_OK) pwdn_err = gpio_set_level(CAM_PIN_PWDN, 1);
        if (pwdn_err != ESP_OK) {
            ESP_LOGE(TAG, "Camera power-down control failed: %s", esp_err_to_name(pwdn_err));
            return;
        }
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_err_t err = start_camera_ap();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Camera AP failed: %s", esp_err_to_name(err));
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(500));
    ESP_LOGI(TAG, "Wi-Fi started; initializing camera sensor");
    sensor_ready = camera_start() == ESP_OK;
    if (!sensor_ready) ESP_LOGE(TAG, "Sensor unavailable; Wi-Fi status will report error");
    err = start_http();
    if (err != ESP_OK) ESP_LOGE(TAG, "HTTP server failed: %s", esp_err_to_name(err));
}

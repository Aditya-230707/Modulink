#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "sdkconfig.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "camera_link.h"
#include "esp_heap_caps.h"
#include "jpeg_decoder.h"
#include "mbedtls/base64.h"
#include "../../common/camera_protocol.h"
#include <stdio.h>
#include <stdlib.h>

static const char *TAG = "CAMERA_LINK";
static camera_link_state_t state = CAMERA_LINK_DISABLED;
static unsigned revision;
static int64_t next_ping_us, last_reply_us, deadline_us, overall_deadline_us;
static char line[ML_CAM_LINE_CAP];
static size_t used;
static bool overflow;
static bool online;
static unsigned request_id, expected, received, expected_crc;
static uint8_t *jpeg;
static uint16_t *photo;
static unsigned photo_w, photo_h, progress;

static void set_state(camera_link_state_t next)
{
    if (state != next) { state = next; revision++; }
}
camera_link_state_t camera_link_state(void) { return state; }
unsigned camera_link_revision(void) { return revision; }
unsigned camera_link_progress(void) { return progress; }
const uint16_t *camera_link_photo(unsigned *width, unsigned *height)
{
    *width = photo_w;
    *height = photo_h;
    return state == CAMERA_LINK_PHOTO_READY ? photo : NULL;
}
static bool busy(void)
{
    return state == CAMERA_LINK_CAPTURING || state == CAMERA_LINK_RECEIVING;
}
bool camera_link_online(void) { return online; }
bool camera_link_can_capture(void) { return online && !busy(); }

void camera_link_init(void)
{
#if defined(CONFIG_ESP_CONSOLE_UART) && CONFIG_ESP_CONSOLE_UART
    ESP_LOGW(TAG, "Select USB Serial/JTAG console in menuconfig to enable camera UART");
    return;
#else
    const uart_config_t cfg = {
        .baud_rate = 115200, .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_param_config(UART_NUM_1, &cfg);
    if (err == ESP_OK) err = uart_set_pin(UART_NUM_1, 43, 44,
                                          UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err == ESP_OK) err = gpio_pullup_en(GPIO_NUM_44);
    if (err == ESP_OK) err = uart_driver_install(UART_NUM_1, 8192, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        set_state(CAMERA_LINK_UART_ERROR);
        ESP_LOGE(TAG, "UART setup failed: %s", esp_err_to_name(err));
        return;
    }
    set_state(CAMERA_LINK_WAITING);
    ESP_LOGI(TAG, "UART1 TX=43 RX=44, 115200 8N1");
#endif
}

static void send_command(const char *cmd, unsigned id, unsigned offset, bool has_offset)
{
    char msg[64];
    if (has_offset) snprintf(msg, sizeof(msg), "%s %u %u\n", cmd, id, offset);
    else snprintf(msg, sizeof(msg), "%s %u\n", cmd, id);
    uart_write_bytes(UART_NUM_1, msg, strlen(msg));
}

bool camera_link_capture(void)
{
    if (!camera_link_can_capture()) return false;
    free(photo); photo = NULL; photo_w = photo_h = 0;
    free(jpeg); jpeg = NULL;
    expected = received = progress = 0;
    /* Start from a monotonic timestamp; avoid accepting stale data after a retry. */
    request_id = (unsigned)esp_timer_get_time();
    if (!request_id) request_id = 1;
    int64_t now = esp_timer_get_time();
    deadline_us = now + 12000000;
    overall_deadline_us = now + 60000000;
    set_state(CAMERA_LINK_CAPTURING);
    send_command("CAMERA_CAPTURE", request_id, 0, false);
    return true;
}

static void finish_transfer(bool success, const char *reason)
{
    send_command("CAMERA_DONE", request_id, 0, false);
    free(jpeg); jpeg = NULL;
    if (!success) {
        free(photo); photo = NULL; photo_w = photo_h = 0;
        ESP_LOGW(TAG, "Capture failed: %s", reason);
    }
    /* Probe again immediately; a missing peer will return to WAITING. */
    last_reply_us = esp_timer_get_time();
    next_ping_us = last_reply_us;
    set_state(success ? CAMERA_LINK_PHOTO_READY : CAMERA_LINK_CAPTURE_ERROR);
}

static void decode_photo(void)
{
    if (received != expected || expected < 4 ||
        jpeg[0] != 0xff || jpeg[1] != 0xd8 ||
        jpeg[expected-2] != 0xff || jpeg[expected-1] != 0xd9 ||
        ml_cam_crc32(jpeg, expected) != expected_crc) {
        finish_transfer(false, "JPEG length, markers or CRC mismatch");
        return;
    }
    esp_jpeg_image_cfg_t cfg = {
        .indata = jpeg, .indata_size = expected,
        .out_format = JPEG_IMAGE_FORMAT_RGB565,
        .out_scale = JPEG_IMAGE_SCALE_0,
        .flags = { .swap_color_bytes = 0 },
    };
    esp_jpeg_image_output_t info = {0};
    if (esp_jpeg_get_image_info(&cfg, &info) != ESP_OK ||
        !info.width || !info.height || info.width > ML_CAM_WIDTH ||
        info.height > ML_CAM_HEIGHT ||
        info.output_len != (size_t)info.width * info.height * 2) {
        finish_transfer(false, "Unsupported JPEG dimensions");
        return;
    }
    photo = heap_caps_malloc(info.output_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!photo) { finish_transfer(false, "Photo PSRAM allocation"); return; }
    cfg.outbuf = (uint8_t *)photo;
    cfg.outbuf_size = info.output_len;
    if (esp_jpeg_decode(&cfg, &info) != ESP_OK) {
        finish_transfer(false, "JPEG decode");
        return;
    }
    photo_w = info.width;
    photo_h = info.height;
    progress = 100;
    ESP_LOGI(TAG, "JPEG verified and decoded: %u bytes, %ux%u",
             expected, photo_w, photo_h);
    finish_transfer(true, "");
}

static void request_chunk(void)
{
    deadline_us = esp_timer_get_time() + 3000000;
    send_command("CAMERA_GET", request_id, received, true);
}

static void process_line(void)
{
    int64_t now = esp_timer_get_time();
    if (!strcmp(line, "CAMERA_READY")) {
        online = true; last_reply_us = now;
        if (!busy() && state != CAMERA_LINK_PHOTO_READY &&
            state != CAMERA_LINK_CAPTURE_ERROR) set_state(CAMERA_LINK_READY);
        return;
    }
    if (!strcmp(line, "CAMERA_ERROR")) {
        online = false; last_reply_us = now;
        if (busy()) finish_transfer(false, "Camera sensor error");
        set_state(CAMERA_LINK_SENSOR_ERROR);
        return;
    }
    if (!busy()) return;
    unsigned id, len, crc, offset;
    int end = 0;
    if (sscanf(line, "JPEG_ERROR %u%n", &id, &end) == 1 &&
        end > 0 && !line[end] && id == request_id) {
        finish_transfer(false, "Camera reported error");
    } else if (state == CAMERA_LINK_CAPTURING &&
               sscanf(line, "JPEG_INFO %u %u %x%n", &id, &len, &crc, &end) == 3 &&
               end > 0 && !line[end] && id == request_id) {
        if (len < 4 || len > ML_CAM_MAX_JPEG) {
            finish_transfer(false, "Invalid JPEG size"); return;
        }
        jpeg = heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!jpeg) { finish_transfer(false, "JPEG PSRAM allocation"); return; }
        expected = len; expected_crc = crc; received = 0;
        set_state(CAMERA_LINK_RECEIVING);
        request_chunk();
    } else if (state == CAMERA_LINK_RECEIVING &&
               sscanf(line, "JPEG_DATA %u %u %n", &id, &offset, &end) == 2 &&
               end > 0 && id == request_id) {
        size_t count = expected - received;
        if (count > ML_CAM_CHUNK) count = ML_CAM_CHUNK;
        size_t decoded = 0;
        size_t encoded = strlen(line + end);
        if (offset != received || encoded != 4 * ((count + 2) / 3) ||
            mbedtls_base64_decode(jpeg + received, count, &decoded,
                                  (const unsigned char *)line + end, encoded) ||
            decoded != count) {
            finish_transfer(false, "Invalid JPEG chunk"); return;
        }
        received += (unsigned)decoded;
        unsigned pct = received * 100 / expected;
        /* Limit progress redraws to roughly ten per photo. */
        if (pct / 10 != progress / 10) { progress = pct; revision++; }
        if (received == expected) decode_photo();
        else request_chunk();
    }
}

void camera_link_tick(void)
{
    if (state == CAMERA_LINK_DISABLED || state == CAMERA_LINK_UART_ERROR) return;
    static uint8_t bytes[1024];
    /* Bounded work each tick; a chunk is ~1.4KB and the ring holds 8KB. */
    for (int pass = 0; pass < 4; ++pass) {
        int n = uart_read_bytes(UART_NUM_1, bytes, sizeof(bytes), 0);
        if (n <= 0) break;
        for (int i = 0; i < n; ++i) {
            if (bytes[i] == '\r') continue;
            if (bytes[i] == '\n') {
                line[used] = 0;
                if (!overflow) process_line();
                used = 0; overflow = false;
            } else if (used < sizeof(line) - 1) {
                line[used++] = (char)bytes[i];
            } else overflow = true;
        }
    }
    int64_t now = esp_timer_get_time();
    if (busy()) {
        if (now >= deadline_us || now >= overall_deadline_us)
            finish_transfer(false, "Capture/transfer timeout");
        return;
    }
    if (last_reply_us && now - last_reply_us >= 3000000) {
        last_reply_us = 0; online = false;
        set_state(CAMERA_LINK_WAITING);
    }
    if (now >= next_ping_us) {
        static const char ping[] = "MODULINK_HELLO\n";
        uart_write_bytes(UART_NUM_1, ping, sizeof(ping) - 1);
        next_ping_us = now + 1000000;
    }
}

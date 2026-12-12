#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "wireless.h"
#include "modules.h"
#include "camera_link.h"
#include "audio_meter.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "reactive_ui.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

/* MODULINK v1.0: reactive face and existing module/radio applications. */
#define LCD_W 240
#define LCD_H 280
#define LCD_MOSI 7
#define LCD_CLK 6
#define LCD_CS 5
#define LCD_DC 4
#define LCD_RST 8
#define LCD_BL 15
#define STRIP_H 20
#define TOUCH_SDA 11
#define TOUCH_SCL 10
#define TOUCH_ADDR 0x15
#define TOUCH_PORT I2C_NUM_0

#define C_WHITE 0xFFFF
#define C_BG 0xFFFF
#define C_PANEL 0xEF5D
#define C_BORDER 0xD69A
#define C_BLUE 0x249F
#define C_DARK 0x18E3
#define C_MUTED 0x6B4D
#define C_GREEN 0x2547

static const char *TAG = "MODULINK";
static esp_lcd_panel_handle_t lcd;
static uint16_t *frame;
static uint16_t *strip;
static SemaphoreHandle_t lcd_done;
static radio_snapshot_t radios;
static unsigned rendered_revision, rendered_module_revision;
static module_snapshot_t module;
static bool auto_mic_started = false;
static bool mic_probe_attempted, mic_probe_active, mic_probe_detected;
static unsigned mic_probe_hits, mic_probe_revision;
static int64_t mic_probe_deadline;
static reaction_t reaction = { .pending = MODULE_NONE };
static connection_events_t connections = { .last_stable = MODULE_NONE };
static const char *target_name(module_id_t id)
{
    return id == UI_EXPANDER ? "I2C EXPANSION" :
           id == UI_MIC_SIGNAL ? "MICROPHONE" : modules_name(id);
}
static hold_t face_hold;
static int auto_opened_page = -1;
static module_id_t opened_id = MODULE_NONE;
static bool speaker_from_control;
static int64_t expression_at;
static unsigned face_random = 0xa713592u;
static unsigned face_expression;
static unsigned rendered_hold_progress;
static bool face_dirty = true;
static bool imu_ready;
static shake_t shake;
static unsigned imu_failures, dizzy_phase;
static int64_t imu_next_sample, imu_ready_at, dizzy_until;

static unsigned rendered_camera_revision, rendered_audio_revision;
static int list_page, selected_wifi = -1, keyboard_mode;
static bool show_password; /* Hidden by default; user can toggle visibility. */
static bool password_too_short;
static char password[64];
static size_t password_len;
enum { PAGE_HOME = -1, PAGE_WIRELESS = 4, PAGE_WIFI = 6, PAGE_BLE = 7, PAGE_PASSWORD = 8, PAGE_MUSIC = 3, PAGE_DIAGNOSTICS = 5 };
static int current_page = -1; /* -1 = home, 0..5 = app tiles, others = subpages */
static const char *music_last_command = NULL;
/* Local animation state, not a claim of phone playback telemetry. */
static bool vinyl_spinning;
static unsigned vinyl_phase;
static int64_t vinyl_next_frame;
static const char *app_names[] = {
    "CAMERA", "AUDIO", "MODULES", "MUSIC", "WIRELESS", "SETTINGS"
};

static uint16_t swap16(uint16_t c) { return (uint16_t)((c << 8) | (c >> 8)); }

static void pixel(int x, int y, uint16_t color)
{
    if (x >= 0 && x < LCD_W && y >= 0 && y < LCD_H)
        frame[y * LCD_W + x] = swap16(color);
}

static void rect(int x, int y, int w, int h, uint16_t color)
{
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            pixel(xx, yy, color);
}

static const uint8_t *glyph(char c)
{
    static const uint8_t blank[7] = {0};
    static const uint8_t letters[26][7] = {
        {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},
        {14,17,16,16,16,17,14},{30,17,17,17,17,17,30},
        {31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
        {14,17,16,23,17,17,14},{17,17,17,31,17,17,17},
        {31,4,4,4,4,4,31},{7,2,2,2,18,18,12},
        {17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
        {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},
        {14,17,17,17,17,17,14},{30,17,17,30,16,16,16},
        {14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
        {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},
        {17,17,17,17,17,17,14},{17,17,17,17,17,10,4},
        {17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
        {17,17,10,4,4,4,4},{31,1,2,4,8,16,31}
    };
    static const uint8_t digits[10][7] = {
        {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},
        {14,17,1,2,4,8,31},{30,1,1,14,1,1,30},
        {2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},
        {14,17,17,14,17,17,14},{14,17,17,15,1,1,14}
    };
    static const uint8_t dot[7] = {0,0,0,0,0,12,12};
    static const uint8_t dash[7] = {0,0,0,31,0,0,0};
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c >= '0' && c <= '9') return digits[c - '0'];
    static const uint8_t lower[26][7] = {
        {0,0,14,1,15,17,15},{16,16,22,25,17,17,30},
        {0,0,14,17,16,17,14},{1,1,13,19,17,17,15},
        {0,0,14,17,31,16,14},{6,9,8,28,8,8,8},
        {0,0,15,17,15,1,14},{16,16,22,25,17,17,17},
        {4,0,12,4,4,4,14},{2,0,6,2,2,18,12},
        {16,16,18,20,24,20,18},{12,4,4,4,4,4,14},
        {0,0,26,21,21,21,21},{0,0,22,25,17,17,17},
        {0,0,14,17,17,17,14},{0,0,30,17,30,16,16},
        {0,0,15,17,15,1,1},{0,0,22,25,16,16,16},
        {0,0,15,16,14,1,30},{8,8,28,8,8,9,6},
        {0,0,17,17,17,19,13},{0,0,17,17,17,10,4},
        {0,0,17,17,21,21,10},{0,0,17,10,4,10,17},
        {0,0,17,17,15,1,14},{0,0,31,2,4,8,31}
    };
    static const char symbols[] = "!@#$%^&*()_+=[]{};:'\",<>?/\\|`~";
    static const uint8_t shapes[][7] = {
        {4,4,4,4,4,0,4},{14,17,23,21,23,16,14},{10,31,10,10,31,10,0},
        {4,15,20,14,5,30,4},{25,25,2,4,8,19,19},{4,10,17,0,0,0,0},
        {12,18,20,8,21,18,13},{0,21,14,31,14,21,0},{2,4,8,8,8,4,2},
        {8,4,2,2,2,4,8},{0,0,0,0,0,0,31},{0,4,4,31,4,4,0},
        {0,0,31,0,31,0,0},{14,8,8,8,8,8,14},{14,2,2,2,2,2,14},
        {3,4,4,8,4,4,3},{24,4,4,2,4,4,24},{0,12,12,0,12,4,8},
        {0,12,12,0,12,12,0},{4,4,8,0,0,0,0},{10,10,0,0,0,0,0},
        {0,0,0,0,12,4,8},{2,4,8,16,8,4,2},{8,4,2,1,2,4,8},
        {14,17,1,2,4,0,4},{1,2,4,8,16,0,0},{16,8,4,2,1,0,0},
        {4,4,4,4,4,4,4},{8,4,0,0,0,0,0},{0,0,9,22,0,0,0}
    };
    if (c >= 'a' && c <= 'z') return lower[c - 'a'];
    const char *sym = strchr(symbols, c);
    if (c && sym) return shapes[sym - symbols];
    if (c == '.') return dot;
    if (c == '-') return dash;
    return blank;
}

static void draw_text(int x, int y, const char *s, int scale, uint16_t color)
{
    while (*s) {
        const uint8_t *g = glyph(*s++);
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < 5; col++)
                if (g[row] & (1 << (4 - col)))
                    rect(x + col * scale, y + row * scale, scale, scale, color);
        x += 6 * scale;
    }
}

static void center_text(int y, const char *s, int scale, uint16_t color)
{
    draw_text((LCD_W - (int)strlen(s) * 6 * scale) / 2, y, s, scale, color);
}

static void card(int x, int y, int w, int h)
{
    // Small clipped corners keep cards soft without extra rendering dependencies.
    rect(x + 2, y, w - 4, h, C_BORDER);
    rect(x, y + 2, w, h - 4, C_BORDER);
    rect(x + 2, y + 1, w - 4, h - 2, C_PANEL);
    rect(x + 1, y + 2, w - 2, h - 4, C_PANEL);
}

/* Filled ellipse with integer arithmetic; all dimensions are small enough
 * for 32-bit products. No per-frame allocation or blocking animation. */
#define FACE_BG 0x0842
#define FACE_CYAN 0x67BF
#define FACE_GREEN 0x6FBA
#define FACE_ORANGE 0xFD49
#define FACE_DIM 0x4BEF

/* Expressions deliberately use only solid shapes and short strokes. */
enum { FACE_NORMAL, FACE_HAPPY, FACE_SLEEPY, FACE_CURIOUS,
       FACE_DETECTED, FACE_ERROR, FACE_DIZZY };

static void ellipse(int cx, int cy, int rx, int ry, uint16_t color)
{
    int rx2 = rx * rx, ry2 = ry * ry;
    for (int dy = -ry; dy <= ry; ++dy) {
        int dx = rx;
        while (dx > 0 && dx*dx*ry2 + dy*dy*rx2 > rx2*ry2) --dx;
        rect(cx - dx, cy + dy, 2*dx + 1, 1, color);
    }
}

static void stroke(int x0, int y0, int x1, int y1, int radius, uint16_t color)
{
    int dx = x1-x0, dy = y1-y0;
    int steps = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    if (!steps) { ellipse(x0,y0,radius,radius,color); return; }
    for (int i=0; i<=steps; ++i)
        ellipse(x0 + dx*i/steps, y0 + dy*i/steps, radius, radius, color);
}

static void arc_smile(int cx, int cy, int half, int depth, uint16_t color)
{
    for (int x=-half; x<=half; ++x) {
        int y=cy + depth*(half*half-x*x)/(half*half);
        ellipse(cx+x,y,3,3,color);
    }
}

static unsigned hold_progress(void)
{
    if (!face_hold.down || face_hold.cancelled || face_hold.fired) return 0;
    int64_t elapsed = esp_timer_get_time() - face_hold.since;
    return elapsed >= HOLD_US ? 12 : (unsigned)(elapsed * 12 / HOLD_US);
}

static void draw_home(void)
{
    rect(0, 0, LCD_W, LCD_H, FACE_BG);
    bool detected = recognized_target(reaction.pending);
    bool error = !detected && module.expander_ready && module.stable &&
                 module.id == MODULE_CAMERA &&
                 (camera_link_state() == CAMERA_LINK_SENSOR_ERROR ||
                  camera_link_state() == CAMERA_LINK_UART_ERROR ||
                  camera_link_state() == CAMERA_LINK_CAPTURE_ERROR);
    unsigned mood = detected ? FACE_DETECTED : error ? FACE_ERROR :
                    dizzy_until ? FACE_DIZZY : face_expression;
    uint16_t ink = mood == FACE_DETECTED ? FACE_GREEN :
                   (mood == FACE_ERROR || mood == FACE_DIZZY) ? FACE_ORANGE : FACE_CYAN;

    /* Keep the face itself uncluttered like the supplied reference. */
    if (mood == FACE_NORMAL) {
        rect(50, 70, 42, 62, ink); rect(148, 70, 42, 62, ink);
        ellipse(71,70,21,21,ink); ellipse(71,132,21,21,ink);
        ellipse(169,70,21,21,ink); ellipse(169,132,21,21,ink);
        arc_smile(120,178,19,10,ink);
    } else if (mood == FACE_HAPPY) {
        for (int x=-26; x<=26; ++x) {
            int rise=24*(26*26-x*x)/(26*26);
            ellipse(71+x,111-rise,5,5,ink);
            ellipse(169+x,111-rise,5,5,ink);
        }
        for (int y=174; y<=194; ++y) {
            int width=(194-y)*22/20;
            rect(120-width,y,2*width+1,1,ink);
        }
    } else if (mood == FACE_SLEEPY) {
        stroke(50,114,91,114,5,ink); stroke(149,114,190,114,5,ink);
        ellipse(120,176,9,13,ink);
        draw_text(185,55,"Z",2,ink); draw_text(211,42,"Z",1,ink);
    } else if (mood == FACE_CURIOUS) {
        rect(50,70,42,62,ink); ellipse(71,70,21,21,ink);
        ellipse(71,132,21,21,ink);
        rect(148,96,42,35,ink); ellipse(169,96,21,21,ink);
        ellipse(169,131,21,21,ink);
        for (int x=-13; x<=13; ++x)
            ellipse(120+x,183-7*(13*13-x*x)/(13*13),3,3,ink);
    } else if (mood == FACE_DIZZY) {
        /* Wobble the face in opposite directions, not the physical device. */
        int wobble = dizzy_phase % 2 ? 8 : -8;
        for (int i = 0; i < 2; ++i) {
            int cx = (i ? 169 : 71) + wobble;
            int cy = 108 + ((i + dizzy_phase) % 2 ? 7 : -7);
            stroke(cx-19,cy-19,cx+19,cy+19,5,ink);
            stroke(cx+19,cy-19,cx-19,cy+19,5,ink);
        }
        for (int x = -22; x < 22; ++x) {
            int y = ((x+22)/7) % 2 ? 181 : 190;
            ellipse(120+wobble+x,y,3,3,ink);
        }
    } else if (mood == FACE_DETECTED) {
        ellipse(71,106,32,47,ink); ellipse(169,106,32,47,ink);
        ellipse(120,183,16,20,ink);
        stroke(20,68,40,68,2,ink); stroke(30,58,30,78,2,ink);
        stroke(200,68,220,68,2,ink); stroke(210,58,210,78,2,ink);
    } else {
        stroke(47,70,95,93,5,ink); stroke(145,93,193,70,5,ink);
        rect(53,102,36,28,ink); ellipse(71,102,18,15,ink);
        ellipse(169,102,18,15,ink); rect(151,102,36,28,ink);
        for (int x=-18; x<=18; ++x)
            ellipse(120+x,193-12*(18*18-x*x)/(18*18),3,3,ink);
    }
    rendered_hold_progress = hold_progress();
    /* Small footer only; no large labels interrupt the expression. */
    center_text(230, mood == FACE_DETECTED ? "MODULE DETECTED" :
                     mood == FACE_ERROR ? "CONNECTION ERROR" :
                     mood == FACE_DIZZY ? "WOAH!" : "MODULINK", 1, ink);
    if (mood == FACE_DETECTED)
        center_text(244, target_name(reaction.pending), 1, FACE_DIM);
    else if (mood == FACE_ERROR)
        center_text(244, "CHECK CAMERA LINK", 1, FACE_DIM);
    else
        center_text(244, mic_probe_active ? "MIC CHECK / HOLD 3 SEC" :
                    "HOLD 3 SEC / TAP FOOTER", 1, FACE_DIM);
    rect(48, 265, 144, 3, FACE_DIM);
    rect(48, 265, 12 * rendered_hold_progress, 3, ink);
}

static void flush_screen(void)
{
    for (int y = 0; y < LCD_H; y += STRIP_H) {
        memcpy(strip, &frame[y * LCD_W], LCD_W * STRIP_H * sizeof(uint16_t));
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(
            lcd, 0, y, LCD_W, y + STRIP_H, strip));
        // Wait for the DMA completion ISR before reusing this memory.
        if (xSemaphoreTake(lcd_done, pdMS_TO_TICKS(1000)) != pdTRUE)
            ESP_ERROR_CHECK(ESP_ERR_TIMEOUT);
    }
}


static void draw_page(int page)
{
    rect(0, 0, LCD_W, LCD_H, C_BG);
    rect(0, 0, LCD_W, 4, C_BLUE);
    draw_text(12, 14, "MODULINK", 2, C_DARK);
    draw_text(169, 17, "V1.0", 1, C_MUTED);
    rect(12, 37, 216, 1, C_BORDER);
    card(12, 48, 66, 30);
    draw_text(23, 59, "BACK", 1, C_BLUE);
    if (page == 0) {
        camera_link_state_t state = camera_link_state();
        const char *status = state == CAMERA_LINK_READY ? "CONNECTED" :
                             state == CAMERA_LINK_SENSOR_ERROR ? "SENSOR ERROR" :
                             state == CAMERA_LINK_DISABLED ? "USB CONSOLE NEEDED" :
                             state == CAMERA_LINK_UART_ERROR ? "UART ERROR" :
                             state == CAMERA_LINK_CAPTURING ? "CAPTURING" :
                             state == CAMERA_LINK_RECEIVING ? "RECEIVING" :
                             state == CAMERA_LINK_PHOTO_READY ? "PHOTO READY" :
                             state == CAMERA_LINK_CAPTURE_ERROR ? "CAPTURE FAILED" :
                             "WAITING FOR CAMERA";
        draw_text(88, 59, status, 1, camera_link_can_capture() ? C_GREEN : C_MUTED);
        card(18, 80, 204, 154);
        unsigned w, h;
        const uint16_t *photo = camera_link_photo(&w, &h);
        if (photo && w && h) {
            /* Aspect-fit into 200x150; pixel() handles LCD byte order. */
            unsigned dw = 200, dh = h * dw / w;
            if (dh > 150) { dh = 150; dw = w * dh / h; }
            int left = (LCD_W - (int)dw) / 2;
            int top = 82 + (150 - (int)dh) / 2;
            for (unsigned y = 0; y < dh; ++y)
                for (unsigned x = 0; x < dw; ++x)
                    pixel(left + x, top + y, photo[(y * h / dh) * w + x * w / dw]);
        } else if (state == CAMERA_LINK_RECEIVING) {
            char msg[32];
            snprintf(msg, sizeof(msg), "RECEIVING %u%%", camera_link_progress());
            center_text(143, msg, 1, C_DARK);
            rect(35, 164, 170, 8, C_BORDER);
            rect(35, 164, 170 * camera_link_progress() / 100, 8, C_BLUE);
        } else {
            center_text(145, state == CAMERA_LINK_CAPTURING ? "TAKING PHOTO" :
                         state == CAMERA_LINK_CAPTURE_ERROR ? "TRY CAPTURE AGAIN" :
                         "NO PHOTO", 1, C_MUTED);
        }
        card(18, 240, 204, 32);
        center_text(252, camera_link_can_capture() ? "CAPTURE PHOTO" : "PLEASE WAIT",
                    1, camera_link_can_capture() ? C_BLUE : C_MUTED);
        return;
    }
    if (page == 1) {
        audio_snapshot_t mic = audio_snapshot();
        draw_text(88, 59, mic.error ? "I2S ERROR" : mic.running ? "MIC ACTIVE" : "MIC STOPPED",
                  1, mic.running ? C_GREEN : C_MUTED);
        card(18, 85, 204, 148);
        center_text(96, "INMP441 SOUND METER", 1, C_DARK);
        char value[24];
        if (mic.running && mic.has_signal) {
            snprintf(value, sizeof(value), "%d DBFS", mic.dbfs);
            center_text(122, value, 2, C_DARK);
        } else {
            center_text(122, mic.running ? "NO SIGNAL" : "READY TO START", 1, C_MUTED);
        }
        rect(30, 158, 180, 18, C_BORDER);
        rect(30, 158, 180 * mic.level / 100, 18, C_GREEN);
        center_text(185, "RELATIVE LEVEL", 1, C_MUTED);
        center_text(207, "LOCAL ONLY - NO RECORDING", 1, C_MUTED);
        card(18, 240, 204, 32);
        center_text(252, mic.running ? "STOP MIC" : "START MIC", 1, C_BLUE);
        return;
    }
    draw_text(12, 95, app_names[page], 2, C_DARK);
    rect(12, 123, 216, 1, C_BORDER);
    if (page == 5) {
        draw_text(12, 142, "DEVICE SETTINGS", 1, C_MUTED);
        card(12, 164, 216, 49);
        draw_text(22, 174, "MODULINK V1.0", 1, C_DARK);
        draw_text(22, 193, "ESP32 S3", 1, C_MUTED);
    } else {
        draw_text(12, 145, "COMING SOON", 1, C_MUTED);
    }
    center_text(267, "TOUCH NAVIGATION", 1, C_GREEN);
}

static esp_err_t touch_init(void)
{
    i2c_config_t config = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = TOUCH_SDA,
        .scl_io_num = TOUCH_SCL,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 100000,
    };
    esp_err_t err = i2c_param_config(TOUCH_PORT, &config);
    if (err != ESP_OK) return err;
    err = i2c_driver_install(TOUCH_PORT, config.mode, 0, 0, 0);
    if (err != ESP_OK) return err;
    /* Read the touch count register to check whether the controller responds. */
    uint8_t reg = 0x02, count = 0;
    return i2c_master_write_read_device(TOUCH_PORT, TOUCH_ADDR,
                                         &reg, 1, &count, 1,
                                         pdMS_TO_TICKS(100));
}

/* QMI8658C onboard IMU. Reuse the already-installed touch I2C bus.
 * WHO_AM_I is checked before writes. Failure is nonfatal. */
#define IMU_ADDR 0x6B
static bool imu_write(uint8_t reg, uint8_t value)
{
    uint8_t data[] = {reg, value};
    return i2c_master_write_to_device(TOUCH_PORT, IMU_ADDR, data, sizeof(data),
                                      pdMS_TO_TICKS(20)) == ESP_OK;
}

static bool imu_read(uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_write_read_device(TOUCH_PORT, IMU_ADDR, &reg, 1,
                                        data, len, pdMS_TO_TICKS(20)) == ESP_OK;
}

static void imu_init(void)
{
    uint8_t who = 0;
    /* CTRL7 disable, CTRL1 auto-increment little endian, CTRL2 ±4g/125Hz,
     * CTRL7 accelerometer enable. No gyro or interrupt pin needed. */
    imu_ready = imu_read(0x00, &who, 1) && who == 0x05 &&
                imu_write(0x08, 0x00) && imu_write(0x02, 0x40) &&
                imu_write(0x03, 0x16) && imu_write(0x08, 0x01);
    imu_ready_at = esp_timer_get_time() + 200000;
    if (imu_ready) ESP_LOGI(TAG, "QMI8658C ready at 0x6B; shake gesture enabled");
    else ESP_LOGW(TAG, "QMI8658C unavailable; shake gesture disabled");
}

static int16_t imu_word(const uint8_t *p)
{
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void imu_tick(int64_t now)
{
    /* Keep sampling even during touch, so a shake can cancel a false hold.
     * Do not animate over apps or module reactions. */
    if (current_page != PAGE_HOME || recognized_target(reaction.pending)) {
        shake.initialized = false;
        shake.first_peak = 0;
        if (dizzy_until) { dizzy_until = 0; face_dirty = true; }
        return;
    }
    if (dizzy_until && now >= dizzy_until) {
        dizzy_until = 0;
        face_expression = FACE_NORMAL;
        expression_at = now + 1800000;
        face_dirty = true;
    } else if (dizzy_until) {
        unsigned phase = (unsigned)((SHAKE_DURATION_US - (dizzy_until-now))/120000);
        if (phase != dizzy_phase) { dizzy_phase = phase; face_dirty = true; }
    }
    if (!imu_ready || now < imu_ready_at || now < imu_next_sample) return;
    imu_next_sample = now + 25000;
    uint8_t raw[6];
    if (!imu_read(0x35, raw, sizeof(raw))) {
        shake.initialized = false;
        shake.first_peak = 0;
        if (++imu_failures >= 3) {
            imu_ready = false;
            ESP_LOGW(TAG, "IMU communication lost; shake gesture disabled");
        }
        return;
    }
    imu_failures = 0;
    if (shake_sample(&shake, imu_word(raw), imu_word(raw+2), imu_word(raw+4), now)) {
        dizzy_until = now + SHAKE_DURATION_US;
        dizzy_phase = 0;
        face_dirty = true;
        ESP_LOGI(TAG, "Shake detected; dizzy face");
    }
}

static bool touch_read(int *x, int *y)
{
    /* CST816T: 0x02 touch count, 0x03/04 X, 0x05/06 Y. */
    uint8_t reg = 0x02, data[5] = {0};
    if (i2c_master_write_read_device(TOUCH_PORT, TOUCH_ADDR,
                                      &reg, 1, data, sizeof(data),
                                      pdMS_TO_TICKS(50)) != ESP_OK)
        return false;
    if ((data[0] & 0x0f) == 0) return false;
    *x = ((data[1] & 0x0f) << 8) | data[2];
    *y = ((data[3] & 0x0f) << 8) | data[4];
    return *x >= 0 && *x < LCD_W && *y >= 0 && *y < LCD_H;
}

static bool hit(int x, int y, int left, int top, int w, int h)
{
    return x >= left && x < left + w && y >= top && y < top + h;
}

static void button_at(int x, int y, int w, int h, const char *label)
{
    card(x, y, w, h);
    draw_text(x + (w - (int)strlen(label)*6)/2, y + (h-7)/2, label, 1, C_BLUE);
}

/* Dark media remote: visual state describes phone HID only, never playback. */
#define MUSIC_BG     0x0863
#define MUSIC_PANEL  0x1948
#define MUSIC_EDGE   0x2A8B
#define MUSIC_INK    0xE77F
#define MUSIC_MUTED  0x8CBA
#define MUSIC_ACCENT FACE_CYAN
#define MUSIC_PAIR_X 12
#define MUSIC_PAIR_Y 124
#define MUSIC_PAIR_W 216
#define MUSIC_PAIR_H 28
#define VINYL_X 52
#define VINYL_Y 84
#define VINYL_R 32
#define VINYL_FRAME_US 100000LL

/* Explicit user taps send the same consumer-control HID reports as v0.8. */
typedef struct {
    int x, y, w, h;
    const char *label;
    const char *command;
    uint16_t usage;
} music_button_t;

static const music_button_t music_buttons[] = {
    {12,  167, 56, 49, "PREV",  "PREVIOUS",    0xb6},
    {74,  167, 92, 49, "PLAY/PAUSE", "PLAY/PAUSE", RADIO_MEDIA_PLAY_PAUSE},
    {172, 167, 56, 49, "NEXT",  "NEXT",        0xb5},
    {12,  231, 104, 28, "VOL -", "VOLUME_DOWN", 0xea},
    {124, 231, 104, 28, "VOL +", "VOLUME_UP",   0xe9},
};

static void music_round(int x, int y, int w, int h, int r, uint16_t color)
{
    rect(x+r,y,w-2*r,h,color);
    rect(x,y+r,w,h-2*r,color);
    ellipse(x+r,y+r,r,r,color);
    ellipse(x+w-r-1,y+r,r,r,color);
    ellipse(x+r,y+h-r-1,r,r,color);
    ellipse(x+w-r-1,y+h-r-1,r,r,color);
}

static void music_label(int x, int y, int w, const char *label, uint16_t ink)
{
    draw_text(x+(w-(int)strlen(label)*6)/2,y,label,1,ink);
}

static void music_triangle(int cx, int cy, bool right, int scale, uint16_t ink)
{
    for (int i=0; i<2*scale; ++i) {
        int half = scale - i/2;
        int x = right ? cx-scale+i : cx+scale-1-i;
        rect(x,cy-half,1,2*half+1,ink);
    }
}

static void music_icon(uint16_t usage, int cx, int cy, uint16_t ink)
{
    switch (usage) {
    case RADIO_MEDIA_PLAY_PAUSE:
        /* Local animation hint only. The phone decides actual play/pause. */
        if (radios.music_ready && vinyl_spinning) {
            music_round(cx-8,cy-11,5,23,2,ink);
            music_round(cx+3,cy-11,5,23,2,ink);
        } else music_triangle(cx+1,cy,true,11,ink);
        break;
    case 0xb6:
        rect(cx-12,cy-9,3,19,ink);
        music_triangle(cx+2,cy,false,8,ink);
        break;
    case 0xb5:
        music_triangle(cx-2,cy,true,8,ink);
        rect(cx+9,cy-9,3,19,ink);
        break;
    case 0xea: case 0xe9:
        rect(cx-12,cy-4,5,9,ink);
        for (int i=0;i<6;++i)
            rect(cx-7+i,cy-4-i/2,1,9+i,ink);
        stroke(cx+4,cy-4,cx+7,cy,1,ink);
        stroke(cx+7,cy,cx+4,cy+4,1,ink);
        break;
    default: break;
    }
}

/* A small original record illustration. Fixed-point directions are cheap
 * on the UI task; grooves and the highlighted sector rotate together. */
static void draw_vinyl(void)
{
    const int8_t dir[16][2] = {
        {32,0},{30,12},{23,23},{12,30},{0,32},{-12,30},{-23,23},{-30,12},
        {-32,0},{-30,-12},{-23,-23},{-12,-30},{0,-32},{12,-30},{23,-23},{30,-12}
    };
    const int cx=VINYL_X, cy=VINYL_Y;
    ellipse(cx,cy,VINYL_R,VINYL_R,MUSIC_EDGE);
    ellipse(cx,cy,30,30,0x0862);
    for (int r=28;r>=16;r-=4) {
        ellipse(cx,cy,r,r,0x2948);
        ellipse(cx,cy,r-1,r-1,0x10A3);
    }
    /* Moving highlight / groove reflections show real angular motion. */
    for (unsigned j=0;j<3;++j) {
        unsigned i=(vinyl_phase+j)&15u;
        int dx=dir[i][0],dy=dir[i][1];
        stroke(cx+dx*22/32,cy+dy*22/32,cx+dx*28/32,cy+dy*28/32,1,
               j==1 ? MUSIC_MUTED : MUSIC_EDGE);
    }
    ellipse(cx,cy,13,13,radios.music_ready ? MUSIC_ACCENT : MUSIC_MUTED);
    ellipse(cx,cy,9,9,0x2452);
    int dx=dir[vinyl_phase&15u][0],dy=dir[vinyl_phase&15u][1];
    stroke(cx+dx*5/32,cy+dy*5/32,cx+dx*11/32,cy+dy*11/32,1,MUSIC_INK);
    ellipse(cx,cy,2,2,MUSIC_BG);
}

static void draw_music(void)
{
    rect(0,0,LCD_W,LCD_H,MUSIC_BG);
    rect(0,0,LCD_W,3,MUSIC_ACCENT);
    music_round(12,12,44,30,10,MUSIC_PANEL);
    stroke(34,21,27,27,2,MUSIC_ACCENT);
    stroke(27,27,34,33,2,MUSIC_ACCENT);
    stroke(28,27,42,27,1,MUSIC_ACCENT);
    bool speaker_module = (module.expander_ready && module.stable &&
                           module.id == MODULE_AUDIO) || speaker_from_control;
    draw_text(68,13,speaker_module ? "SPEAKER" : "MUSIC",2,MUSIC_INK);
    draw_text(68,33,"MEDIA REMOTE",1,MUSIC_MUTED);
    /* Decorative equalizer mark, not audio levels or playback telemetry. */
    const int bars[] = {9,17,26,16,10};
    for (int i=0;i<5;++i)
        music_round(190+i*8,28-bars[i]/2,4,bars[i],1,
                    i==2 ? MUSIC_ACCENT : MUSIC_EDGE);

    music_round(12,47,216,75,12,MUSIC_EDGE);
    music_round(13,48,214,73,11,MUSIC_PANEL);
    draw_vinyl();
    uint16_t link_ink = radios.music_ready ? FACE_GREEN :
                        radios.music_mode ? FACE_ORANGE : MUSIC_MUTED;
    ellipse(94,61,3,3,link_ink);
    draw_text(103,57,radios.music_ready ? "PHONE CONNECTED" :
              radios.music_mode ? "PAIRING / SETUP" : "PHONE OFFLINE",1,link_ink);
    draw_text(96,71,"BLUETOOTH REMOTE",1,MUSIC_MUTED);
    draw_text(96,88,radios.music_ready ? "MEDIA KEYS READY" :
              radios.music_mode ? "OPEN PHONE BT" : "PAIR TO BEGIN",1,MUSIC_MUTED);
    const char *pair_label = radios.music_mode ?
        (radios.ble == RADIO_CONNECTED ? "DISCONNECT" : "CANCEL PAIRING") :
        "PAIR PHONE";
    music_round(MUSIC_PAIR_X,MUSIC_PAIR_Y,MUSIC_PAIR_W,MUSIC_PAIR_H,9,
                radios.music_mode ? MUSIC_EDGE : MUSIC_ACCENT);
    draw_text(MUSIC_PAIR_X+(MUSIC_PAIR_W-(int)strlen(pair_label)*12)/2,
              MUSIC_PAIR_Y+7,pair_label,2,
              radios.music_mode ? MUSIC_INK : MUSIC_BG);

    draw_text(12,156,"PLAYBACK",1,MUSIC_MUTED);
    rect(72,159,156,1,MUSIC_EDGE);
    for (size_t i=0;i<sizeof(music_buttons)/sizeof(music_buttons[0]);++i) {
        const music_button_t *b=&music_buttons[i];
        bool sent = music_last_command && !strcmp(music_last_command,b->command);
        bool prominent = b->usage == RADIO_MEDIA_PLAY_PAUSE && radios.music_ready;
        uint16_t fill = prominent ? MUSIC_ACCENT : MUSIC_PANEL;
        uint16_t ink = prominent ? MUSIC_BG : radios.music_ready ? MUSIC_INK : MUSIC_MUTED;
        music_round(b->x,b->y,b->w,b->h,10,sent ? MUSIC_ACCENT : MUSIC_EDGE);
        music_round(b->x+1,b->y+1,b->w-2,b->h-2,9,fill);
        if (b->usage == 0xea || b->usage == 0xe9) {
            music_icon(b->usage,b->x+22,b->y+14,ink);
            music_label(b->x+36,b->y+10,b->w-39,b->label,ink);
        } else {
            music_icon(b->usage,b->x+b->w/2,b->y+18,ink);
            music_label(b->x,b->y+36,b->w,b->label,ink);
        }
    }
    draw_text(12,220,"VOLUME",1,MUSIC_MUTED);
    rect(60,223,168,1,MUSIC_EDGE);
    char msg[38];
    if (music_last_command && !strcmp(music_last_command,"NOT READY"))
        snprintf(msg,sizeof(msg),"PAIR PHONE FIRST");
    else if (music_last_command)
        snprintf(msg,sizeof(msg),"SENT: %s",music_last_command);
    else snprintf(msg,sizeof(msg),"%s",radios.music_ready ? "READY FOR COMMANDS" : "CONNECT PHONE TO START");
    center_text(263,msg,1,radios.music_ready ? MUSIC_ACCENT : MUSIC_MUTED);
    center_text(273,"AUDIO VIA PHONE BLUETOOTH",1,MUSIC_MUTED);
}

/* Refresh only the record rectangle. Use existing DMA strip and wait for
 * completion exactly as in flush_screen; no extra framebuffer or task. */
static void vinyl_tick(int64_t now)
{
    if (!radios.music_ready) vinyl_spinning = false;
    if (current_page != PAGE_MUSIC || !vinyl_spinning || now < vinyl_next_frame)
        return;
    vinyl_next_frame = now + VINYL_FRAME_US;
    vinyl_phase = (vinyl_phase+1u)&15u;
    draw_vinyl();
    const int x=18, y=50, w=68, h=68;
    for (int offset=0;offset<h;offset+=STRIP_H) {
        int rows=h-offset < STRIP_H ? h-offset : STRIP_H;
        for (int row=0;row<rows;++row)
            memcpy(strip+row*w, frame+(y+offset+row)*LCD_W+x,
                   w*sizeof(uint16_t));
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(lcd,x,y+offset,x+w,y+offset+rows,strip));
        if (xSemaphoreTake(lcd_done,pdMS_TO_TICKS(1000)) != pdTRUE)
            ESP_ERROR_CHECK(ESP_ERR_TIMEOUT);
    }
}

static void short_text(int x, int y, const char *s, size_t max, uint16_t color)
{
    char buf[40];
    size_t n = strlen(s);
    if (n > max) n = max;
    if (n >= sizeof(buf)) n = sizeof(buf)-1;
    for (size_t i = 0; i < n; i++)
        buf[i] = (s[i] >= 32 && s[i] <= 126) ? s[i] : '?';
    buf[n] = 0;
    draw_text(x, y, buf, 1, color);
}

static void radio_header(const char *label)
{
    rect(0, 0, LCD_W, LCD_H, C_BG);
    rect(0, 0, LCD_W, 4, C_BLUE);
    button_at(12, 12, 56, 30, "BACK");
    draw_text(80, 19, label, 2, C_DARK);
    rect(12, 51, 216, 1, C_BORDER);
}

static const char *state_name(radio_state_t s)
{
    switch (s) {
    case RADIO_OFF: return "Idle";
    case RADIO_STARTING: return "Starting";
    case RADIO_IDLE: return "Ready";
    case RADIO_SCANNING: return "Scanning";
    case RADIO_CONNECTING: return "Connecting";
    case RADIO_CONNECTED: return "Connected";
    default: return "Check status";
    }
}

static void draw_wireless(void)
{
    radio_header("CONTROLS");
    card(12, 60, 216, 45);
    draw_text(24, 66, "WI-FI", 2, C_DARK);
    short_text(24, 88, radios.wifi_on ? state_name(radios.wifi) : "Off", 26, C_MUTED);
    draw_text(206, 75, ">", 2, C_BLUE);
    card(12, 112, 216, 45);
    draw_text(24, 118, "BLUETOOTH", 2, C_DARK);
    short_text(24, 140, state_name(radios.ble), 26, C_MUTED);
    draw_text(206, 127, ">", 2, C_BLUE);
    card(12, 164, 216, 45);
    draw_text(24, 170, "SPEAKER", 2, C_DARK);
    short_text(24, 192, radios.music_ready ? "Phone HID connected" : "Via phone Bluetooth", 30, C_MUTED);
    draw_text(206, 179, ">", 2, C_BLUE);
    button_at(12, 216, 216, 35, "DIAGNOSTICS / MANUAL APPS");
    center_text(267, "POWER OFF TO SWAP MODULES", 1, C_MUTED);
}

static void draw_diagnostics(void)
{
    radio_header("DIAGNOSTICS");
    char line[36];
    short_text(12, 62, module.expander_ready ? "MCP23017 READY / 0x20" : "MCP23017 OFFLINE", 36, C_DARK);
    short_text(12, 78, module.expander_ready && module.stable ? modules_name(module.id) : "ID NOT STABLE", 36, C_MUTED);
    snprintf(line, sizeof(line), "Camera: %s", camera_link_can_capture() ? "ready" : "not ready");
    short_text(12, 94, line, 36, C_DARK);
    snprintf(line, sizeof(line), "Mic: %s", audio_snapshot().running ? "running" : "stopped");
    short_text(12, 110, line, 36, C_DARK);
    snprintf(line, sizeof(line), "RAM free: %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)/1024));
    short_text(12, 126, line, 36, C_MUTED);
    snprintf(line, sizeof(line), "PSRAM free: %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)/1024));
    short_text(12, 142, line, 36, C_MUTED);
    button_at(12, 164, 104, 40, "CAMERA");
    button_at(124, 164, 104, 40, "MIC");
    button_at(12, 212, 216, 40, "MODULE TEST / ID");
    center_text(266, "MANUAL APPS - CHECK WIRING", 1, C_MUTED);
}

static void draw_radio_list(bool wifi)
{
    radio_state_t state = wifi ? radios.wifi : radios.ble;
    const radio_peer_t *items = wifi ? radios.wifi_peers : radios.ble_peers;
    int count = wifi ? radios.wifi_count : radios.ble_count;
    radio_header(wifi ? "WI-FI" : "BLE");
    if (wifi) button_at(12, 61, 68, 30, radios.wifi_on ? "TURN OFF" : "TURN ON");
    if (!wifi && radios.music_mode)
        button_at(12, 61, 216, 30, state == RADIO_CONNECTED ? "DISCONNECT MUSIC" : "CANCEL MUSIC PAIR");
    else if (state == RADIO_CONNECTED || state == RADIO_CONNECTING)
        button_at(wifi ? 88 : 12, 61, wifi ? 140 : 216, 30, "DISCONNECT");
    else
        button_at(wifi ? 88 : 12, 61, wifi ? 140 : 216, 30,
                  state == RADIO_SCANNING ? "SCANNING..." : "SCAN");
    short_text(12, 98, wifi ? radios.wifi_message : radios.ble_message, 36, C_MUTED);
    if (state == RADIO_CONNECTED || state == RADIO_CONNECTING) {
        card(12, 118, 216, 86);
        draw_text(22, 130, state_name(state), 2, C_GREEN);
        short_text(22, 155, wifi ? radios.wifi_name : radios.ble_name, 33, C_DARK);
        if (wifi && state == RADIO_CONNECTED) short_text(22, 176, radios.ip, 32, C_MUTED);
        else if (!wifi) draw_text(22, 176, "BLE LINK ONLY", 1, C_MUTED);
        return;
    }
    if ((!wifi && radios.music_mode) || (wifi && !radios.wifi_on) || state == RADIO_SCANNING || state == RADIO_STARTING) return;
    int max_page = count ? (count-1)/3 : 0;
    if (list_page > max_page) list_page = max_page;
    for (int row = 0; row < 3; row++) {
        int i = list_page*3 + row, y = 113 + row*40;
        if (i >= count) break;
        card(12, y, 216, 36);
        short_text(20, y+6, items[i].name, 32, C_DARK);
        char info[34];
        snprintf(info, sizeof(info), "%d dBm / %s", items[i].rssi,
                 !items[i].available ? "UNSUPPORTED" : wifi ?
                 (items[i].secured ? "SECURED" : "OPEN") : "CONNECTABLE");
        short_text(20, y+20, info, 32, items[i].available ? C_BLUE : C_MUTED);
    }
    if (count) {
        button_at(12, 238, 65, 30, "PREV");
        button_at(163, 238, 65, 30, "NEXT");
        char label[32];
        snprintf(label, sizeof(label), "%d/%d", list_page+1, max_page+1);
        center_text(250, label, 1, C_MUTED);
    }
}

/* QWERTY rows share geometry with the touch hitboxes. */
static const char *keyboard_row(int row)
{
    static const char *lower[4] = {
        "qwertyuiop", "asdfghjkl", "zxcvbnm", "0123456789"
    };
    static const char *upper[4] = {
        "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM", "0123456789"
    };
    static const char *symbols[4] = {
        "!@#$%^&*()", "-_+=[]{};", ":'\",.<>", "?/\\|`~"
    };
    if (row < 0 || row >= 4) return "";
    return (keyboard_mode == 2 ? symbols :
            keyboard_mode == 1 ? upper : lower)[row];
}

static int keyboard_row_x(int row)
{
    int count = (int)strlen(keyboard_row(row));
    return (LCD_W - count * 22) / 2;
}

/* Returns 0 for touches outside keys, including the gaps. */
static char keyboard_key_at(int x, int y)
{
    for (int row = 0; row < 4; row++) {
        int top = 108 + row * 28;
        if (y < top || y >= top + 24) continue;
        const char *keys = keyboard_row(row);
        int left = keyboard_row_x(row);
        if (x < left) return 0;
        int col = (x - left) / 22;
        if (col < 0 || col >= (int)strlen(keys)) return 0;
        if (x >= left + col * 22 + 21) return 0;
        return keys[col];
    }
    return 0;
}

static void wipe_password(void)
{
    volatile char *p = password;
    for (size_t i = 0; i < sizeof(password); i++) p[i] = 0;
    password_len = 0;
    show_password = false;
    password_too_short = false;
}

static void draw_password(void)
{
    radio_header("PASSWORD");
    if (password_too_short)
        draw_text(12, 61, "NEED 8-63 CHARACTERS", 1, C_BLUE);
    else if (selected_wifi >= 0 && selected_wifi < radios.wifi_count)
        short_text(12, 61, radios.wifi_peers[selected_wifi].name, 36, C_DARK);

    /* Only the last 28 characters fit on this 240-pixel display. */
    char display[29];
    size_t visible = password_len > 28 ? 28 : password_len;
    if (show_password) {
        memcpy(display, password + password_len - visible, visible);
    } else {
        memset(display, '*', visible);
    }
    display[visible] = 0;
    card(12, 76, 216, 28);
    short_text(18, 86, visible ? display : "Enter 8-63 characters", 28, C_DARK);
    char count[8];
    snprintf(count, sizeof(count), "%u", (unsigned)password_len);
    draw_text(208, 86, count, 1, C_MUTED);

    for (int row = 0; row < 4; row++) {
        const char *keys = keyboard_row(row);
        int left = keyboard_row_x(row);
        int top = 108 + row * 28;
        for (int col = 0; keys[col]; col++) {
            char label[2] = { keys[col], 0 };
            button_at(left + col * 22, top, 21, 24, label);
        }
    }

    button_at(10, 222, 50, 22, keyboard_mode == 1 ? "LOWER" : "SHIFT");
    button_at(64, 222, 50, 22, keyboard_mode == 2 ? "ABC" : "SYM");
    button_at(118, 222, 50, 22, show_password ? "HIDE" : "SHOW");
    button_at(172, 222, 58, 22, "DEL");
    button_at(10, 248, 104, 26, "SPACE");
    button_at(122, 248, 108, 26, "JOIN");
}

static void draw_modules(void)
{
    radio_header("MODULES");
    card(12, 66, 216, 99);
    draw_text(22, 77, "EXPANSION BUS", 1, C_MUTED);
    draw_text(22, 94, module.expander_ready ? "MCP23017 READY" : "NOT DETECTED", 2,
              module.expander_ready ? C_GREEN : C_MUTED);
    draw_text(22, 122, "I2C 0x20 / 3.3V", 1, C_MUTED);
    short_text(22, 142, !module.expander_ready ? "Check expansion wiring" :
               !module.stable ? "Reading module ID..." : modules_name(module.id),
               32, module.stable ? C_BLUE : C_MUTED);
    if (module.expander_ready && module.stable) {
        if (module.id == MODULE_LED) {
            button_at(12, 184, 216, 47, module.led_on ? "LED ON - TAP TO TURN OFF" : "LED OFF - TAP TO TURN ON");
        } else if (module.id == MODULE_BUTTON) {
            card(12, 184, 216, 47);
            center_text(201, module.button_pressed ? "PRESSED" : "RELEASED", 2, C_GREEN);
        } else {
            center_text(192, module.id == MODULE_NONE ? "NO MODULE ATTACHED" :
                        module.id == MODULE_UNKNOWN ? "UNRECOGNIZED ID" :
                        module.id == MODULE_MIC ? "MIC ID - OPEN AUDIO" :
                        module.id == MODULE_CAMERA ? "CAMERA ID - OPEN CAMERA" :
                        module.id == MODULE_AUDIO ? "SPEAKER ID - OPEN MUSIC" :
                        "ID OK - DRIVER PENDING", 1, C_MUTED);
        }
    }
    center_text(253, "POWER OFF TO SWAP", 1, C_MUTED);
}

static void redraw(void)
{
    radio_snapshot(&radios);
    module = modules_snapshot();
    if (current_page == PAGE_HOME) draw_home();
    else if (current_page == 2) draw_modules();
    else if (current_page == PAGE_WIRELESS) draw_wireless();
    else if (current_page == PAGE_DIAGNOSTICS) draw_diagnostics();
    else if (current_page == PAGE_WIFI) draw_radio_list(true);
    else if (current_page == PAGE_BLE) draw_radio_list(false);
    else if (current_page == PAGE_PASSWORD) draw_password();
    else if (current_page == PAGE_MUSIC) draw_music();
    else draw_page(current_page);
    rendered_revision = radios.revision;
    rendered_module_revision = module.revision;
    rendered_camera_revision = camera_link_revision();
    rendered_audio_revision = audio_snapshot().revision;
    flush_screen();
}

static void handle_tap(int x, int y)
{
    // Do not log touch coordinates: keyboard touches could reveal passwords.
    if (current_page == PAGE_PASSWORD) {
        if (hit(x, y, 12, 12, 56, 30)) {
            wipe_password();
            current_page = PAGE_WIFI;
        } else if (hit(x, y, 10, 222, 50, 22)) {
            keyboard_mode = keyboard_mode == 1 ? 0 : 1;
        } else if (hit(x, y, 64, 222, 50, 22)) {
            keyboard_mode = keyboard_mode == 2 ? 0 : 2;
        } else if (hit(x, y, 118, 222, 50, 22)) {
            show_password = !show_password;
        } else if (hit(x, y, 172, 222, 58, 22)) {
            password_too_short = false;
            if (password_len) password[--password_len] = 0;
        } else if (hit(x, y, 10, 248, 104, 26)) {
            password_too_short = false;
            if (password_len < 63) {
                password[password_len++] = ' ';
                password[password_len] = 0;
            }
        } else if (hit(x, y, 122, 248, 108, 26)) {
            if (password_len < 8) {
                password_too_short = true;
            } else {
                radio_wifi_connect(selected_wifi, password);
                wipe_password();
                current_page = PAGE_WIFI;
            }
        } else {
            char key = keyboard_key_at(x, y);
            if (key && password_len < 63) {
                password_too_short = false;
                password[password_len++] = key;
                password[password_len] = 0;
            }
        }
        redraw();
        return;
    }
    if (current_page == PAGE_WIFI || current_page == PAGE_BLE) {
        bool wifi = current_page == PAGE_WIFI;
        radio_state_t s = wifi ? radios.wifi : radios.ble;
        int count = wifi ? radios.wifi_count : radios.ble_count;
        const radio_peer_t *items = wifi ? radios.wifi_peers : radios.ble_peers;
        if (hit(x,y,12,12,56,30)) current_page = PAGE_WIRELESS;
        else if (wifi && hit(x,y,12,61,68,30)) radio_wifi_toggle();
        else if (hit(x,y,wifi ? 88 : 12,61,wifi ? 140 : 216,30)) {
            if (!wifi && radios.music_mode) {
                radio_music_stop();
                radio_snapshot(&radios);
            } else if (s == RADIO_CONNECTED || s == RADIO_CONNECTING) {
                if (wifi) radio_wifi_disconnect(); else radio_ble_disconnect();
            } else {
                list_page = 0;
                if (wifi) radio_wifi_scan(); else radio_ble_scan();
            }
        } else if (s == RADIO_IDLE || s == RADIO_ERROR) {
            if (hit(x,y,12,238,65,30) && list_page > 0) list_page--;
            else if (hit(x,y,163,238,65,30) && (list_page+1)*3 < count) list_page++;
            else if (hit(x,y,12,113,216,120)) {
                int i = list_page*3 + (y-113)/40;
                if (i < count && items[i].available) {
                    if (!wifi) radio_ble_connect(i);
                    else if (!items[i].secured) radio_wifi_connect(i, "");
                    else {
                        selected_wifi = i; keyboard_mode = 0; wipe_password();
                        current_page = PAGE_PASSWORD;
                    }
                }
            }
        }
        redraw(); return;
    }
    if (current_page == 2) {
        if (hit(x,y,12,12,56,30)) { current_page = PAGE_HOME; auto_opened_page = -1; }
        else if (hit(x,y,12,184,216,47)) modules_toggle_led();
        redraw(); return;
    }
    if (current_page == PAGE_WIRELESS) {
        if (hit(x,y,12,12,56,30)) current_page = PAGE_HOME;
        else if (hit(x,y,12,60,216,45)) { current_page = PAGE_WIFI; list_page = 0; }
        else if (hit(x,y,12,112,216,45)) { current_page = PAGE_BLE; list_page = 0; }
        else if (hit(x,y,12,164,216,45)) {
            current_page = PAGE_MUSIC;
            speaker_from_control = true;
            music_last_command = NULL;
        }
        else if (hit(x,y,12,216,216,35)) current_page = PAGE_DIAGNOSTICS;
        redraw(); return;
    }
    if (current_page == PAGE_DIAGNOSTICS) {
        if (hit(x,y,12,12,56,30)) current_page = PAGE_WIRELESS;
        else if (hit(x,y,12,164,104,40)) current_page = 0;
        else if (hit(x,y,124,164,104,40)) current_page = 1;
        else if (hit(x,y,12,212,216,40)) current_page = 2;
        redraw(); return;
    }
    if (current_page == PAGE_MUSIC) {
        if (hit(x,y,12,12,56,30)) {
            current_page = speaker_from_control ? PAGE_WIRELESS : PAGE_HOME;
            speaker_from_control = false;
            auto_opened_page = -1;
            music_last_command = NULL;
            redraw();
            return;
        }
        if (hit(x,y,MUSIC_PAIR_X,MUSIC_PAIR_Y,MUSIC_PAIR_W,MUSIC_PAIR_H)) {
            if (radios.music_mode) radio_music_stop(); else radio_music_pair();
            vinyl_spinning = false;
            radio_snapshot(&radios);
            music_last_command = NULL;
            redraw(); return;
        }
        for (size_t i = 0; i < sizeof(music_buttons) / sizeof(music_buttons[0]); ++i) {
            const music_button_t *b = &music_buttons[i];
            if (hit(x,y,b->x,b->y,b->w,b->h)) {
                bool sent = radio_music_send(b->usage);
                music_last_command = sent ? b->command : "NOT READY";
                if (sent && b->usage == RADIO_MEDIA_PLAY_PAUSE) {
                    vinyl_spinning = !vinyl_spinning;
                    vinyl_next_frame = esp_timer_get_time()+VINYL_FRAME_US;
                }
                redraw();
                return;
            }
        }
        return;
    }
    if (current_page >= 0) {
        if (hit(x,y,12,48,66,30)) {
            if (current_page == 1) {
                audio_stop();
                auto_mic_started = false;
            }
            current_page = PAGE_HOME; auto_opened_page = -1; redraw();
        } else if (current_page == 1 && hit(x,y,18,240,204,32)) {
            auto_mic_started = false; /* Manual control takes ownership. */
            if (audio_snapshot().running) audio_stop(); else audio_start();
            redraw();
        }
        else if (current_page == 0 && hit(x,y,18,240,204,32) && camera_link_capture())
            redraw();
        return;
    }
    /* The robot face handles its own long-press gesture in app_main(). */
}

static bool lcd_transfer_done(esp_lcd_panel_io_handle_t io,
                              esp_lcd_panel_io_event_data_t *event, void *ctx)
{
    (void)io; (void)event;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)ctx, &woken);
    return woken == pdTRUE;
}

static void lcd_init(void)
{
    lcd_done = xSemaphoreCreateBinary();
    configASSERT(lcd_done);
    gpio_config_t bl = {
        .pin_bit_mask = 1ULL << LCD_BL,
        .mode = GPIO_MODE_OUTPUT
    };
    ESP_ERROR_CHECK(gpio_config(&bl));
    ESP_ERROR_CHECK(gpio_set_level(LCD_BL, 0));

    spi_bus_config_t bus = {
        .mosi_io_num = LCD_MOSI, .miso_io_num = -1,
        .sclk_io_num = LCD_CLK, .quadwp_io_num = -1,
        .quadhd_io_num = -1, .max_transfer_sz = LCD_W * STRIP_H * 2
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = LCD_DC, .cs_gpio_num = LCD_CS,
        .pclk_hz = 20 * 1000 * 1000, .lcd_cmd_bits = 8,
        .lcd_param_bits = 8, .spi_mode = 0, .trans_queue_depth = 10
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(
        (esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &io));

    esp_lcd_panel_io_callbacks_t callbacks = { .on_color_trans_done = lcd_transfer_done };
    ESP_ERROR_CHECK(esp_lcd_panel_io_register_event_callbacks(io, &callbacks, lcd_done));

    esp_lcd_panel_dev_config_t cfg = {
        .reset_gpio_num = LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &cfg, &lcd));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(lcd));
    ESP_ERROR_CHECK(esp_lcd_panel_init(lcd));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(lcd, true));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(lcd, 0, 20));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(lcd, true));
}

/* One bounded local microphone probe per boot. Never probe in manual apps,
 * during camera activity, or when an explicit module ID is selected. */
static void stop_mic_probe(void)
{
    if (!mic_probe_active) return;
    audio_stop();
    mic_probe_active = false;
    face_dirty = true;
}

static bool direct_mic_tick(bool eligible, int64_t now)
{
    if (!eligible) {
        stop_mic_probe();
        return false;
    }
    if (!mic_probe_attempted) {
        if (audio_snapshot().running) return false;
        mic_probe_attempted = true;
        if (!audio_start()) return false;
        mic_probe_active = true;
        mic_probe_deadline = now + MIC_PROBE_US;
        mic_probe_revision = audio_snapshot().revision;
        mic_probe_hits = 0;
        face_dirty = true;
        ESP_LOGI(TAG, "Checking for INMP441 I2S signal (local meter only)");
    }
    if (!mic_probe_active) return false;
    audio_snapshot_t a = audio_snapshot();
    if (!a.running || a.error || now >= mic_probe_deadline) {
        stop_mic_probe();
        ESP_LOGI(TAG, "No confirmed microphone signal; use manual Audio or MCP ID");
        return false;
    }
    if (a.revision != mic_probe_revision) {
        mic_probe_revision = a.revision;
        if (mic_probe_sample(&mic_probe_hits, a.has_signal, a.dbfs)) {
            mic_probe_detected = true;
            stop_mic_probe();
            ESP_LOGI(TAG, "Microphone signal detected: %d dBFS", a.dbfs);
            return true;
        }
    }
    return false;
}

static bool target_present(module_id_t target, module_snapshot_t m, bool camera_online)
{
    /* No reliable disconnect signal for direct I2S: retain page until Back. */
    return target == UI_MIC_SIGNAL ? mic_probe_detected :
           connection_present(target, m, camera_online);
}

/* Actual bus readiness is independent of passive ID straps. */
static void auto_module_tick(bool pressed, int64_t now)
{
    module_snapshot_t detected = modules_snapshot();
    module = detected;
    bool camera_online = camera_link_online();
    module_id_t prior = reaction.pending;
    module_id_t event = connection_observe(&connections, detected, camera_online, now);
    bool bare_expander_page = current_page == 2 && auto_opened_page == 2 &&
                              opened_id == UI_EXPANDER;
    bool explicit_id = detected.expander_ready && detected.stable &&
                       recognized_module(detected.id);
    bool eligible = !pressed && !camera_online && !explicit_id &&
                    (current_page == PAGE_HOME || bare_expander_page) &&
                    (event == MODULE_NONE || event == UI_EXPANDER) &&
                    (reaction.pending == MODULE_NONE || reaction.pending == UI_EXPANDER);
    if (direct_mic_tick(eligible, now))
        event = UI_MIC_SIGNAL;
    if (auto_opened_page >= 0 && !target_present(opened_id, detected, camera_online)) {
        if (auto_mic_started || (current_page == 1 && opened_id == MODULE_MIC))
            audio_stop();
        auto_mic_started = false;
        if (current_page == auto_opened_page) {
            current_page = PAGE_HOME;
            face_dirty = true;
        }
        auto_opened_page = -1;
        opened_id = MODULE_NONE;
    }
    if (!target_present(reaction.pending, detected, camera_online))
        reaction.pending = MODULE_NONE;
    if (recognized_target(event)) {
        ESP_LOGI(TAG, "Detected connection: %s", target_name(event));
        /* If both boot together, the slower UART handshake can promote an
         * automatically opened bare-expander page to Camera. Never interrupt
         * a manually opened page, microphone, or wireless controls. */
        if ((event == MODULE_CAMERA || event == UI_MIC_SIGNAL) && current_page == 2 &&
            auto_opened_page == 2 && opened_id == UI_EXPANDER && !pressed) {
            current_page = PAGE_HOME;
            auto_opened_page = -1;
            opened_id = MODULE_NONE;
            face_dirty = true;
        }
        if (current_page == PAGE_HOME)
            reaction_begin(&reaction, event, now);
    }
    if (prior != reaction.pending) face_dirty = true;
    module_id_t id = reaction_dispatch(&reaction, current_page == PAGE_HOME, pressed, now);
    if (!recognized_target(id)) return;
    opened_id = id;
    if (id == UI_EXPANDER) current_page = 2;
    else if (id == UI_MIC_SIGNAL || id == MODULE_MIC) {
        current_page = 1;
        if (!audio_snapshot().running) auto_mic_started = audio_start();
        if (!audio_snapshot().running) ESP_LOGW(TAG, "Microphone did not start; check wiring");
    } else switch (id) {
    case MODULE_CAMERA: current_page = 0; break;
    case MODULE_AUDIO:
        current_page = PAGE_MUSIC;
        speaker_from_control = false;
        music_last_command = NULL;
        break;
    case MODULE_LED:
    case MODULE_BUTTON: current_page = 2; break;
    default: return;
    }
    auto_opened_page = current_page;
    ESP_LOGI(TAG, "Opening app for %s", target_name(id));
    redraw();
}

static void face_tick(int64_t now)
{
    if (now < expression_at || dizzy_until || recognized_target(reaction.pending)) return;
    if (face_expression != 0) {
        face_expression = 0;
        expression_at = now + 1800000 + face_random % 2400000;
    } else {
        face_random ^= face_random << 13;
        face_random ^= face_random >> 17;
        face_random ^= face_random << 5;
        /* Randomly choose one of the four idle faces, including Normal. */
        face_expression = face_random % 4;
        expression_at = now + (face_expression == FACE_SLEEPY ? 1100000 : 900000);
    }
    face_dirty = true;
}

void app_main(void)
{
    ESP_LOGI(TAG, "Starting MODULINK reactive UI v1.0");
    lcd_init();
    camera_link_init();
    radio_init();
    radio_snapshot(&radios);
    frame = heap_caps_malloc(LCD_W * LCD_H * sizeof(uint16_t),
                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    strip = heap_caps_malloc(LCD_W * STRIP_H * sizeof(uint16_t),
                             MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!frame || !strip) {
        ESP_LOGE(TAG, "Framebuffer allocation failed");
        return;
    }
    face_random ^= (unsigned)esp_timer_get_time();
    if (!face_random) face_random = 1;
    expression_at = esp_timer_get_time() + 2000000;
    redraw();
    ESP_ERROR_CHECK(gpio_set_level(LCD_BL, 1));
    ESP_LOGI(TAG, "Home displayed; initializing CST816T touch");
    esp_err_t touch_err = touch_init();
    if (touch_err != ESP_OK) {
        ESP_LOGE(TAG, "Touch initialization failed: %s", esp_err_to_name(touch_err));
        ESP_LOGW(TAG, "Display remains available; check touch wiring/pins");
        while (true) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGI(TAG, "CST816T detected on I2C address 0x15");
    imu_init();
    bool was_pressed = false;
    while (true) {
        int x = 0, y = 0;
        bool pressed = touch_read(&x, &y);
        int64_t now = esp_timer_get_time();
        /* Motion is processed before touch, including during a reported press. */
        imu_tick(now);
        bool touch_allowed = !dizzy_until && !shake_blocks_touch(&shake, now);
        /* Footer tap is an accessible fallback if the controller cannot report
         * a continuous hold. The gesture remains the main face interaction. */
        bool footer_tap = touch_allowed && !pressed && was_pressed && current_page == PAGE_HOME &&
                          !recognized_target(reaction.pending) &&
                          face_hold.down && !face_hold.cancelled && !face_hold.fired &&
                          face_hold.y >= 240 && now - face_hold.since < 600000;
        if (hold_update(&face_hold, current_page == PAGE_HOME && touch_allowed, pressed, x, y, now) || footer_tap) {
            reaction.pending = MODULE_NONE;
            current_page = PAGE_WIRELESS;
            ESP_LOGI(TAG, "Control centre opened");
            redraw();
        } else if (pressed && !was_pressed && current_page != PAGE_HOME) {
            handle_tap(x, y);
        }
        was_pressed = pressed;
        camera_link_tick();
        audio_tick();
        radio_tick();
        modules_poll();
        auto_module_tick(pressed, esp_timer_get_time());
        radio_snapshot(&radios);
        module = modules_snapshot();
        if (current_page == PAGE_HOME) {
            face_tick(esp_timer_get_time());
            if (face_dirty || module.revision != rendered_module_revision ||
                camera_link_revision() != rendered_camera_revision ||
                rendered_hold_progress != hold_progress()) {
                face_dirty = false;
                redraw();
            }
        } else if (current_page != PAGE_PASSWORD &&
            (radios.revision != rendered_revision ||
             ((current_page == 2 || current_page == PAGE_MUSIC || current_page == PAGE_DIAGNOSTICS) &&
               module.revision != rendered_module_revision) ||
             ((current_page == 0 || current_page == PAGE_DIAGNOSTICS) && camera_link_revision() != rendered_camera_revision) ||
             ((current_page == 1 || current_page == PAGE_DIAGNOSTICS) && audio_snapshot().revision != rendered_audio_revision))) redraw();
        vinyl_tick(esp_timer_get_time());
        vTaskDelay(pdMS_TO_TICKS(35));
    }
}

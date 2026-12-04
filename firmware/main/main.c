#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

/* Modulink v0.3: white-theme UI with polled CST816T touch.
 * Uses the existing lightweight framebuffer renderer; LVGL is a future milestone.
 * GPIO assignments and panel offset are retained from the v0.1 firmware.
 */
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
static int current_page = -1; /* -1 = home, 0..5 = app pages */
static const char *app_names[] = {
    "CAMERA", "AUDIO", "MODULES", "SENSORS", "WIRELESS", "SETTINGS"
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
    rect(x, y, w, h, C_BORDER);
    rect(x + 1, y + 1, w - 2, h - 2, C_PANEL);
}

static void app_tile(int x, int y, const char *label, const char *symbol)
{
    card(x, y, 104, 49);
    draw_text(x + 9, y + 8, symbol, 2, C_BLUE);
    draw_text(x + 9, y + 31, label, 1, C_DARK);
}

static void draw_home(void)
{
    rect(0, 0, LCD_W, LCD_H, C_BG);
    rect(0, 0, LCD_W, 4, C_BLUE);
    draw_text(12, 14, "MODULINK", 2, C_DARK);
    draw_text(169, 17, "V0.3", 1, C_MUTED);
    rect(12, 37, 216, 1, C_BORDER);

    draw_text(13, 49, "HOME", 2, C_DARK);
    draw_text(13, 71, "YOUR MODULAR DEVICE", 1, C_MUTED);

    app_tile(12, 91, "CAMERA", "C");
    app_tile(124, 91, "AUDIO", "A");
    app_tile(12, 146, "MODULES", "M");
    app_tile(124, 146, "SENSORS", "S");
    app_tile(12, 201, "WIRELESS", "W");
    app_tile(124, 201, "SETTINGS", "T");

    rect(12, 261, 216, 1, C_BORDER);
    center_text(267, "TAP AN APP TO OPEN", 1, C_GREEN);
}

static void flush_screen(void)
{
    for (int y = 0; y < LCD_H; y += STRIP_H) {
        memcpy(strip, &frame[y * LCD_W], LCD_W * STRIP_H * sizeof(uint16_t));
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(
            lcd, 0, y, LCD_W, y + STRIP_H, strip));
        /* The existing v0.1 driver uses a delay before reusing DMA memory.
         * Replace with an explicit transfer-complete callback during LVGL porting.
         */
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}


static void draw_page(int page)
{
    rect(0, 0, LCD_W, LCD_H, C_BG);
    rect(0, 0, LCD_W, 4, C_BLUE);
    draw_text(12, 14, "MODULINK", 2, C_DARK);
    draw_text(169, 17, "V0.3", 1, C_MUTED);
    rect(12, 37, 216, 1, C_BORDER);
    card(12, 48, 66, 30);
    draw_text(23, 59, "BACK", 1, C_BLUE);
    draw_text(12, 95, app_names[page], 2, C_DARK);
    rect(12, 123, 216, 1, C_BORDER);
    if (page == 5) {
        draw_text(12, 142, "DEVICE SETTINGS", 1, C_MUTED);
        card(12, 164, 216, 49);
        draw_text(22, 174, "MODULINK V0.3", 1, C_DARK);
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

static void handle_tap(int x, int y)
{
    ESP_LOGI(TAG, "Touch: x=%d y=%d page=%d", x, y, current_page);
    if (current_page >= 0) {
        if (x >= 12 && x < 78 && y >= 48 && y < 78) {
            current_page = -1;
            draw_home();
            flush_screen();
        }
        return;
    }
    if (x < 12 || x >= 228 || y < 91 || y >= 250) return;
    int col = x < 116 ? 0 : (x >= 124 ? 1 : -1);
    int row = y < 140 ? 0 : (y >= 146 && y < 195 ? 1 :
                           (y >= 201 && y < 250 ? 2 : -1));
    if (col < 0 || row < 0) return;
    current_page = row * 2 + col;
    draw_page(current_page);
    flush_screen();
}

static void lcd_init(void)
{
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

void app_main(void)
{
    ESP_LOGI(TAG, "Starting Modulink interactive touch UI v0.3");
    lcd_init();
    frame = heap_caps_malloc(LCD_W * LCD_H * sizeof(uint16_t),
                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    strip = heap_caps_malloc(LCD_W * STRIP_H * sizeof(uint16_t),
                             MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!frame || !strip) {
        ESP_LOGE(TAG, "Framebuffer allocation failed");
        return;
    }
    draw_home();
    flush_screen();
    ESP_ERROR_CHECK(gpio_set_level(LCD_BL, 1));
    ESP_LOGI(TAG, "Home displayed; initializing CST816T touch");
    esp_err_t touch_err = touch_init();
    if (touch_err != ESP_OK) {
        ESP_LOGE(TAG, "Touch initialization failed: %s", esp_err_to_name(touch_err));
        ESP_LOGW(TAG, "Display remains available; check touch wiring/pins");
        while (true) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGI(TAG, "CST816T detected on I2C address 0x15");
    bool was_pressed = false;
    while (true) {
        int x = 0, y = 0;
        bool pressed = touch_read(&x, &y);
        if (pressed && !was_pressed) handle_tap(x, y);
        was_pressed = pressed;
        vTaskDelay(pdMS_TO_TICKS(35));
    }
}

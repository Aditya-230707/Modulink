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
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

/* Modulink v0.2: white-theme UI foundation.
 * Display-only until CST816T touch and LVGL are integrated.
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
    draw_text(169, 17, "V0.2", 1, C_MUTED);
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
    center_text(267, "UI PREVIEW", 1, C_GREEN);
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
    ESP_LOGI(TAG, "Starting Modulink white UI preview v0.2");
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
    ESP_LOGI(TAG, "White UI preview displayed (touch not yet implemented)");
    while (true) vTaskDelay(pdMS_TO_TICKS(1000));
}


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

#define LCD_W 240
#define LCD_H 280

#define LCD_MOSI 7
#define LCD_CLK  6
#define LCD_CS   5
#define LCD_DC   4
#define LCD_RST  8
#define LCD_BL   15

#define STRIP_H 20

#define BG     0xFFFF  // White background
#define PANEL  0xE71C  // Light gray panel
#define CYAN   0x249F  // Blue accent
#define GREEN  0x0540  // Dark green
#define WHITE  0x0000  // Black text
#define GRAY   0x4208  // Dark gray text

static const char *TAG = "MODULINK";

static esp_lcd_panel_handle_t lcd;
static uint16_t *frame;
static uint16_t *strip;

// Convert RGB565 into SPI byte order.
static uint16_t swap16(uint16_t c)
{
    return (uint16_t)((c << 8) | (c >> 8));
}

// Set one pixel in the framebuffer.
static void pixel(int x, int y, uint16_t color)
{
    if (x < 0 || x >= LCD_W ||
        y < 0 || y >= LCD_H) return;

    frame[y * LCD_W + x] = swap16(color);
}

// Draw a filled rectangle.
static void rect(int x, int y, int w, int h,
                 uint16_t color)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            pixel(i, j, color);
}

// Small 5x7 bitmap font.
// Each byte represents one row.
static const uint8_t *glyph(char c)
{
    static const uint8_t blank[7] =
        {0,0,0,0,0,0,0};

    static const uint8_t letters[][7] = {
        {14,17,17,31,17,17,17}, // A
        {30,17,17,30,17,17,30}, // B
        {14,17,16,16,16,17,14}, // C
        {30,17,17,17,17,17,30}, // D
        {31,16,16,30,16,16,31}, // E
        {31,16,16,30,16,16,16}, // F
        {14,17,16,23,17,17,14}, // G
        {17,17,17,31,17,17,17}, // H
        {31,4,4,4,4,4,31},      // I
        {7,2,2,2,18,18,12},    // J
        {17,18,20,24,20,18,17},// K
        {16,16,16,16,16,16,31},// L
        {17,27,21,21,17,17,17},// M
        {17,25,21,19,17,17,17},// N
        {14,17,17,17,17,17,14},// O
        {30,17,17,30,16,16,16},// P
        {14,17,17,17,21,18,13},// Q
        {30,17,17,30,20,18,17},// R
        {15,16,16,14,1,1,30},  // S
        {31,4,4,4,4,4,4},      // T
        {17,17,17,17,17,17,14},// U
        {17,17,17,17,17,10,4}, // V
        {17,17,17,21,21,21,10},// W
        {17,17,10,4,10,17,17}, // X
        {17,17,10,4,4,4,4},    // Y
        {31,1,2,4,8,16,31}    // Z
    };

    static const uint8_t digits[][7] = {
        {14,17,19,21,25,17,14},
        {4,12,4,4,4,4,14},
        {14,17,1,2,4,8,31},
        {30,1,1,14,1,1,30},
        {2,6,10,18,31,2,2},
        {31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14},
        {31,1,2,4,8,8,8},
        {14,17,17,14,17,17,14},
        {14,17,17,15,1,1,14}
    };

    static const uint8_t dot[7] =
        {0,0,0,0,0,12,12};

    if (c >= 'A' && c <= 'Z')
        return letters[c - 'A'];

    if (c >= '0' && c <= '9')
        return digits[c - '0'];

    if (c == '.') return dot;

    return blank;
}

// Draw text using the bitmap font.
static void draw_text(int x, int y,
                      const char *text,
                      int scale, uint16_t color)
{
    while (*text)
    {
        const uint8_t *g = glyph(*text);

        for (int row = 0; row < 7; row++)
        {
            for (int col = 0; col < 5; col++)
            {
                if (g[row] & (1 << (4 - col)))
                {
                    rect(x + col * scale,
                         y + row * scale,
                         scale, scale, color);
                }
            }
        }

        x += 6 * scale;
        text++;
    }
}

// Draw a line of text centered on screen.
static void center_text(int y, const char *text,
                        int scale, uint16_t color)
{
    int width = (int)strlen(text) * 6 * scale;
    draw_text((LCD_W - width) / 2,
              y, text, scale, color);
}

// Transfer the framebuffer to the LCD.
static void flush_screen(void)
{
    for (int y = 0; y < LCD_H; y += STRIP_H)
    {
        memcpy(strip,
               &frame[y * LCD_W],
               LCD_W * STRIP_H * sizeof(uint16_t));

        ESP_ERROR_CHECK(
            esp_lcd_panel_draw_bitmap(
                lcd, 0, y,
                LCD_W, y + STRIP_H, strip
            )
        );

        // Allow the queued SPI DMA transfer
        // to finish before reusing strip.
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
        .mosi_io_num = LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = LCD_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_W * STRIP_H * 2
    };

    ESP_ERROR_CHECK(
        spi_bus_initialize(SPI2_HOST, &bus,
                           SPI_DMA_CH_AUTO)
    );

    esp_lcd_panel_io_handle_t io;

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = LCD_DC,
        .cs_gpio_num = LCD_CS,
        .pclk_hz = 20 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10
    };

    ESP_ERROR_CHECK(
        esp_lcd_new_panel_io_spi(
            (esp_lcd_spi_bus_handle_t)SPI2_HOST,
            &io_cfg, &io)
    );

    esp_lcd_panel_dev_config_t cfg = {
        .reset_gpio_num = LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16
    };

    ESP_ERROR_CHECK(
        esp_lcd_new_panel_st7789(io, &cfg, &lcd)
    );

    ESP_ERROR_CHECK(esp_lcd_panel_reset(lcd));
    ESP_ERROR_CHECK(esp_lcd_panel_init(lcd));

    // Verified settings from our color test.
    ESP_ERROR_CHECK(
        esp_lcd_panel_invert_color(lcd, true)
    );

    ESP_ERROR_CHECK(
        esp_lcd_panel_set_gap(lcd, 0, 20)
    );

    ESP_ERROR_CHECK(
        esp_lcd_panel_disp_on_off(lcd, true)
    );

    ESP_LOGI(TAG, "LCD initialized");
}

void app_main(void)
{
    ESP_LOGI(TAG, "Starting MODULINK UI");

    lcd_init();

    // Full framebuffer in PSRAM.
    frame = heap_caps_malloc(
        LCD_W * LCD_H * sizeof(uint16_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );

    // Small DMA-capable transfer buffer.
    strip = heap_caps_malloc(
        LCD_W * STRIP_H * sizeof(uint16_t),
        MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL
    );

    if (!frame || !strip)
    {
        ESP_LOGE(TAG, "Display buffer allocation failed");
        return;
    }

    // Background
    rect(0, 0, LCD_W, LCD_H, BG);

    // Header
    rect(12, 12, 216, 3, CYAN);
    center_text(29, "MODULINK", 3, WHITE);
    center_text(63, "EMBEDDED PLATFORM", 1, CYAN);

    // Status card
    rect(12, 92, 216, 90, PANEL);
    rect(12, 92, 216, 3, CYAN);

    center_text(110, "SYSTEM STATUS", 2, WHITE);
    center_text(145, "READY", 2, GREEN);

    // Footer
    rect(12, 211, 216, 2, CYAN);
    center_text(230, "ESP32 S3 ACTIVE", 1, GRAY);
    center_text(252, "VERSION 0.1", 1, WHITE);

    flush_screen();

    // Backlight on
    ESP_ERROR_CHECK(gpio_set_level(LCD_BL, 1));

    ESP_LOGI(TAG, "MODULINK UI displayed");

    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

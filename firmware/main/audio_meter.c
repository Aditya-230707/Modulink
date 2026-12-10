#include "audio_meter.h"
#include <math.h>
#include <stddef.h>
#include "driver/i2s_std.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"

#define MIC_BCLK GPIO_NUM_17
#define MIC_WS GPIO_NUM_18
#define MIC_SD GPIO_NUM_2
#define SAMPLE_RATE 16000
#define FRAME_COUNT 1024
#define UPDATE_US 150000
#define WARMUP_US 400000
#define NO_DATA_US 1000000

static const char *TAG = "MODULINK_AUDIO";
static i2s_chan_handle_t rx;
static audio_snapshot_t state = { .dbfs = -90 };
static int32_t samples[FRAME_COUNT * 2];
static int64_t ready_at, last_rx, next_update, next_log;
static uint64_t sum_sq;
static int64_t sum;
static unsigned count;

static void clear_stats(void)
{
    sum_sq = 0;
    sum = 0;
    count = 0;
}

static void release_channel(void)
{
    if (!rx) return;
    if (state.running) {
        esp_err_t err = i2s_channel_disable(rx);
        if (err != ESP_OK) ESP_LOGW(TAG, "Disable: %s", esp_err_to_name(err));
    }
    esp_err_t err = i2s_del_channel(rx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Delete: %s", esp_err_to_name(err));
        return;
    }
    rx = NULL;
    gpio_reset_pin(MIC_BCLK);
    gpio_reset_pin(MIC_WS);
    gpio_reset_pin(MIC_SD);
}

static bool fail(esp_err_t err)
{
    ESP_LOGE(TAG, "I2S error: %s", esp_err_to_name(err));
    release_channel();
    state.running = false;
    state.has_signal = false;
    state.error = true;
    state.level = 0;
    state.dbfs = -90;
    state.revision++;
    clear_stats();
    return false;
}

bool audio_start(void)
{
    if (state.running) return true;
    if (rx) return fail(ESP_ERR_INVALID_STATE);
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    channel.dma_desc_num = 6;
    channel.dma_frame_num = 256;
    esp_err_t err = i2s_new_channel(&channel, NULL, &rx);
    if (err != ESP_OK) return fail(err);
    /* INMP441: Philips I2S, 24 meaningful bits in each 32-bit slot.
       Stereo clocks guarantee 64 BCLK cycles per WS period.
       L/R grounded selects the left slot; ignore the right slot. */
    i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = MIC_BCLK,
            .ws = MIC_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = MIC_SD,
        },
    };
    err = i2s_channel_init_std_mode(rx, &config);
    if (err != ESP_OK) return fail(err);
    /* A 100k external SD pulldown is recommended by the mic datasheet.
       Internal pulldown also keeps an unconnected bench input low. */
    err = gpio_pulldown_en(MIC_SD);
    if (err != ESP_OK) return fail(err);
    err = i2s_channel_enable(rx);
    if (err != ESP_OK) return fail(err);

    int64_t now = esp_timer_get_time();
    ready_at = now + WARMUP_US;
    last_rx = now;
    next_update = ready_at;
    next_log = ready_at;
    clear_stats();
    state.running = true;
    state.error = false;
    state.has_signal = false;
    state.level = 0;
    state.dbfs = -90;
    state.revision++;
    ESP_LOGI(TAG, "I2S meter started: BCLK=17 WS=18 SD=2, 16000 Hz, left slot");
    return true;
}

void audio_stop(void)
{
    if (!state.running && !rx && !state.error) return;
    release_channel();
    state.running = false;
    state.error = rx != NULL;
    state.has_signal = false;
    state.level = 0;
    state.dbfs = -90;
    state.revision++;
    clear_stats();
    /* Remove the transient DMA-read copy; no audio clips are kept. */
    for (unsigned i = 0; i < FRAME_COUNT * 2; ++i) samples[i] = 0;
    ESP_LOGI(TAG, "I2S meter stopped");
}

void audio_tick(void)
{
    if (!state.running) return;
    /* The UI owns this channel. Zero timeout keeps the touch loop responsive.
       Partial reads on timeout are valid; process complete stereo frames. */
    size_t bytes = 0;
    esp_err_t err = i2s_channel_read(rx, samples, sizeof(samples), &bytes, 0);
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT) { fail(err); return; }
    int64_t now = esp_timer_get_time();
    unsigned frames = bytes / (2 * sizeof(int32_t));
    if (frames) last_rx = now;
    if (now - last_rx > NO_DATA_US) { fail(ESP_ERR_TIMEOUT); return; }
    if (now < ready_at) return;
    for (unsigned i = 0; i < frames; ++i) {
        int32_t v = samples[2 * i] >> 8;
        sum += v;
        sum_sq += (uint64_t)((int64_t)v * v);
        count++;
    }
    if (now < next_update || count == 0) return;
    /* DC-removed RMS relative to signed 24-bit full scale, not acoustic dB SPL. */
    double mean = (double)sum / count;
    double variance = (double)sum_sq / count - mean * mean;
    int db = -90;
    if (variance > 0.0) {
        double relative = sqrt(variance) / 8388608.0;
        db = (int)lround(20.0 * log10(relative));
        if (db < -90) db = -90;
        if (db > 0) db = 0;
    }
    state.has_signal = variance > 0.0;
    state.dbfs = db;
    state.level = db <= -60 ? 0 : (unsigned)((db + 60) * 100 / 60);
    state.revision++;
    clear_stats();
    next_update = now + UPDATE_US;
    if (now >= next_log) {
        ESP_LOGI(TAG, "Meter: %d dBFS, level=%u%%, varying samples=%s",
                 db, state.level, state.has_signal ? "yes" : "no");
        next_log = now + 1000000;
    }
}

audio_snapshot_t audio_snapshot(void) { return state; }

#include "modules.h"
#include "driver/i2c.h"
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "esp_timer.h"

#define PORT I2C_NUM_0
#define MCP_ADDR 0x20
/* MCP23017 BANK=0 register map (power-on reset default). */
#define IODIRA 0x00
#define IODIRB 0x01
#define IPOLA 0x02
#define IPOLB 0x03
#define GPPUA 0x0C
#define GPPUB 0x0D
#define GPIOA 0x12
#define GPIOB 0x13
#define OLATB 0x15
#define ID_MASK 0x07
#define LED_MASK 0x01
#define BUTTON_MASK 0x02

static module_snapshot_t state = { .id = MODULE_NONE };
static int64_t next_poll;
static uint8_t candidate = 0xff, samples;
static const char *TAG = "MODULINK_MODULES";

static bool write_reg(uint8_t reg, uint8_t value)
{
    uint8_t data[] = {reg, value};
    return i2c_master_write_to_device(PORT, MCP_ADDR, data, sizeof(data),
                                      pdMS_TO_TICKS(20)) == ESP_OK;
}
static bool read_reg(uint8_t reg, uint8_t *value)
{
    return i2c_master_write_read_device(PORT, MCP_ADDR, &reg, 1, value, 1,
                                        pdMS_TO_TICKS(20)) == ESP_OK;
}

/* All connector signals start as inputs; never drive the passive ID pins. */
static bool configure(void)
{
    return write_reg(IODIRB, 0xff) && write_reg(IODIRA, 0xff) &&
           write_reg(IPOLA, 0) && write_reg(IPOLB, 0) &&
           write_reg(OLATB, 0) && write_reg(GPPUA, ID_MASK) &&
           write_reg(GPPUB, BUTTON_MASK);
}

const char *modules_name(module_id_t id)
{
    switch (id) {
        case MODULE_CAMERA: return "CAMERA";
        case MODULE_AUDIO: return "AUDIO";
        case MODULE_MIC: return "MICROPHONE";
        case MODULE_LED: return "LED DEMO";
        case MODULE_BUTTON: return "BUTTON DEMO";
        case MODULE_NONE: return "NO MODULE";
        default: return "UNKNOWN MODULE";
    }
}

static void unavailable(void)
{
    if (state.expander_ready) {
        /* Best effort: an unplugged/unresponsive expander cannot be controlled. */
        write_reg(IODIRB, 0xff);
        write_reg(OLATB, 0);
        state.revision++;
        ESP_LOGW(TAG, "Expander communication lost");
    }
    state.expander_ready = false;
    state.stable = false;
    state.id = MODULE_NONE;
    state.led_on = false;
    state.button_pressed = false;
    candidate = 0xff;
    samples = 0;
}

static module_id_t decode(uint8_t raw)
{
    switch (raw) {
        case 1: return MODULE_CAMERA;
        case 2: return MODULE_AUDIO;
        case 3: return MODULE_MIC;
        case 4: return MODULE_LED;
        case 5: return MODULE_BUTTON;
        case 7: return MODULE_NONE;
        default: return MODULE_UNKNOWN;
    }
}

void modules_poll(void)
{
    int64_t now = esp_timer_get_time();
    if (now < next_poll) return;
    next_poll = now + 250000;
    uint8_t raw;
    if (!state.expander_ready) {
        /* Read first: no bus-wide probing or writes to other I2C peripherals. */
        if (!read_reg(IODIRA, &raw) || !configure()) return;
        state.expander_ready = true;
        state.revision++;
        ESP_LOGI(TAG, "MCP23017 ready at 0x20");
    }
    if (!read_reg(GPIOA, &raw)) { unavailable(); return; }
    raw &= ID_MASK;
    if (candidate != raw) {
        candidate = raw;
        samples = 1;
        // Disarm output immediately on a changed ID; wait for three samples
        // before accepting a new module.
        if (!write_reg(IODIRB, 0xff) || !write_reg(OLATB, 0)) {
            unavailable(); return;
        }
        state.stable = false;
        state.led_on = false;
        state.button_pressed = false;
        state.revision++;
    } else if (samples < 3) {
        samples++;
    }
    if (samples < 3) return;
    if (!state.stable) {
        module_id_t id = decode(raw);
        // Only the explicitly defined LED demo owns GPB0 as an output.
        if (id == MODULE_LED && !write_reg(IODIRB, 0xfe)) {
            unavailable(); return;
        }
        state.id = id;
        state.stable = true;
        state.revision++;
        ESP_LOGI(TAG, "Module ID %u: %s", (unsigned)raw, modules_name(id));
    }
    if (state.id == MODULE_BUTTON) {
        uint8_t pins;
        if (!read_reg(GPIOB, &pins)) { unavailable(); return; }
        bool pressed = !(pins & BUTTON_MASK);
        if (pressed != state.button_pressed) {
            state.button_pressed = pressed;
            state.revision++;
        }
    }
}

bool modules_toggle_led(void)
{
    uint8_t raw;
    if (!state.expander_ready || !state.stable || state.id != MODULE_LED) return false;
    // Recheck the physical ID at the time of the command.
    if (!read_reg(GPIOA, &raw)) { unavailable(); return false; }
    if ((raw & ID_MASK) != MODULE_LED) {
        if (!write_reg(IODIRB, 0xff) || !write_reg(OLATB, 0)) {
            unavailable(); return false;
        }
        state.stable = false;
        state.led_on = false;
        candidate = 0xff;
        samples = 0;
        state.revision++;
        return false;
    }
    bool on = !state.led_on;
    if (!write_reg(OLATB, on ? LED_MASK : 0)) { unavailable(); return false; }
    state.led_on = on;
    state.revision++;
    return true;
}

module_snapshot_t modules_snapshot(void) { return state; }

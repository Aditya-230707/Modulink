#pragma once
#include <stdbool.h>
#include <stdint.h>

/* One module at a time; passive ID straps connect to GND only. */
typedef enum {
    MODULE_CAMERA = 1, MODULE_AUDIO = 2, MODULE_MIC = 3,
    MODULE_LED = 4, MODULE_BUTTON = 5, MODULE_NONE = 7,
    MODULE_UNKNOWN = 8
} module_id_t;

typedef struct {
    bool expander_ready;
    bool stable;
    bool led_on;
    bool button_pressed;
    module_id_t id;
    unsigned revision;
} module_snapshot_t;

/* All calls run in the UI task; the existing touch I2C bus is reused. */
void modules_poll(void);
bool modules_toggle_led(void);
module_snapshot_t modules_snapshot(void);
const char *modules_name(module_id_t id);

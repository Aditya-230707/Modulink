#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    CAMERA_LINK_DISABLED,
    CAMERA_LINK_UART_ERROR,
    CAMERA_LINK_WAITING,
    CAMERA_LINK_READY,
    CAMERA_LINK_SENSOR_ERROR,
    CAMERA_LINK_CAPTURING,
    CAMERA_LINK_RECEIVING,
    CAMERA_LINK_PHOTO_READY,
    CAMERA_LINK_CAPTURE_ERROR,
} camera_link_state_t;

/* Call from the controller UI task. Polling does not wait for a reply. */
void camera_link_init(void);
void camera_link_tick(void);
camera_link_state_t camera_link_state(void);

/* All calls are owned by the UI task. Photo pointer is valid until next capture. */
/* True also during capture/transfer; cleared on handshake loss or sensor error. */
bool camera_link_online(void);
bool camera_link_can_capture(void);
bool camera_link_capture(void);
unsigned camera_link_revision(void);
const uint16_t *camera_link_photo(unsigned *width, unsigned *height);
unsigned camera_link_progress(void);

#pragma once

typedef enum {
    CAMERA_LINK_DISABLED,
    CAMERA_LINK_UART_ERROR,
    CAMERA_LINK_WAITING,
    CAMERA_LINK_READY,
    CAMERA_LINK_SENSOR_ERROR,
} camera_link_state_t;

/* Call from the controller UI task. Polling does not wait for a reply. */
void camera_link_init(void);
void camera_link_tick(void);
camera_link_state_t camera_link_state(void);

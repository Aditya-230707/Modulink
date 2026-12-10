#pragma once

/*
 * MODULINK ESP32-CAM companion board.
 *
 * The supplied module photo shows the common ESP32-CAM 16-pin header layout
 * and is paired with an ESP32-CAM-MB V1.0 programmer. This is configured as
 * the AI-Thinker-compatible ESP32-CAM pin map.
 *
 * Verify the board revision and sensor PID in the serial log on first boot.
 * If the camera board is a different ESP32-CAM variant, do not reuse this map.
 */

/* Camera power/control */
#define CAM_PIN_PWDN   32
#define CAM_PIN_RESET  -1

/* Camera clock and SCCB/I2C control */
#define CAM_PIN_XCLK    0
#define CAM_PIN_SIOD   26
#define CAM_PIN_SIOC   27

/* Camera parallel data bus: D0=Y2 through D7=Y9 */
#define CAM_PIN_D0      5
#define CAM_PIN_D1     18
#define CAM_PIN_D2     19
#define CAM_PIN_D3     21
#define CAM_PIN_D4     36
#define CAM_PIN_D5     39
#define CAM_PIN_D6     34
#define CAM_PIN_D7     35

#define CAM_PIN_VSYNC  25
#define CAM_PIN_HREF   23
#define CAM_PIN_PCLK   22

/* On-board white flash LED is commonly GPIO4; not enabled in the test. */
#define CAM_PIN_FLASH   4

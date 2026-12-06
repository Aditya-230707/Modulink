#pragma once

/*
 * RHYX M21-45 sensor module: commonly identified as GC2145-family.
 *
 * IMPORTANT: the sensor marking does not determine the ESP32-CAM board's GPIO
 * map. Fill these definitions from the exact board revision/schematic, then
 * change MODULINK_CAMERA_PINMAP_CONFIRMED to 1.
 */
#define MODULINK_CAMERA_PINMAP_CONFIRMED 0

#if !MODULINK_CAMERA_PINMAP_CONFIRMED
#error "Confirm the ESP32-CAM board revision and enter its camera GPIO map before building or flashing."
#endif

/* Required definitions to add after confirming the board:
 * CAM_PIN_PWDN, CAM_PIN_RESET,
 * CAM_PIN_XCLK, CAM_PIN_SIOD, CAM_PIN_SIOC,
 * CAM_PIN_D0 ... CAM_PIN_D7,
 * CAM_PIN_VSYNC, CAM_PIN_HREF, CAM_PIN_PCLK.
 */

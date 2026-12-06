# ESP32-CAM companion firmware (development)

This directory is a **separate ESP-IDF application** for the ESP32-CAM companion board. It is not part of `firmware/`, which targets the Waveshare ESP32-S3-Touch-LCD-1.69 MODULINK controller.

## Why this is separate

The two boards are separate processors with different GPIO maps and build targets. The Waveshare application remains the primary MODULINK UI. The ESP32-CAM runs the sensor driver and eventually sends camera results to the Waveshare over UART.

## Current status

This scaffold deliberately does not contain a board-specific camera pin map. The supplied board photograph does not make the ESP32 chip variant, camera sensor part number, or exact board pinout readable. Do not flash a generic ESP32-CAM pin map until these are confirmed.

## Required hardware identification

Before enabling camera capture, record:

- ESP chip marking / target (for example, ESP32 or ESP32-S3)
- ESP32-CAM board vendor and exact model/revision
- Camera sensor marking (for example, OV2640 only if printed/verified)
- Camera connector orientation and board pin map
- UART pins available on this board

The ESP-IDF component is Espressif's `esp32-camera`. Its supported sensors and board-specific pin examples are documented in that component's README: https://github.com/espressif/esp32-camera

## Build environment

Use the installed ESP-IDF 5.5.6 environment in VS Code.

Once the chip target is identified:

```powershell
cd camera
idf.py set-target <confirmed-target>
idf.py build
```

Do not run `idf.py flash` until `main/camera_board_pins.h` has been completed for the actual board and sensor.

## Planned stages

1. Identify chip, camera sensor, and pin map.
2. Configure the ESP-IDF `esp32-camera` component and PSRAM setting if the board has PSRAM.
3. Initialise the sensor and capture one JPEG locally.
4. Verify capture size and stability over repeated captures.
5. Add a framed UART protocol (command, length, payload, checksum) to send JPEG frames to the Waveshare.
6. Integrate the UART receiver and camera screen in the Waveshare `firmware/` project only after standalone camera tests pass.

## UART integration principle

UART TX and RX are crossed, grounds are common, and signal levels must be compatible 3.3 V logic. Power the camera board from a supply appropriate for its own board design; do not assume the Waveshare 3.3 V rail can power it. Determine pin assignments and supply requirements from the exact board documentation before wiring.

## Safety

Disconnect power before changing camera, UART, or supply wiring. Never connect a 5 V UART signal to an ESP32 GPIO. Do not assume a camera sensor is OV2640 from connector shape alone.

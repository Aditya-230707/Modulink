# ESP32-CAM companion firmware (RHYX M21-45)

This directory is a **separate ESP-IDF application** for the ESP32-CAM companion board. It is independent of `firmware/`, which targets the Waveshare ESP32-S3-Touch-LCD-1.69 MODULINK controller.

## Sensor format: important

The camera module is marked **RHYX M21-45**. A community reference associates this module with the GC2145-family sensor and provides a working AI-Thinker ESP32-CAM pin map. Treat this as a likely identification rather than a verified silicon ID. The test firmware logs the sensor PID after probe; confirm it reports 0x2145 before relying on the GC2145 configuration.

Espressif's current `espressif/esp32-camera` driver includes GC2145 support. Its sensor table lists GC2145 output formats as YUV/YCbCr422, RAW Bayer and RGB565; it does **not** list native JPEG compression. Therefore:

- Configure the sensor for `PIXFORMAT_RGB565`, not `PIXFORMAT_JPEG`.
- Start at QVGA (320x240) with one frame buffer.
- Convert a captured RGB565 frame to JPEG in software with `frame2jpg()` only when a compressed image is required.
- Do not use a stock OV2640 camera example unchanged. A JPEG-native configuration can fail with `ESP_ERR_NOT_SUPPORTED`.

References:
- Espressif camera driver sensor support and output formats: https://github.com/espressif/esp32-camera
- RHYX M21-45 / GC2145 setup notes: https://www.donskytech.com/getting-started-with-esp32-cam-ch340-with-ov2640-and-gc2145-or-rhyx-m21-45-camera/

## Board identification still required

The sensor marking does **not** identify the ESP32-CAM board's GPIO map or SoC target. The currently supplied front-side photo does not show the rear chip marking or enough pin labels to prove the board revision.

Before building/flashing, confirm:

- ESP chip marking and IDF target (ESP32 vs ESP32-S3, etc.)
- ESP32-CAM board vendor/model/revision
- Camera signal pin mapping for that exact board
- Whether PSRAM is fitted, and its mode/frequency
- UART pins available for later link to the Waveshare

Do not copy a generic AI-Thinker pin map until the board is verified to use that exact wiring.

## ESP-IDF 5.5.6 setup

The component manifest pins Espressif's `esp32-camera` component to version 2.2.0, which includes the GC2145 sensor support used by this project. Use the installed ESP-IDF 5.5.6 environment in VS Code.

Using the current AI-Thinker-compatible configuration, start in the ESP-IDF 5.5.6 terminal:

```powershell
cd camera
idf.py set-target esp32
idf.py menuconfig
idf.py build
```

In menuconfig, enable/configure **4 MB Quad PSRAM** only if the camera board's memory chip/specification confirms it is fitted. The application falls back to QQVGA in internal RAM when PSRAM is not initialised. Flash only this ESP32-CAM project to the camera board, not to the Waveshare.

## Current test firmware

Once the pin-map guard is removed by entering confirmed values, the app:

1. Initialises the camera using RGB565 (never native JPEG for RHYX M21-45 / GC2145).
2. Uses QVGA and PSRAM when detected; otherwise it falls back to QQVGA and internal DRAM.
3. Captures a frame and logs its dimensions and byte count.
4. Converts the RGB565 frame to JPEG in software and logs the resulting JPEG length.
5. Repeats a few still captures to check stability.

Keep Wi-Fi disabled during this first bring-up. Raw RGB capture has higher memory/bus load than JPEG and Espressif warns that RGB/YUV capture is particularly demanding when Wi-Fi is active. The camera project defaults to the legacy SCCB I2C backend at 100 kHz for the ESP-IDF 5.5.6 bring-up test. This is a diagnostic workaround for SCCB write timeouts seen with the newer I2C backend; it does not change the camera GPIO map.

## Planned MODULINK integration

After standalone capture is verified:

1. Add a framed UART protocol (command, length, payload, checksum) to send the software-compressed JPEG bytes to the Waveshare.
2. Use crossed TX/RX, shared ground and 3.3 V UART logic; confirm the actual pins first.
3. Power the camera board from an appropriate supply for its board design. Do not assume the Waveshare 3.3 V rail can power it.
4. Add the UART receiver and camera display to the Waveshare `firmware/` project only after the standalone test is stable.

## Safety

Disconnect power before changing camera, UART, or supply wiring. Never connect a 5 V UART signal to an ESP32 GPIO. Do not hot-plug the camera ribbon.

# ESP32-CAM companion firmware (RHYX M21-45)

This directory is a **separate ESP-IDF application** for the ESP32-CAM companion board. It is independent of `firmware/`, which targets the Waveshare ESP32-S3-Touch-LCD-1.69 MODULINK controller.

## Sensor format: important

The camera module is marked **RHYX M21-45**. A community reference associates this module with the GC2145-family sensor and provides a working AI-Thinker ESP32-CAM pin map. The prototype serial log confirmed PID 0x2145. Other board revisions still require verification. The test firmware logs the sensor PID after probe; confirm it reports 0x2145 before relying on the GC2145 configuration.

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

In menuconfig, enable/configure external Quad PSRAM only if the camera board's memory chip/specification confirms it is fitted. The application falls back to QQVGA in internal RAM when PSRAM is not initialised. Flash only this ESP32-CAM project to the camera board, not to the Waveshare.

## Current test firmware

With the verified prototype pin map, the app:

1. Initialises the camera using RGB565 (never native JPEG for RHYX M21-45 / GC2145).
2. Uses QVGA and PSRAM when detected; otherwise it falls back to QQVGA and internal DRAM.
3. Captures a frame and logs its dimensions and byte count.
4. Converts the RGB565 frame to JPEG in software and logs the resulting JPEG length.
5. Repeats a few still captures to check stability.

Keep Wi-Fi disabled during this first bring-up. Raw RGB capture has higher memory/bus load than JPEG and Espressif warns that RGB/YUV capture is particularly demanding when Wi-Fi is active. The camera project defaults to the legacy SCCB I2C backend at 100 kHz for the ESP-IDF 5.5.6 bring-up test. This is a diagnostic workaround for SCCB write timeouts seen with the newer I2C backend; it does not change the camera GPIO map.

## Prototype hardware results and JPEG export

On the tested ESP32-D0WD-V3, ESP-IDF 5.5.6 reported 4 MB flash and 8 MB physical PSRAM (4 MB mapped), with a passing PSRAM test. Reducing XCLK from 20 MHz to 10 MHz allowed GC2145 initialization and three QVGA RGB565 captures with successful JPEG conversion. The user confirmed that all three received JPEGs were visible after disabling DTR/RTS before opening COM8. Standalone capture and serial export passed on the prototype; board-to-board UART remains untested.

From the camera directory, retain the working local sdkconfig (4 MB flash, PSRAM enabled at 40 MHz). Do not reset the target again if already configured.

```powershell
idf.py build
idf.py -p COM8 -b 115200 flash
python tools/receive_image.py --port COM8
```

Close any serial monitor before opening the receiver. Press RESET after the receiver connects. Point the camera at a well-lit object you own. Three JPEGs are saved locally under tools/captures/; inspect them for image quality. The diagnostic transfer uses bounded Base64 chunks over the console, not the future binary board-to-board UART protocol. JPEG framing and length are checked, but visual inspection is still required. Do not commit captured images.

## Stage 2: MODULINK UART handshake (no SD card)

This stage verifies both UART directions before adding JPEG transport. The camera
keeps its existing three-image USB diagnostic and starts listening on UART1
after that test finishes (or reports a sensor error if initialization fails).

| Waveshare controller | ESP32-CAM companion |
| --- | --- |
| GND | GND |
| TX / GPIO43 | IO14 / RX |
| RX / GPIO44 | IO13 / TX |

These are 3.3 V logic signals. Use separate USB power for the two boards,
do not join their power rails, and leave the existing MCP23017 wiring alone.
GPIO13/14 are shared with the ESP32-CAM SD interface; do not insert/use an SD
card. Disconnect both USB cables and any battery/supply before changing wiring.
Verify labels and continuity and test with removable connections first.

1. In the controller project, run `idf.py menuconfig`. Under Component config >
   ESP System Settings > Channel for console output, choose USB Serial/JTAG
   Controller. Save. Existing sdkconfig files are not overwritten by the new
   default. The controller deliberately disables the link if a UART console
   remains selected. Keep all other settings unchanged.
2. Build/flash the camera project to its own port (COM8 on the prototype),
   and the `firmware/` project to the separate Waveshare USB COM port. Do not
   reset the IDF targets or erase flash.
3. With power disconnected, connect the three verified signals. Restore power,
   open the CAMERA tile, and allow time for the camera's boot diagnostic.
4. The controller sends `MODULINK_HELLO` once per second at 115200 baud,
   8N1. The companion replies `CAMERA_READY` or `CAMERA_ERROR`.
   The tile displays CONNECTED, SENSOR ERROR, WAITING FOR CAMERA, or a
   configuration/driver error. Losing replies for three seconds clears the
   connected state. This confirms communication, not image transport.

The camera USB port remains the diagnostic console while the dedicated UART
carries only link messages. No image is sent to the controller yet.
The next stage will add a length- and checksum-validated JPEG transfer and
display. Board-to-board hardware acceptance remains pending.

## Safety

Disconnect power before changing camera, UART, or supply wiring. Never connect a 5 V UART signal to an ESP32 GPIO. Do not hot-plug the camera ribbon.

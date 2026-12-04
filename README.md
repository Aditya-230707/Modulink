# Modulink

Intelligent modular embedded handheld powered by the Waveshare ESP32-S3-Touch-LCD-1.69.

## Status

- **v0.1 (main):** custom ESP-IDF ST7789 display driver and static status screen.
- **v0.2 preview (feature branch):** **white theme preserved**, with a 240 x 280 home screen and six app tiles (Camera, Audio, Modules, Sensors, Wireless, Settings).
- **Not implemented yet:** touch interaction, LVGL, actual camera/audio drivers, automatic module identification, battery percentage. The tiles in v0.2 are visual placeholders, not clickable.

## Build and flash

Requires ESP-IDF v5.5.x, an ESP32-S3 target, and the correct USB serial port.

```powershell
cd firmware
idf.py set-target esp32s3
idf.py build
idf.py -p COM7 flash monitor
```

Change COM7 to the port assigned by Windows. If the existing project is already configured for ESP32-S3, `set-target` is unnecessary. The display pins and panel offset in `main.c` are retained from v0.1.

## Planned startup flow

Boot -> display initialization -> splash/home -> app launcher -> module availability checks -> Camera / Audio / Sensors / Wireless / Settings.

Until touch support is integrated, v0.2 shows a **static white-theme home screen**.

## Next milestone

Integrate the CST816T touch controller and LVGL using the official Waveshare board example, preserving the white palette. Then implement Home -> Settings -> Back navigation on the real touchscreen.

## Hardware safety

The camera and audio cartridges are removable only when power is off. Their power rails, connector polarity and total current budget must be verified before assembly.

## License

MIT. See [LICENSE](LICENSE).

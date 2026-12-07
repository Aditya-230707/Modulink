# Modulink

An open-source modular embedded handheld powered by the Waveshare ESP32-S3-Touch-LCD-1.69 (240 × 280). C firmware, ESP-IDF 5.5.x, MIT license.

## Release history

- **v0.1:** ST7789 display and static status screen.
- **v0.2:** white-theme six-tile home launcher.
- **v0.3:** touchscreen tile navigation and Back using the CST816T.
- **v0.4 (candidate):** refreshed white cards, asynchronous Wi-Fi and BLE menus, actual connection state and DMA completion synchronization.
- **v0.5 (candidate):** MCP23017 expansion and passive module ID, LED output and button input demo. Wi-Fi retained; Wi-Fi station and SoftAP hardware troubleshooting deferred.

### v0.4 wireless menu

- **Wi-Fi:** enable/disable the station radio, scan 2.4 GHz networks, browse up to 12 results (RSSI and security), join open or personal WPA2/WPA3 networks, enter a masked 8–63 character password on a touch keyboard, show DHCP IP address and disconnect.
- **Bluetooth Low Energy:** scan up to 12 advertising peripherals, browse name and RSSI, select a connectable peripheral, establish a BLE link, cancel or disconnect. This is link-level connectivity, not pairing/bonding, GATT service control, Bluetooth Classic, audio, or HID yet.
- The camera, audio and sensors pages remain placeholders; v0.5 adds the Modules page. The launcher uses the existing lightweight framebuffer renderer; LVGL, brightness control, battery measurement and real-time clock are future improvements.
- Radio activity is initiated through the menus. Connect only to networks and peripherals you own or have authorization to use. No jamming or disruption functions.
- Wi-Fi credentials are session-only (RAM storage, masked keyboard, no password or keyboard touch logs). Power-cycle to clear the session; no secrets belong in this repository.
- BLE and Wi-Fi share the chip's 2.4 GHz radio. Simultaneous performance needs real hardware testing.

## Build and flash on Windows

Use ESP-IDF **5.5.6** and open the repository's `firmware/` folder in VS Code. Open **ESP-IDF: Open ESP-IDF Terminal** (or activate the installed ESP-IDF PowerShell profile).

```powershell
idf.py fullclean
idf.py build
idf.py -p COM7 flash monitor
```

Replace COM7 if your board uses a different port; Ctrl+] exits the monitor. The checked-in sdkconfig targets ESP32-S3 with 16 MB flash and octal PSRAM. If configuring from scratch, use `idf.py set-target esp32s3` before building; `sdkconfig.defaults` contains the board/radio settings.

v0.4 updates the partition table to a 4 MiB factory app partition so the radio stacks fit. Existing NVS, PHY, and factory start offsets are retained. Use the full flash command, not app-only flashing, when upgrading. No erase-flash is required.

## v0.4 hardware acceptance checklist

- [ ] ESP-IDF 5.5.6 build succeeds; app fits the factory partition.
- [ ] Flash; white home screen, all tiles and Back work.
- [ ] Open Wireless → Wi-Fi; turn it on and scan; check results against your own 2.4 GHz network.
- [ ] Try a wrong password; verify failure is shown and retry works.
- [ ] Join your network with a correct password; verify connected state and IP address; disconnect and turn Wi-Fi off.
- [ ] Open Wireless → BLE; scan a known, connectable BLE peripheral in advertising mode; select it and verify its link state; disconnect.
- [ ] Navigate Back/Home during a scan; verify UI still responds.
- [ ] Repeat both scans; verify no crashes, resets, or credential logging.
- [ ] Power-cycle and verify the device does not auto-connect or retain a password.

The firmware has not been built or flashed in the contributor environment. Do not merge until the checklist is confirmed on the actual hardware.

## Hardware

The display and CST816T touch GPIOs remain identical to v0.3. Cameras and audio modules are removable only when power is off; verify rail voltage, polarity and current before connecting.

## v0.5 expansion prototype (one module at a time)

See [wiring and hardware test guide](docs/module-detection.md). The existing 100 kHz I2C bus is shared with the touch controller. MCP23017 is assumed at 0x20, with default BANK=0 register mapping after power-on reset. Three active-low ID contacts identify the module after three consistent readings. No live hot-plug: power off before exchanging modules. The camera/audio/microphone IDs are recognized but their drivers remain future work.

Wi-Fi discovery and all wireless screens are retained. Station and SoftAP connection failures also occurred with the official ESP-IDF examples on the prototype board; Wi-Fi is not a dependency of v0.5. The new module demo can be tested with Wi-Fi off.

## ESP32-CAM companion project

The `camera/` directory is a **separate ESP-IDF application** for the ESP32-CAM companion processor. The camera module is marked RHYX M21-45 and is commonly associated with the GC2145 family. Espressif's camera driver lists GC2145 output as RGB565/YUV/RAW Bayer rather than native JPEG, so the companion project captures RGB565 and uses software JPEG conversion when a compressed image is needed. The primary Waveshare controller firmware remains in `firmware/`. The supplied photos show the common ESP32-CAM header layout with an ESP32-CAM-MB V1.0 programmer. The companion project uses the AI-Thinker-compatible pin map and original ESP32 target; validate the detected sensor PID and a still capture before adding UART. See [camera development instructions](camera/README.md).

## v0.6 camera release and v0.7 audio candidate

v0.6 on-demand JPEG capture over UART and touchscreen preview passed the
reported hardware reliability checks. The release branch preserves the
tested camera and controller sdkconfig and dependency locks.

v0.7 adds an on-demand local INMP441 I2S sound-level meter to the Audio
page. The camera protocol, camera application and tested power/configuration
are retained. No audio recording or wireless audio transmission is included.
See [INMP441 wiring, build and acceptance tests](docs/audio-inmp441.md).
v0.7 microphone-only hardware validation completed (user-reported, December 2026): ESP-IDF 5.5.6 build/flash succeeded; 5/5 speech/silence response cycles (approximately -45 dBFS quiet, -12 dBFS speaking); 10/10 I2S START/STOP cycles with no freeze or reboot; power-cycle recovery succeeded, with microphone initially stopped. dBFS is not calibrated sound-pressure level. Camera + microphone coexistence and camera regression are **deferred** because the camera is temporarily unavailable; Back-navigation cleanup and disconnected-microphone handling are also unverified. Keep v0.6 unchanged and do not merge the v0.7 candidate until outstanding checks pass.

## License

MIT. See [LICENSE](LICENSE).

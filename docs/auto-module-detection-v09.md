# MODULINK v0.9 — Automatic module-ID application selection (experimental)

This branch is based on `feature/modulink-v08-music`. It adds a small event handler in the existing controller UI task, after `modules_poll()`. The camera firmware and BLE stack are unchanged.

## What changes

- The MCP23017's debounced passive ID determines which module is selected.
- If the Modules screen is open and the camera ID (`001`) is detected, the UI switches to the Camera page. The existing camera UART driver (initialized at boot) determines whether the camera is actually connected.
- If the Modules screen is open and the microphone ID (`011`) is detected, the UI switches to the Audio page. The manager attempts to start the I2S microphone when it is not already running.
- If the manager started the microphone, it stops that acquisition when the ID changes or the expander becomes unavailable.
- Speaker/audio ID (`010`) automatically opens the Speaker page from Modules, reusing the existing BLE HID media controls. Pair MODULINK with the phone and pair the speaker with the phone separately. ESP32-S3 has no Bluetooth Classic A2DP source; audio is streamed by the phone, not MODULINK. Pairing is an explicit user action, and the screen reports phone HID connection only.
- LED and button demo behavior stays in `modules.c`.
- An ID strap **does not** verify that the associated sensor or UART device is physically connected.

## Build

From the repository root on Windows, in an ESP-IDF 5.5.6 terminal:

```powershell
cd firmware
idf.py build
idf.py -p COM7 flash monitor
```

Replace COM7 with the actual ESP32-S3 port. **This change has not been built or tested on hardware by the authoring assistant.** Build first and retain the working v0.8 branch as a fallback.

## Safe acceptance test

1. Confirm MCP23017 reports READY and no module ID (`111`) shows NO MODULE.
2. Power off both boards before changing ID wiring. Never use powered hot-swap.
3. Apply the camera ID straps (GPA2 and GPA1 to GND; GPA0 unconnected, resulting `001`). Restore power. From the Modules page, verify automatic navigation to Camera and check actual UART handshake before capture.
4. Power off before changing straps. Apply microphone ID (GPA2 to GND; GPA1/GPA0 unconnected, `011`). Restore power. From Modules, verify automatic navigation to Audio, and check I2S data is present.
5. With power off, select speaker ID (`010`): GPA2 and GPA0 to GND, GPA1 unconnected. Power on and open Modules. Confirm Speaker page opens, pair the phone via the existing PAIR PHONE control, and select the Bluetooth speaker as the phone's audio output. Test play, pause, track and volume controls. A connected phone does not prove a speaker is connected.
6. Check LED (`100`) and button (`101`) modules, then verify existing music and wireless applications.
7. If a build or hardware test fails, switch back to `feature/modulink-v08-music` and reflash the known working controller firmware.

## Limitations

This is **automatic module-ID detection and application selection**, not a universal plug-and-play hardware connector or dynamic driver loading. The camera and microphone still require their dedicated UART/I2S wiring and compatible power. The module system supports only one passive ID at a time. The UI does not yet have a full driver-state page. Repeated microphone start failures are not retried until the module ID or stability state changes.

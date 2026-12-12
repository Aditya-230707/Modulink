# MODULINK v1.0 — Reactive robot UI (experimental)

Based on feature/modulink-v09-auto-detect. The camera companion, UART protocol,
microphone driver, radio stack, MCP23017 manager and ESP-IDF configurations are
unchanged. The controller's boot screen is now a small animated robot face.

## Interaction
- Shake: the onboard QMI8658C at I2C address 0x6B detects two rapid acceleration
  changes of at least 5000 raw counts (~0.61g between samples). On the idle face only, orange crossed eyes and a wobbling mouth
  animate for 1.6 seconds. Module detections take priority. Motion cancels
  an ongoing touch hold and blocks footer taps until still, preventing accidental
  Controls navigation during a shake. Release and make a fresh stationary touch
  for a deliberate hold. Slow
  tilts and isolated acceleration changes are filtered; cooldown is 2.5 seconds.
  This is visual feedback, not physical vibration. Missing IMU is nonfatal.
- Idle: randomized blinking, squint and glance expressions; no animation delay
  blocks the UI task. The face uses the existing LCD framebuffer.
- A verified camera UART handshake or a stable MCP23017 connection starts an
  850 ms wide-eyed reaction, then opens Camera or I2C Expansion respectively.
  No ID straps are required for these two devices. A known stable ID opens:
  001 Camera; 010 Speaker; 011 Microphone; 100 LED; 101 Button.
- The existing MCP manager requires three matching readings (250 ms polling).
  ID != physical peripheral readiness. Camera connection is based on CAMERA_READY,
  not capture state. An INMP441 wired directly to GPIO17/18/2 can also be
  detected by a one-time, bounded local I2S meter probe (three valid windows
  between -75 and -3 dBFS); no MCP ID is required for that heuristic. The face
  indicates MIC CHECK during the probe. No recording is stored or sent.
  Camera and explicit IDs take priority. Direct I2S has no identity or reliable
  disconnect handshake, so no automatic unplug detection is claimed. Back
  stops the meter and the probe does not repeat until reboot.
  If both boot together the camera may promote an auto-opened expansion page.
  No automatic capture or wireless pairing is performed.
- Back returns to the face; the same ID is consumed once. A stable NONE or
  different ID rearms detection; transient instability cancels the reaction
  without repeatedly opening a page. Detection while another page is open
  does not interrupt that page, including Wi-Fi password entry.
- Hold the idle face for 3 seconds to open Controls (progress bar at bottom).
  Release or drag cancels. A short tap on the idle footer is a fallback.
  Controls contains Wi-Fi, Bluetooth LE, Speaker, Diagnostics/manual apps.
- Diagnostics reports MCP23017, ID, camera capture availability, mic running
  state, and free internal RAM/PSRAM. Manually open Camera, Mic or Module
  test if the ID hardware is not attached. Back returns to Home from those apps.
- Automatically opened microphone starts on app entry and stops on Back or
  ID loss. Manual mic can also be controlled using START/STOP.
- Speaker uses the existing BLE HID media remote: pair MODULINK with Android,
  pair the speaker with Android separately. Android streams the audio.
  Tap the full-width PAIR PHONE button below the record, then select
  MODULINK Music in Android Bluetooth settings. The same button displays
  CANCEL PAIRING or DISCONNECT when appropriate.
  The central Play/Pause button sends consumer HID usage 0x00CD on each tap;
  the phone decides whether to play or pause. The vinyl and icon are local
  command-driven feedback, not live playback state. The ESP32-S3 lacks
  Bluetooth Classic A2DP. Phone HID connected does not prove
  the speaker is connected. No new direct audio streaming support is added.

## Safe hardware acceptance tests
**Power off both boards before changing ID straps or module wiring. No hot swap.**
1. With neither MCP nor camera connected, boot. Check the face, wait for expressions.
   With power off, connect only MCP (111); reboot and expect I2C Expansion.
   Repeat with only the UART camera connected and expect Camera after READY.
   With power off, connect just the six INMP441 wires and reboot; speak normally
   during MIC CHECK. Expect a reaction and Audio page. Press Back; the page
   should not reopen. Repeat with microphone absent; no false detection.
2. With all wiring secured, gently shake the board on the idle face; expect a
   brief dizzy animation and normal recovery. Slowly tilt it; no shake expected.
   Hold center for 3 seconds. Controls should open once; check Back. Try
   a short touch, a drag, and the footer tap fallback.
3. With power off, select each ID in turn using the existing v0.9 wiring:
   camera 001 = GPA2/GPA1 to GND, speaker 010 = GPA2/GPA0,
   mic 011 = GPA2, LED 100 = GPA1/GPA0, button 101 = GPA1.
   The other ID inputs remain unconnected, with MCP pull-ups. Recheck
   all wiring against docs/auto-module-detection-v09.md before powering on.
4. Boot; eyes widen, then the selected module page opens. Back must not
   reopen the same ID. The camera still needs its UART handshake; take a photo.
   For mic, check talking changes the meter. For LED/button test the controls.
5. From Controls, use Wi-Fi scan and BLE scan. Test Speaker with your
   Android phone and a paired Bluetooth speaker; test media commands.
6. Reboot with no module; verify face and manual diagnostic entry. If any
   critical test fails, reflash your verified v0.9 or v0.8 controller build.

## Build and host tests
On Windows in the ESP-IDF 5.5.6 terminal, from firmware:
```powershell
idf.py build
idf.py -p COM7 flash monitor
```
Use the real Waveshare ESP32-S3 COM port, not the ESP32-CAM port.

On a host with GCC (from repo root):
```sh
cc -std=c11 -Wall -Wextra -Werror -I firmware/main tests/test_reactive_ui.c -o /tmp/reactive_ui_test
/tmp/reactive_ui_test
```
The host test checks stable module selection, delay, hold cancellation,
one-shot dispatch, loss/recovery and non-interruption. This is not a full
ESP-IDF build or hardware test; validate against the actual display and
touchscreen before using in a demo.

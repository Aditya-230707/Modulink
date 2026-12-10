# MODULINK v0.7 — INMP441 microphone bench test

Hardware target: Waveshare ESP32-S3-Touch-LCD-1.69, ESP-IDF 5.5.6.
Build on the known-good release/modulink-v0.6.0 configuration; no camera
firmware change is necessary.

## Wiring

Turn off and unplug both boards and disconnect any battery before connecting
or exchanging modules. Identify the actual silkscreen/test pads on your board.
Do not solder to unlabeled pads or connect 5V to the microphone. IMPORTANT: TP8 is GPIO0 (BOOT), NOT GPIO2. Do not connect microphone SD to TP8; use the GPIO2-labelled extension connector contact. Confirm the exact board revision and connector layout before wiring.

| INMP441 breakout | Waveshare |
| --- | --- |
| VDD (VCC) | 3V3 (TP3) |
| GND | GND (TP2, shared ground) |
| SCK (BCLK) | GPIO17 (TP10) |
| WS (LRCL) | GPIO18 (TP11) |
| SD (DOUT) | GPIO2 on the expansion connector (NOT TP8) |
| L/R | GND (left slot) |

Confirm whether the breakout already has a 100k SD-to-GND resistor; add one
if not, as recommended by the microphone datasheet. The firmware also enables
the ESP32-S3 internal input pulldown. Keep leads short, avoid the microphone
acoustic port, and check supply polarity/shorts before USB power is restored.
Use adult/experienced supervision for any soldering.

The camera remains on GPIO43/44, and the MCP23017/touch I2C bus stays on
GPIO10/11. Never connect the I2S clocks to the MCP23017. Optional passive
microphone ID: ground only GPA2, leaving GPA0/GPA1 open, if using the
existing single-module ID connector. The Audio page does not require the
ID strap or claim hardware detection based on it. Do not combine different
module ID straps.

## Firmware

The microphone is idle at boot. Audio > START MIC opens an RX-only standard
I2S channel at 16 kHz, two 32-bit Philips slots (1.024 MHz BCLK); L/R selects
the left slot, whose signed 24-bit samples are measured. It shows a local
DC-removed RMS dBFS value and relative bar (-60..0 dBFS); this is not calibrated
sound pressure level. Sampling starts only by user action and stops on STOP
MIC or Back. No clips, raw sample output, storage, networking, or audio playback.
Only aggregate levels appear in logs. NO SIGNAL means no varying samples
were measured; it is not automatic hardware presence detection. The meter
is a sampled display, not a lossless audio recorder.

## Windows / VS Code

From a clean v0.6 checkout, fetch the feature branch and create an isolated
worktree rather than editing the working release directory:

```powershell
cd C:\Projects\Modulink-v06
git fetch origin
git worktree add -b feature/modulink-v07-audio C:\Projects\Modulink-v07 origin/feature/modulink-v07-audio
cd C:\Projects\Modulink-v07\firmware
Remove-Item Env:IDF_TARGET -ErrorAction SilentlyContinue
idf.py build
idf.py -p COM7 flash monitor
```

Replace COM7 with the Waveshare's actual port. Use the ESP-IDF 5.5.6 terminal;
no set-target, erase-flash, camera flash, or sdkconfig changes are needed.
If the branch already exists locally, use a different local branch name
or its existing worktree. Stop any other serial monitor on the same port.

## Acceptance tests (microphone-only hardware validation completed)

1. With no microphone, flash the Waveshare and check home, touch, and camera.
2. Power off both boards, wire the microphone, inspect wiring, then power on.
3. Confirm Audio is MIC STOPPED by default; tap START MIC. Expect an I2S
   start log, then varying sample metrics after warmup.
4. Observe meter in a quiet room, then speak normally near the mic or clap
   gently. The bar / level should increase and fall again; do not tap the mic.
5. Tap STOP MIC; check no more level logs. Repeat start/stop ten times.
6. Start mic then tap Back; confirm logging stops and touchscreen remains usable.
7. Open Camera, take several photos; verify transfer and preview are unchanged.
8. Reboot the controller and repeat tests; ensure no unexpected audio capture.
9. With power off, remove mic and then reboot. Starting Audio should show
   NO SIGNAL or an error, not crash; stop it and verify Camera again.

## Physical hardware validation (user-reported, December 2026)

- ESP-IDF 5.5.6 firmware built and flashed successfully to Waveshare ESP32-S3-Touch-LCD-1.69.
- Speech/silence response: 5/5 successful cycles; approximately -45 dBFS quiet and -12 dBFS while speaking (33 dB digital level increase).
- START MIC / STOP MIC: 10/10 cycles successful, no touchscreen freeze or unexpected reboot, sound response still functional after final START.
- USB power-cycle: normal boot, mic initially stopped, sound response after manually starting mic, touchscreen responsive.
- Readings are digital dBFS, not calibrated sound pressure.

### Deferred / not yet verified

- Camera and microphone coexistence and camera regression: DEFERRED while camera hardware is away for packing/covering. Preserve known-good v0.6 camera release.
- Audio-page Back navigation stopping I2S: not yet tested.
- Disconnected-microphone behavior / physical removal: not yet tested. Floating I2S SD can give varying samples, so the level meter is not reliable automatic hardware-presence detection.
- Full v0.7 integration is not validated; do not merge until remaining tests pass.

References:
- [Waveshare pinout](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.69)
- [Waveshare schematic](https://files.waveshare.com/wiki/ESP32-S3-Touch-LCD-1.69/ESP32-S3-Touch-LCD-1.69.pdf)
- [INMP441 datasheet](https://invensense.tdk.com/wp-content/uploads/2015/02/INMP441.pdf)
- [ESP-IDF 5.5.6 I2S](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32s3/api-reference/peripherals/i2s.html)

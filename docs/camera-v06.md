# MODULINK v0.6 — UART still camera

Status: implementation awaiting ESP-IDF 5.5.6 builds and physical verification.
The hardware-tested handshake and USB diagnostic firmware is preserved on
`recovery/modulink-camera-uart` (commit d2c815d). The Wi-Fi experiment remains
on its original branch; no Wi-Fi or Bluetooth is needed on the camera.

## Connection

Keep the verified wiring: controller TX GPIO43 to camera RX IO14, controller
RX GPIO44 to camera TX IO13, common GND, separate USB power. Do not join the
power rails or use an SD card. No changes to the MCP23017 wiring.

## Build and flash (Windows ESP-IDF terminal)

Use a new worktree to avoid overwriting local configuration or uncommitted work:

```powershell
cd C:\Projects\Modulink-GitHub
git fetch origin
git worktree add --detach C:\Projects\Modulink-v06 origin/feature/modulink-v06-camera

cd C:\Projects\Modulink-v06\camera
Remove-Item Env:IDF_TARGET -ErrorAction SilentlyContinue
idf.py set-target esp32
idf.py build
idf.py -p COM8 flash monitor
```

Camera config defaults: 4MB flash, PSRAM boot initialization, 40MHz, malloc;
GC2145 RGB565 + software JPEG, XCLK 10MHz. Check boot logs for mapped PSRAM.
Exit monitor using Ctrl+]. Open another ESP-IDF terminal:

```powershell
cd C:\Projects\Modulink-v06\firmware
Remove-Item Env:IDF_TARGET -ErrorAction SilentlyContinue
idf.py set-target esp32s3
idf.py build
# Replace COMx with the actual Waveshare port (not the camera port).
idf.py -p COMx flash monitor
```

The controller defaults to USB Serial/JTAG, 16MB flash and octal PSRAM.
The first build downloads the pinned Espressif esp_jpeg 1.3.2 component.
Do not erase flash. If a reused sdkconfig overrides defaults, verify settings
in menuconfig; the fresh worktree is recommended. Preserve both old builds.

## Test

1. Open CAMERA on the touchscreen. Expect CONNECTED. Camera logs handshake READY.
2. Point at a well-lit object and tap CAPTURE PHOTO.
3. Expect CAPTURING, RECEIVING with progress, and PHOTO READY with image.
4. Change the scene and capture again; verify the image changes.
5. Power-cycle both boards, repeat; test BACK/home during transfer.
6. If a camera is offline, expect WAITING after about three seconds when idle.
   If transfer stalls, expect CAPTURE FAILED or WAITING after the timeout.
   Reconnect and retry. No SD card, internet or phone is required.
7. Report color/orientation, image quality, latency and both monitor logs.
   Images are held only in RAM, not saved automatically.

## Protocol (115200 8N1, UART1 on both boards)

Newline-delimited ASCII messages. The legacy HELLO/READY handshake is preserved.
One in-flight request; one requested chunk at a time. JPEG data remains
compressed; Base64 encoding makes each response a single resynchronizable line.

- Controller: `MODULINK_HELLO`; camera: `CAMERA_READY` or `CAMERA_ERROR`.
- Controller: `CAMERA_CAPTURE <id>`; camera: `JPEG_INFO <id> <length> <crc32-hex>`.
- Controller: `CAMERA_GET <id> <offset>`; camera: `JPEG_DATA <id> <offset> <base64>`.
- Up to 1024 decoded bytes per chunk, offsets in bytes, max 128KiB original JPEG.
- Controller checks exact lengths, offset, request ID, SOI/EOI and CRC32 before decode.
- Controller sends `CAMERA_DONE <id>`; camera frees the JPEG. Camera also frees
  abandoned photos after 15 seconds. Any error replies `JPEG_ERROR <id>`.
- Capture timeout 12 seconds, chunk timeout 3 seconds, total limit 60 seconds.
- Controller uses PSRAM for JPEG and decoded RGB565; preview aspect-fits 200x150.
  No live streaming or wireless changes.

The original boot-time three-photo USB diagnostic is intentionally no longer
run automatically in v0.6. The recovery branch retains it for troubleshooting.

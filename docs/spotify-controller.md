# MODULINK v0.7 Spotify controller (design candidate)

## Scope
iPhone Spotify plays audio to Sony SRS-XB10 over Bluetooth Classic. ESP32-S3 **does not** stream audio, pair to the Sony speaker, or access iOS Now Playing metadata directly. A trusted companion service uses Spotify OAuth and Web API to obtain playback state and submit commands. ESP32-S3 is a Wi-Fi touchscreen client. No ADC, DAC or speaker wiring.

## Spotify eligibility
As of 2026, Spotify Development Mode requires Premium, one client ID per developer and up to five authorized users; endpoint availability may change. Verify the exact player endpoints are enabled for the developer app before promising live control. Spotify account and application must be authorized. A 403 may mean unavailable endpoint or restricted device, not a firmware defect.

## Recommended trust boundary
1. User signs into Spotify via OAuth Authorization Code + PKCE in a trusted phone/browser or local bridge, **not** via ESP32.
2. A local bridge on a trusted laptop/Raspberry Pi keeps Spotify access/refresh tokens in secure storage; never commit credentials or print tokens.
3. ESP32 joins the same trusted Wi-Fi LAN and requests sanitized playback data from the bridge.
4. Bridge authenticates device requests (pairing key), rate limits commands, and calls Spotify HTTPS endpoints. Prefer HTTPS for bridge transport or another authenticated encrypted channel; do not expose unauthenticated LAN control.
5. Keep the bridge local to the user, not internet-facing.

## Bridge protocol v1 (proposed, not implemented)
GET /api/v1/player returns JSON:
```json
{"connected":true,"playing":true,"title":"Example Track","artist":"Example Artist","progress_ms":42000,"duration_ms":180000,"revision":17}
```
POST /api/v1/command with JSON:
```json
{"command":"pause"}
```
Allowed commands: play, pause, next, previous. Responses include success/error and a new revision; no optimistic UI success before acknowledgement. 204/no active device -> show NOT PLAYING. 401 -> reauthorize; 403 -> unsupported or restricted; 429 -> respect Retry-After. Poll around 3-5 seconds, subject to Spotify rate limits. Estimate progress locally between successful snapshots; refresh after commands.

## Spotify API mapping
GET /v1/me/player with user-read-playback-state for metadata (or GET /v1/me/player/currently-playing with user-read-currently-playing). PUT /v1/me/player/play, PUT /v1/me/player/pause, POST /v1/me/player/next, POST /v1/me/player/previous require user-modify-playback-state and are subject to Premium, endpoint availability, active device and device restrictions. Never put client secrets in firmware.

## Firmware integration plan
Keep existing six launcher tiles and working camera UART implementation. Add a separate MUSIC page only after a UI navigation review; do not overwrite AUDIO (INMP441 meter). Create music_client.c/.h for async Wi-Fi HTTP requests and a snapshot protected by mutex; UI only reads snapshots and queues commands. The display has a simple ASCII bitmap font: show non-ASCII track/artist characters as placeholders until UTF-8 rendering is implemented. Touch targets for BACK, PREV, PLAY/PAUSE, NEXT. Reuse existing Wi-Fi state and avoid blocking screen task. Do not change camera pins, sdkconfig, camera firmware, or audio-meter wiring.

## Milestones / acceptance
- M0: Spotify Premium and permitted player endpoints verified; account OAuth successful.
- M1: Mock bridge provides deterministic metadata; firmware shows title/artist/progress and buttons; no Spotify credentials needed.
- M2: Real bridge authenticates and reads playback; iPhone continues playing to Sony speaker.
- M3: Pause/play/next/previous controls work; verify Spotify active device is iPhone and that Bluetooth audio continues to Sony.
- M4: Camera regression (10 captures and resets), Wi-Fi reconnection, touch responsiveness, malformed JSON, stale status, 401/403/429 handling.
- No code in this branch has been built or tested on hardware. Do not merge until verified.

References:
- https://developer.spotify.com/blog/2026-02-06-update-on-developer-access-and-platform-security
- https://developer.spotify.com/documentation/web-api/reference/get-information-about-the-users-current-playback
- https://developer.spotify.com/documentation/web-api/reference/get-the-users-currently-playing-track

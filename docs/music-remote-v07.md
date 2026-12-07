# MODULINK v0.7 — iPhone Apple Music Remote (design / prototype)

## Scope
- Phone plays Apple Music and streams Bluetooth audio directly to Sony SRS-XB10.
- Waveshare ESP32-S3 is a **remote display/controller**, not an audio transmitter.
- No DAC, ADC, AUX, I2S, additional GPIO, or changes to the ESP32-CAM.
- This branch is based on the tested v0.6 release; the experimental INMP441 branch remains separate.

## Apple Music compatibility
Use a native iOS companion app (Swift, MediaPlayer framework). The **system**
music player controls the built-in Music app, unlike an application player.
Read `MPMusicPlayerController.systemMusicPlayer.nowPlayingItem`, `playbackState`
and `currentPlaybackTime`; issue `play()`, `pause()`,
`skipToNextItem()`, `skipToPreviousItem()` on the main thread.
Request music library authorization and provide NSAppleMusicUsageDescription.
Track metadata may be nil/unavailable for some sources. Do not claim universal
access to the system's Now Playing session or background execution.

Apple's MusicKit `SystemMusicPlayer` is an alternative to investigate, but
its queue is not interchangeable with `ApplicationMusicPlayer`. The first
prototype uses the MediaPlayer system music player API.

## Link architecture
Phase A: iPhone and Waveshare on the same trusted Wi-Fi network.
The ESP32 hosts a local HTTP endpoint; the iOS app periodically posts
compact JSON metadata and polls a pending command. The phone continues
Bluetooth playback to the Sony. An ESP32 BLE peripheral could replace the
Wi-Fi bridge later, but the existing firmware currently uses BLE as a central
and needs a separate architecture review.

Protocol draft v1:
- Phone -> ESP: status: `{title,artist,playing,elapsed_ms,duration_ms}`
- ESP -> Phone: command: `none|play|pause|next|previous`
- Max UTF-8 field lengths: 96 bytes title and 64 bytes artist, truncation on
  codepoint boundaries. No album artwork or audio bytes in v0.7.
- Poll status every ~1 s while app is foreground; commands are one-shot.
- Pairing/authentication required before exposing the HTTP bridge on a network:
  a per-session random token shown on the controller, entered in the phone app,
  and sent as an authorization header. Reject unauthenticated requests.
  Do not store Apple credentials, stream audio, or expose the port to the Internet.

## Development stages
1. Prototype the iOS player bridge in Xcode (macOS required for native iOS
   build/signing). Confirm that it can read current Apple Music title and
   control play/pause, next/previous on the test iPhone.
2. Implement and locally test authenticated HTTP bridge in ESP-IDF C.
3. Add Music page to the existing six-tile launcher; show disconnected,
   title/artist, playback state and three controls.
4. Regression: camera capture/preview, MCP23017 module page, Wi-Fi and touch.
5. Test phone locked/background behavior. iOS may suspend the companion app;
   do not promise always-on updates without a supported background mode.

## Acceptance criteria (not yet verified)
- [ ] iOS companion app builds and has Music permission.
- [ ] Phone continues streaming to Sony speaker while remote is used.
- [ ] Now-playing metadata is available from Apple Music.
- [ ] All three transport controls work on the phone.
- [ ] ESP bridge authenticates and handles disconnect/reconnect.
- [ ] Camera still passes v0.6 capture reliability checks.
- [ ] No extra Waveshare wires or camera firmware changes.

Official references:
- https://developer.apple.com/documentation/mediaplayer/mpmusicplayercontroller
- https://developer.apple.com/documentation/musickit/systemmusicplayer
- https://developer.apple.com/documentation/mediaplayer/mpmusicplayercontroller/nowplayingitem

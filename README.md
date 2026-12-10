<div align="center">

# MODULINK

### A Modular Embedded Handheld — One Core, Multiple Capabilities

**An ESP32-S3-powered touchscreen platform for experimenting with modular peripherals, embedded interfaces, wireless connectivity, and hardware-aware firmware.**

[![Status](https://img.shields.io/badge/Status-Working_Prototype-0f766e?style=for-the-badge)](#current-development-status)
[![Version](https://img.shields.io/badge/Latest_Prototype-v0.8-2563eb?style=for-the-badge)](#development-timeline)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-5.5.6-e7352c?style=for-the-badge)](https://github.com/espressif/esp-idf)
[![Language](https://img.shields.io/badge/Firmware-Embedded_C-374151?style=for-the-badge)](#technology-stack)
[![License: MIT](https://img.shields.io/badge/License-MIT-16a34a?style=for-the-badge)](LICENSE)

[**Quick Start**](#4-quick-start--build-and-flash) · [**Architecture**](#3-system-architecture) · [**Wiring**](#5-hardware--wiring-reference) · [**Demo Guide**](#7-recommended-demonstration) · [**Roadmap**](#9-roadmap)

</div>

> **MODULINK** is a modular embedded-device prototype built around the **Waveshare ESP32-S3-Touch-LCD-1.69**. Its touchscreen provides a shared interface for a UART camera companion, a local I²S microphone level meter, an I²C GPIO-expansion/module-identification prototype, Wi-Fi/BLE diagnostics, and a BLE HID music remote. The project explores how different peripherals can be integrated behind one coherent user experience without pretending that every protocol can be routed through a GPIO expander.

### Core philosophy

> ## **One controller. Multiple interfaces. A reusable embedded platform.**
>
> *Modularity is about clear hardware contracts, module identification, isolated drivers, and a consistent user interface—not forcing every signal through the same connector or chip.*

---

> [!IMPORTANT]
> **PROTOTYPE & BRANCH NOTICE**
>
> This documentation describes the **v0.8 development implementation** on [`feature/modulink-v08-music`](https://github.com/Aditya-230707/Modulink/tree/feature/modulink-v08-music), **not necessarily the default `main` branch**. The default branch can lag behind the latest feature development. The v0.8 controller build, flash, and music-control interactions have been reported working on actual hardware; that does **not** establish that all module combinations or every Wi-Fi/BLE scenario have passed regression testing.
>
> **Not supported:** live hot-plugging, universal automatic driver loading for all peripherals, camera live streaming, calibrated sound-pressure measurements, audio recording, Bluetooth audio streaming, or wireless interference/jamming.

---

## Contents

1. [The Concept & Design Goals](#1-the-concept--design-goals)
2. [Implemented Prototype Capabilities](#2-implemented-prototype-capabilities)
3. [System Architecture](#3-system-architecture)
4. [Quick Start — Build and Flash](#4-quick-start--build-and-flash)
5. [Hardware & Wiring Reference](#5-hardware--wiring-reference)
6. [Firmware Organization & Operation](#6-firmware-organization--operation)
7. [Recommended Demonstration](#7-recommended-demonstration)
8. [Current Development Status](#8-current-development-status)
9. [Roadmap](#9-roadmap)
10. [Project Structure](#10-project-structure)
11. [Troubleshooting](#11-troubleshooting)
12. [Safety, Contributions & License](#12-safety-contributions--license)

---

## 1. The Concept & Design Goals

A traditional one-purpose embedded device is built around a fixed set of peripherals. **MODULINK** experiments with a different approach: retain a common ESP32-S3 core and touchscreen while adding capabilities through well-defined hardware/software interfaces.

The current prototype uses a **hybrid modular architecture**:

- **Control plane:** a shared I²C bus and optional **MCP23017** GPIO expander for passive module IDs, low-speed control, and LED/button demonstrations.
- **Data plane:** native **UART** for the camera companion, **I²S** for microphone samples, and the ESP32-S3's integrated **Wi-Fi/BLE** radios for wireless features.
- **Application plane:** touchscreen pages and separate C drivers expose those capabilities through a unified interface.

The eventual goal is to identify supported interchangeable modules, select the appropriate driver, and expose their functions without modifying the top-level UI logic for every new module. **This complete end-to-end plug-and-play experience is a development objective, not a claim about the current prototype.**

### The primary interaction loop

```text
[ 1. SELECT ]
    Choose Camera / Audio / Modules / Music / Wireless on the touchscreen
          |
          v
[ 2. INITIALIZE ]
    Start the associated native peripheral or protocol-specific driver
          |
          v
[ 3. INTERACT ]
    Capture a still frame / measure digital sound level /
    inspect module ID / scan radios / send Bluetooth media commands
          |
          v
[ 4. REPORT ]
    Show real hardware status, results, and errors on the display
```

---

## 2. Implemented Prototype Capabilities

### 2.1 Touchscreen launcher

- **240 × 280 ST7789 LCD** with a white, six-tile launcher: **Camera, Audio, Modules, Music, Wireless, Settings**.
- **CST816T capacitive touch** with Back navigation and tap hitboxes.
- Lightweight software framebuffer and SPI display updates synchronized with DMA completion.
- This project uses **custom Embedded C rendering**, **not LVGL**.

### 2.2 UART camera companion — v0.6 baseline

- A **separate ESP32-CAM firmware project** detects the tested **GC2145** sensor (PID `0x2145`).
- Captures **RGB565** frames and converts them to JPEG **in software**; the GC2145 is not treated as a native-JPEG sensor.
- Uses an explicit **115200-baud UART1** link to the ESP32-S3 controller.
- Transfers bounded Base64-encoded JPEG chunks with request IDs and **CRC32** validation.
- Decodes received JPEGs and shows a still-image preview on the touchscreen.
- The camera project includes a standalone serial-receiver utility for diagnostics.

**Boundary:** still-image capture and preview are implemented; live video, SD-card recording, and wireless camera streaming are not.

### 2.3 Local I²S audio level meter — v0.7

- **INMP441** digital microphone via native ESP32-S3 **I²S**.
- On-demand **START MIC / STOP MIC** controls; microphone is off at boot.
- Local DC-removed RMS measurements expressed in **dBFS**, plus a relative visual meter.
- No audio recording, storage, speech recognition, or audio upload.

**Important:** dBFS indicates digital signal level. It is **not calibrated dB SPL** and should not be advertised as a physical sound-pressure meter.

### 2.4 MCP23017 expansion and identification — v0.5

- The **MCP23017** is a **16-bit I²C GPIO expander**, addressed as `0x20` in the prototype design.
- **GPA0–GPA2** are read as a passive, active-low **three-bit module ID**.
- Module ID is accepted only after repeated consistent samples.
- The software supports an LED output demonstration on **GPB0** and button input on **GPB1**.
- Camera/audio/microphone IDs can be recognized as **identifiers**, but their data does **not** travel through the MCP23017.

> [!NOTE]
> **Why use MCP23017 when some modules connect directly to ESP32-S3?**
>
> An I/O expander is designed for low-speed digital signals, not high-bandwidth camera transfer or hardware I²S. In MODULINK, it serves the *control and identification* side of the modular architecture while UART, I²S, and integrated radios carry peripheral data. The present demonstration should be described as a **hybrid modular prototype**, not a universal connector that already auto-loads every driver.

### 2.5 Wireless diagnostics

**Wi-Fi station controls:** enable/disable Wi-Fi, discover nearby **2.4 GHz** access points, display signal strength and security information, enter a masked password, attempt supported open or WPA2/WPA3 personal-network joins, display a DHCP address on success, and disconnect. The station implementation stores entered credentials in RAM for the session rather than embedding them in source code.

**BLE discovery:** active scanning, device-name/RSSI listing, selection of connectable advertising peripherals, BLE link connection, cancellation, and disconnection. These functions are intended for authorized devices and diagnostics.

**Boundary:** seeing a network in a scan does not guarantee association succeeds. Wi-Fi coexistence and all hotspot variants require hardware-specific testing.

### 2.6 BLE music remote — v0.8

- ESP32-S3 acts as a **Bluetooth Low Energy HID-over-GATT peripheral**, advertising as **`MODULINK Music`**.
- A compatible phone acts as the **BLE central/HID host** and pairs from its Bluetooth settings.
- Touchscreen media controls: **Previous, Next, Play, Pause, Volume Down, Volume Up**.
- BLE scanner mode and music-pairing mode are intentionally distinct; the current UI includes a way to cancel music pairing before resuming normal BLE discovery.
- The remote sends **HID consumer-control reports**, not music audio. Sound is played by the paired phone or its existing audio output.

**Hardware report:** the v0.8 build/flash and live media-control interactions have been confirmed by the project owner; repeatability across phones and Android versions is not yet established.

---

## 3. System Architecture

```mermaid
flowchart TB
    UI["MODULINK Touch UI<br/>Waveshare ESP32-S3 · ST7789 · CST816T"]
    CORE["ESP32-S3 Application Core<br/>ESP-IDF · Embedded C · FreeRTOS"]
    UI <--> CORE

    subgraph Control["Control plane — low-speed I/O"]
        I2C["I²C · GPIO10 SCL / GPIO11 SDA"]
        MCP["MCP23017 · 0x20<br/>Passive ID / LED / Button"]
        I2C --> MCP
    end

    subgraph Data["Data plane — native interfaces"]
        UART["UART1 · GPIO43/44<br/>115200 8N1"]
        CAM["ESP32-CAM Companion<br/>GC2145 · RGB565 → JPEG"]
        I2S["I²S · GPIO17/18/2"]
        MIC["INMP441<br/>Local RMS / dBFS"]
        RADIO["ESP32-S3 Wi-Fi + BLE"]
        PHONE["Compatible Phone<br/>BLE HID media host"]
        UART <--> CAM
        I2S --> MIC
        RADIO <--> PHONE
    end

    CORE <--> I2C
    CORE <--> UART
    CORE <--> I2S
    CORE <--> RADIO
```

### Protocol boundaries

| Connection | Purpose | Protocol | Expander required? |
|---|---|---|---|
| Touch/display | Local interface | I²C touch + SPI LCD | No |
| MCP23017 | Digital module IDs, controls | I²C | Yes, for these functions |
| ESP32-CAM | Image capture/transfer | UART1 | No |
| INMP441 | Microphone samples | I²S RX | No |
| Nearby Wi-Fi/BLE | Discovery/connectivity | Integrated radio | No |
| Phone music controls | Remote media key events | BLE HID over GATT | No |

The MCP23017 is **not** an I²C camera interface, a UART bridge, or an I²S controller.

---

## 4. Quick Start — Build and Flash

### Prerequisites

- **Waveshare ESP32-S3-Touch-LCD-1.69** controller (SKU **27350**, 240 × 280 display).
- **ESP-IDF v5.5.6**, with the appropriate compiler and Python environment installed.
- **VS Code** with Espressif's **ESP-IDF extension**, or an activated ESP-IDF terminal.
- A data-capable USB cable and the ESP32-S3's detected serial port.
- Optional hardware only for the feature you want to test: ESP32-CAM, INMP441, MCP23017, and corresponding connections.

> [!TIP]
> There are **two independently built ESP-IDF applications**: `firmware/` for the ESP32-S3 handheld and `camera/` for the ESP32-CAM companion. Build and flash them **to their respective boards**. If you only want the touchscreen and music remote, start with the controller alone.

### 4.1 Clone the latest prototype branch

In **PowerShell**:

```powershell
git clone --branch feature/modulink-v08-music --single-branch https://github.com/Aditya-230707/Modulink.git
cd Modulink
```

### 4.2 Build the ESP32-S3 controller

Open the **ESP-IDF 5.5.6 terminal** and run:

```powershell
cd firmware
idf.py build
```

The committed configuration is intended for **ESP32-S3**, **16 MB flash**, **8 MB octal PSRAM**, and the repository's **4 MiB application partition**. `sdkconfig.defaults` records the baseline. If the target is wrong on a fresh, unconfigured checkout, set it to `esp32s3` and verify the resulting configuration before continuing.

### 4.3 Flash and monitor

```powershell
idf.py -p COM7 flash monitor
```

Replace `COM7` with your board's actual port. Exit the ESP-IDF serial monitor with **`Ctrl+]`**. A successful boot should initialize the LCD and report that the **CST816T** is detected at I²C address `0x15`.

> [!CAUTION]
> Do not run `idf.py erase-flash` as a generic troubleshooting step: it removes stored data, including BLE bonding information. Generated `sdkconfig` changes can also block `git pull`; stash or commit them before updating, and avoid blindly applying an older `sdkconfig` over the working v0.8 settings.

### 4.4 Build the optional ESP32-CAM companion

Use **a separate ESP-IDF terminal/session** so that the camera target does not overwrite the controller's target settings:

```powershell
# From the repository root
cd camera
idf.py build
idf.py -p COM8 flash monitor
```

The checked-in camera configuration is for the tested **ESP32** target, not ESP32-S3. `COM8` is an example; confirm the real port. Verify sensor PID, PSRAM detection, and camera startup in the serial logs. **Do not flash the camera application onto the Waveshare controller.**

For camera-specific diagnostics, see [`camera/README.md`](camera/README.md) and [`docs/camera-v06.md`](docs/camera-v06.md).

### 4.5 Common build checks

```powershell
# Run inside whichever application you are building
idf.py build
idf.py size
```

The first build may download dependencies declared by `idf_component.yml` and pinned in each project's `dependencies.lock`. Do not delete dependency locks when reproducing a working build.

---

## 5. Hardware & Wiring Reference

**All external GPIO signals described here use 3.3 V logic.** Disconnect USB and external power before making or changing physical connections. Confirm the exact Waveshare board revision, labeled pads, and breakout pins before connecting anything.

### 5.1 Controller interfaces

| Function | ESP32-S3 connection | Notes |
|---|---|---|
| LCD (ST7789) | MOSI `GPIO7`, SCLK `GPIO6`, CS `GPIO5`, DC `GPIO4`, RESET `GPIO8`, backlight `GPIO15` | Board-integrated SPI LCD |
| Touch (CST816T) | SDA `GPIO11`, SCL `GPIO10` | I²C address `0x15` |
| MCP23017 | SDA `GPIO11`, SCL `GPIO10` | Shares touch bus; expected address `0x20` |
| ESP32-CAM UART | TX `GPIO43`, RX `GPIO44` | USB Serial/JTAG console should remain enabled |
| INMP441 I²S | BCLK `GPIO17`, WS `GPIO18`, DOUT-to-ESP `GPIO2` | GPIO2 extension contact; **not TP8** |
| Wi-Fi / BLE | Internal ESP32-S3 radio | No external wireless module needed |

### 5.2 Camera UART connection

| Waveshare ESP32-S3 controller | ESP32-CAM companion |
|---|---|
| TX — `GPIO43` | RX — `IO14` |
| RX — `GPIO44` | TX — `IO13` |
| GND | GND |

- Cross TX to RX, and maintain a **common ground**.
- The prototype used **separate USB power** for each board; **do not join their power rails**.
- Camera link: **UART1, 115200 baud, 8 data bits, no parity, 1 stop bit**.
- The camera's IO13/IO14 allocation conflicts with typical microSD use: **do not use an SD card with this mapping**.

### 5.3 INMP441 microphone wiring

| INMP441 | Waveshare ESP32-S3 |
|---|---|
| VDD / VCC | 3V3 |
| GND | GND |
| SCK / BCLK | `GPIO17` |
| WS / LRCL | `GPIO18` |
| SD / DOUT | `GPIO2` (extension contact) |
| L/R | GND (left channel) |

> [!WARNING]
> The documented **TP8 is GPIO0/BOOT, not GPIO2**. Do not use TP8 for the microphone data line. Verify the extension contact and any required breakout pull-down components using [`docs/audio-inmp441.md`](docs/audio-inmp441.md).

### 5.4 MCP23017 identification and demo I/O

The MCP23017 shares the 100 kHz I²C bus, uses the board's **3.3 V** power and ground, and is configured for address `0x20` (A0–A2 low, RESET held high).

**Passive module ID:** `GPA2 GPA1 GPA0` use internal pull-ups, so leaving a contact open produces `1` and connecting it to ground produces `0`.

| ID bits | Recognized module | Current role |
|---|---|---|
| `111` | No module | Empty slot |
| `001` | Camera | ID only; data uses UART |
| `010` | Audio | ID only |
| `011` | Microphone | ID only; data uses I²S |
| `100` | LED demo | `GPB0` output |
| `101` | Button demo | `GPB1` input |
| `000`, `110` | Reserved / unknown | Not assigned |

For the LED demonstration, **GPB0 → 1 kΩ resistor → LED → GND**. For the button, connect a normally open switch between **GPB1 and GND** and use the configured input pull-up. The firmware expects **one module at a time** in this ID arrangement.

**Module swaps are powered-off operations, not live hot-plug.** See [`docs/module-detection.md`](docs/module-detection.md) for the full connector notes and validation steps.

---

## 6. Firmware Organization & Operation

The controller's source tree separates UI, radio operations, camera transport, audio metering, and module management. Features share a single user interface but do **not** need identical electrical connections.

| File | Responsibility |
|---|---|
| `firmware/main/main.c` | Screen rendering, touch navigation, page actions, LCD updates |
| `firmware/main/wireless.c/.h` | Wi-Fi scanning/joins, BLE discovery/link state, music HID services |
| `firmware/main/camera_link.c/.h` | Camera UART handshake, JPEG chunks, integrity validation, decoding |
| `firmware/main/audio_meter.c/.h` | INMP441 I²S capture and local digital level calculation |
| `firmware/main/modules.c/.h` | MCP23017 detection, stable module IDs, LED and button behavior |
| `camera/main/main.c` | ESP32-CAM GC2145 initialization, capture, JPEG conversion, UART server |
| `common/camera_protocol.h` | Shared camera-message definitions and protocol helpers |

### 6.1 Camera transfer protocol

```text
ESP32-S3 controller                         ESP32-CAM companion
       |                                              |
       |----------- MODULINK_HELLO ------------------->|
       |<---------- CAMERA_READY ---------------------|
       |                                              |
       |----------- CAMERA_CAPTURE <id> ------------->|
       |<---------- JPEG_INFO <id> <len> <crc32> ------|
       |                                              |
       |----------- CAMERA_GET <id> <offset> -------->|
       |<---------- JPEG_DATA <id> <offset> <base64> --|
       |             (repeat as needed)               |
       |                                              |
       |--- verify size + markers + CRC32, decode --->|
       |----------- CAMERA_DONE <id> ---------------->|
       |                                              |
```

The controller requests up to **1024 decoded bytes per chunk** and validates the final image before previewing it. **No cloud, SD card, or persistent image storage** is necessary for this path.

### 6.2 Music pairing and report flow

```text
Open MUSIC on MODULINK
    |
    v
Tap PAIR PHONE
    |
    v
ESP32-S3 advertises "MODULINK Music" as BLE HID peripheral
    |
    v
Pair from a compatible phone's Bluetooth settings
    |
    v
Phone establishes the BLE HID connection and required report subscription
    |
    v
Tap PLAY / PAUSE / NEXT / PREVIOUS / VOL UP / VOL DOWN
    |
    v
Controller emits consumer-control HID press + release reports
```

**Do not pair through MODULINK's BLE-scanner page.** That page is for MODULINK acting as a BLE central; the music-remote page has the opposite role. Cancel active music pairing before starting BLE discovery.

---

## 7. Recommended Demonstration

A short, honest demonstration is more convincing than claiming features that are not connected or tested.

1. **Boot / interface (15 sec):** Power the ESP32-S3, show the six-tile launcher and touch navigation.
2. **Architecture (20 sec):** Explain **control plane** (MCP23017 digital IDs) versus **data plane** (UART, I²S, integrated BLE/Wi-Fi).
3. **Audio (20 sec):** With the INMP441 connected, open AUDIO, tap START MIC, show the meter respond to speaking, then STOP MIC. Explain that the reading is **dBFS**, not dB SPL.
4. **Music (30 sec):** On a compatible already-paired phone, play audio, then use the touchscreen to pause, resume, skip, and adjust volume using BLE HID.
5. **Camera (optional, hardware-dependent):** If the ESP32-CAM companion is available and connected, capture a still photo and show its verified touchscreen preview.
6. **Module identification (optional, hardware-dependent):** If MCP23017 and demo connectors are physically present, power down to exchange LED/button modules, reboot, and demonstrate the detected ID and mapped GPIO action.

> [!NOTE]
> Only demonstrate the camera or MCP module-swap steps when that hardware is connected, configured, and tested. A screen that says "NOT DETECTED" is legitimate hardware status—not a completed plug-and-play demo.

---

## 8. Current Development Status

| Capability | Implementation | Hardware confidence / caveat |
|---|---|---|
| Touchscreen and six-tile launcher | Implemented | Exercised during controller testing |
| ESP32-CAM still capture + UART JPEG preview | Implemented since v0.6 | User-reported camera reliability tests passed; camera + newer features regression deferred |
| INMP441 level meter | Implemented since v0.7 | Microphone-only tests reported passing; combined camera + mic test deferred |
| MCP23017 passive ID + LED/button demo | Implemented in firmware | Host/mock validation documented; verify physical MCP and module demonstrations separately |
| Wi-Fi scan and station joins | Implemented | Scan/discovery and network behavior depend on environment; not every connection mode is validated |
| BLE central scan and connection | Implemented | Link-level discovery tested; may be unavailable while music HID mode is active |
| BLE HID music remote | Implemented in v0.8 branch | Controller build/flash and live controls user-reported working; cross-phone regression outstanding |
| Fully automatic universal plug-and-play | **Not implemented** | Planned architecture milestone |
| Hot-plug support / universal module connector | **Not supported** | Power off before changing modules |
| Video streaming / photo storage / audio recording | **Not implemented** | Out of scope for current prototype |

This table deliberately separates **software implementation**, **user-reported hardware behavior**, and **outstanding regression work**.

### Development timeline

| Version | Major milestone |
|---|---|
| **v0.1** | ST7789 display bring-up and static status |
| **v0.2** | White six-tile launcher |
| **v0.3** | CST816T touch navigation |
| **v0.4** | Wi-Fi and BLE diagnostic pages |
| **v0.5** | MCP23017 passive module-ID and GPIO demonstrations |
| **v0.6** | ESP32-CAM GC2145 still capture, UART transport, touchscreen JPEG preview |
| **v0.7** | INMP441 local I²S sound-level meter |
| **v0.8** | BLE HID phone music remote and pairing/scan-mode controls |

Useful branches:

- [`main`](https://github.com/Aditya-230707/Modulink/tree/main) — default repository branch, which may be behind recent feature work.
- [`release/modulink-v0.6.0`](https://github.com/Aditya-230707/Modulink/tree/release/modulink-v0.6.0) — preserved camera release baseline.
- [`feature/modulink-v07-audio`](https://github.com/Aditya-230707/Modulink/tree/feature/modulink-v07-audio) — microphone milestone.
- [`feature/modulink-v08-music`](https://github.com/Aditya-230707/Modulink/tree/feature/modulink-v08-music) — latest integrated development branch covered by this README.

---

## 9. Roadmap

- [x] Stable graphical launcher with touch navigation
- [x] Wi-Fi/BLE diagnostic interface
- [x] Module-ID and MCP23017 GPIO-driver prototype
- [x] On-demand camera JPEG transfer and still-image preview
- [x] Local microphone dBFS meter
- [x] BLE HID consumer-control music remote
- [ ] Full camera + microphone + BLE regression on one physical assembly
- [ ] Physical validation of interchangeable MCP23017 LED/button ID modules
- [ ] Standardized, documented expansion connector and electrical specification
- [ ] Consistent module presence/identity contracts across native UART/I²S modules
- [ ] Driver lifecycle improvements: detect, initialize, report errors, stop, and safely recover
- [ ] Enclosure, cable management, power budgeting, and usability refinements
- [ ] Automated continuous-integration builds and repeatable hardware acceptance checklist

The direction is **measured, safe modularity**, not adding more protocols to the expander than the chip can support.

---

## 10. Project Structure

The following is the **v0.8 branch layout**, not the smaller directory tree found on older branches:

```text
Modulink/
├── README.md
├── LICENSE
├── .gitignore
├── firmware/                        # ESP32-S3 touchscreen controller app
│   ├── CMakeLists.txt
│   ├── partitions.csv
│   ├── sdkconfig
│   ├── sdkconfig.defaults
│   ├── dependencies.lock
│   └── main/
│       ├── main.c                   # UI / navigation / display
│       ├── wireless.c / wireless.h  # Wi-Fi + BLE + HID music remote
│       ├── camera_link.c / .h       # UART and JPEG preview
│       ├── audio_meter.c / .h       # I²S sound meter
│       ├── modules.c / .h           # MCP23017 IDs and GPIO demos
│       ├── CMakeLists.txt
│       └── idf_component.yml
├── camera/                          # Separate ESP32-CAM companion app
│   ├── README.md
│   ├── CMakeLists.txt
│   ├── sdkconfig
│   ├── sdkconfig.defaults
│   ├── dependencies.lock
│   ├── main/
│   │   ├── main.c
│   │   ├── camera_board_pins.h
│   │   └── idf_component.yml
│   └── tools/
│       └── receive_image.py        # Standalone camera diagnosis
├── common/
│   └── camera_protocol.h           # Shared transport definitions
└── docs/
    ├── camera-v06.md
    ├── audio-inmp441.md
    └── module-detection.md
```

Additional generated directories such as `build/` and `managed_components/` may appear locally after compilation. They are **not** substitutes for source files or dependency locks.

---

## 11. Troubleshooting

| Symptom | Likely cause / next check |
|---|---|
| `idf.py` not recognized | Open the **ESP-IDF terminal** in VS Code or activate ESP-IDF's environment. |
| Build targets `esp32` instead of `esp32s3` | Check that you are in `firmware/`, not `camera/`; verify `IDF_TARGET` and local `sdkconfig`. |
| Git pull blocked by `firmware/sdkconfig` | Preserve the local change with a targeted stash or commit before pulling; do not overwrite the v0.8 Bluetooth config with an older file. |
| Display works but touch doesn't | Check for a CST816T initialization error, I²C address `0x15`, board pinout, and physical connection. |
| Camera stays `WAITING FOR CAMERA` | Check both boards are powered, TX/RX are crossed, GND is shared, camera firmware is flashed, and the correct console/UART configuration is active. |
| Camera reports sensor error | Verify GC2145 PID, its ribbon connection, tested pin map, PSRAM and XCLK configuration. |
| Audio shows `NO SIGNAL` | Verify microphone wiring and GPIO2 extension contact; floating data lines are not reliable physical-presence indicators. |
| MCP23017 says `NOT DETECTED` | Confirm actual MCP23017 board, 3.3 V, I²C address `0x20`, reset/pull-ups, and SCL/SDA wiring. |
| BLE SCAN does not start | Exit or cancel Music HID pairing first; music mode reserves the BLE role/connection state. |
| Phone cannot find `MODULINK Music` | Press PAIR PHONE, check Android Bluetooth settings, inspect ESP-IDF advertising logs; discoverability depends on firmware state and phone compatibility. |
| Music screen reports `NOT READY` | A paired HID link is not yet ready for media reports (encryption/notification subscription may be incomplete). Check phone-side pairing and controller logs. |

For detailed subsystem instructions consult [`docs/`](docs/) and [`camera/README.md`](camera/README.md).

---

## 12. Safety, Contributions & License

### Hardware and radio safety

- Power off the boards before wiring or swapping modules; **no live hot-plug** capability is specified.
- Respect **3.3 V GPIO limits**, check polarity, and avoid shorting breakout power rails.
- Preserve a common UART ground while keeping the prototype's separate USB power arrangement.
- Do not connect **5 V UART** to ESP32 GPIO or attach the microphone to the GPIO0/BOOT test pad.
- Use Wi-Fi/BLE functions only on networks and devices you own or have permission to access. This repository does **not** implement wireless disruption features.
- Do not commit Wi-Fi passwords, pairing secrets, captured user images, or other private test data.

### Contributing

Contributions that improve electrical documentation, driver boundaries, reproducible ESP-IDF builds, testing, or the UI are welcome. Please identify the **board revision**, **ESP-IDF version**, **branch/commit**, **wiring**, and **actual test result** when reporting hardware findings. Distinguish simulated/host tests from physical validation.

### License

Distributed under the **MIT License**. See [`LICENSE`](LICENSE).

---

<div align="center">

**MODULINK — Build the core. Extend the capability. Keep the interfaces honest.**

[Repository](https://github.com/Aditya-230707/Modulink) · [v0.8 Development Branch](https://github.com/Aditya-230707/Modulink/tree/feature/modulink-v08-music) · [Technical Documentation](docs/)

</div>

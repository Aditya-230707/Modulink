# MODULINK v0.5 — module detection bench test

## Base wiring (USB power only when testing)

Use an MCP23017 breakout, **not PCF8575 or TCA9548A**. Confirm its actual pin labels and address jumper configuration before wiring. Disconnect USB and any battery before changing connections. Use 3.3 V logic and power on both ends. Do not connect 5 V pull-ups to the shared bus.

| Waveshare extension | MCP23017 |
|---|---|
| 3V3 | VCC / VDD |
| GND | GND / VSS |
| GPIO10 / SCL | SCL |
| GPIO11 / SDA | SDA |

Set A0/A1/A2 low (address 0x20). RESET must be held high at 3.3 V (check the breakout's built-in pull-up). Use existing 3.3 V I2C pull-ups if present; do not add redundant pull-ups blindly. Touch, RTC and IMU remain on the same I2C bus. No multiplexer is needed for this prototype at these distinct addresses.

## Module ID and demo pins

The MCP23017 internal pull-ups make unconnected GPA0–2 read high. A passive jumper to ground encodes low. These pins are inputs only. Connect **only** listed ID contacts to GND; leave the other ID contacts unconnected. Confirm connector numbering before wiring.

| Module | GPA2 GPA1 GPA0 | Ground these pins | Driver status |
|---|---|---|---|
| No module | 111 | None | — |
| Camera | 001 | GPA2, GPA1 | ID only |
| Audio | 010 | GPA2, GPA0 | ID only |
| Microphone | 011 | GPA2 | ID only |
| LED demo | 100 | GPA1, GPA0 | GPB0 output |
| Button demo | 101 | GPA1 | GPB1 input |
| Reserved | 000 or 110 | Not used | Unknown |

Demo connector contacts: GND, GPA0, GPA1, GPA2, GPB0, GPB1. No extra module power required for these two passive demos. LED demo: GPB0 → 1 kΩ resistor → LED anode; LED cathode → GND. Button demo: momentary normally-open button between GPB1 and GND. Internal input pull-up enabled. Hold for at least half a second to observe pressed state. Use only one module at once; no camera/audio circuits are driven by this version.

## Acceptance test

1. With no expander, flash and open Modules: NOT DETECTED. Touch and wireless menus should still work.
2. Disconnect USB/battery. Wire base expander, then restore power. Open Modules: MCP23017 READY / NO MODULE.
3. Power off; attach LED demo with correct straps. Power on; wait for stable ID. Tap LED control and observe actual LED on/off.
4. Power off; attach button demo instead. Power on; verify button press/release on screen.
5. Power off; remove module; power on; verify NO MODULE.
6. Check camera/audio/mic ID straps without connecting their actual electronics. Expect ID OK - DRIVER PENDING.
7. Check that Home, Back and Wireless remain usable. No connection test required for module demo.

The controller polls at 250 ms and requires three identical readings to accept an ID. Safe powered-off exchange is the supported workflow, not hot-plug. Driver state is volatile and no module information is simulated.

References: [Waveshare pinout](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.69), [MCP23017 datasheet](https://ww1.microchip.com/downloads/aemDocuments/documents/APID/ProductDocuments/DataSheets/MCP23017-Data-Sheet-DS20001952.pdf).

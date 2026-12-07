# CLAUDE.md

Room presence sensor: **Seeed XIAO ESP32-C6** + **HLK-LD2410C** 24 GHz radar, exposed as a
**Matter Occupancy Sensor over Wi-Fi** so Alexa (preferred) or SmartThings can drive routines.

## Working with the user
- Built **incrementally**, one learning step at a time. Explain the *why* (protocols, pins,
  trade-offs) as well as the code. The user is new to these radar modules.
- Each step gets its own sketch folder plus a guide in `docs/`. Keep the guides in sync
  with the code: settings, serial output examples, troubleshooting tables.
- The hardware is a **LD2410C**, not an LD2450. Early work assumed an LD2450 and was replaced.
- Decided: **Wi-Fi, not Thread**, for now. Mains/USB power; battery was ruled out
  because the radar draws about 80 mA continuously.

## Layout
```
firmware/01_presence_serial/   Step 1: radar -> USB serial only (learning sketch)
firmware/02_matter_occupancy/  Step 2: current firmware. Wi-Fi setup portal + Matter occupancy sensor
  LD2410.h/.cpp     radar UART frame parser (no Arduino deps)
  WifiSetup.h/.cpp  Wi-Fi state machine + captive-portal pairing mode
  SetupPage.h       static HTML/JS setup page (fetches /networks JSON, POSTs /save)
test/test_ld2410.cpp           host-side parser unit test
docs/                          wiring.svg, step guides
build/                         scratch output (git-ignored), e.g. setup page preview
```
`LD2410.h/.cpp` is **copied** into each sketch folder, because Arduino can't share files
across sketch folders. When you change the parser, change every copy and check with `diff`.

## Hardware / pins (XIAO ESP32-C6)
| Signal | Pin |
|---|---|
| LD2410C VCC | 5V (the radar needs 5 V; its logic is 3.3 V) |
| LD2410C TX → ESP RX | D7 / GPIO17 (UART1) |
| LD2410C RX ← ESP TX | D6 / GPIO16 (UART1) |
| LD2410C OUT | D10 / GPIO18 (HIGH = presence) |
| User LED | GPIO15, active-low |
| BOOT button | GPIO9, LOW when pressed |

GPIO16/17 are the C6's default UART0 pins, so **USB CDC On Boot must be Enabled**
(`Serial` = USB). The sketches `#error` if it isn't.

## LD2410 protocol (as parsed)
- UART 256000 8N1. Frame: `F4 F3 F2 F1` | len (u16 LE) | data | `F8 F7 F6 F5`.
- Basic data (len 13): `02 AA state movCm(u16) movEnergy stillCm(u16) stillEnergy detectCm(u16) 55 00`.
  The state byte: 0 = none, 1 = moving, 2 = still, 3 = both. Engineering mode (type `01`) is
  longer and also parses.
- The radar has its own ~5 s "unmanned duration". The firmware adds `kHoldMs`.

## Step 2 behaviour (keep these when editing)
- Wi-Fi credentials live in `Preferences` namespace `wifi` (`ssid`, `pass`, `pairing` flag).
  `WiFi.persistent(false)`.
- No saved network → **pairing mode**: open SoftAP `PresenceSensor-XXXX`, DNS captive portal,
  web page with networks sorted by RSSI. Saving stores the network and reboots.
- **4** consecutive failed attempts (20 s each) → pairing mode. Once Matter is running, this
  goes through a reboot with the `pairing` flag.
- Pairing mode times out after **10 min with no station connected**. Then it retries the
  saved network, or goes offline if none is saved.
- LED: blinking 2 Hz = pairing mode, solid = connecting, off = connected/offline. The LED no
  longer shows occupancy.
- BOOT: hold 3 s → Wi-Fi pairing mode. Hold 10 s → factory reset (Wi-Fi + Matter
  decommission + NVS erase).
- `Matter.begin()` is called only after Wi-Fi first connects.
  `occupancySensor.setOccupancy()` is sent on every occupancy change.
- Tuning: `kMaxRangeCm = 600` (raised from 400 for a large bedroom; that fixed coverage),
  `kHoldMs = 5000`, `kPrintEveryMs = 10000`.

## Build & test
- **Arduino IDE**, esp32 core **3.x** (Espressif). Board `XIAO_ESP32C6`, USB CDC On Boot =
  Enabled, Partition Scheme = **Huge APP (3MB No OTA/1MB SPIFFS)** (Matter needs it).
- There is **no arduino-cli/PlatformIO on this Mac**, so firmware can't be compiled here. The
  user compiles and flashes. Say clearly when code is unverified on hardware.
- Matter API used: `MatterOccupancySensor::begin/setOccupancy`, `Matter.begin`,
  `isDeviceCommissioned`, `getManualPairingCode`, `getOnboardingQRCodeUrl`, `decommission`.
  These are taken from the upstream `libraries/Matter/src` headers. Prefer long-standing APIs
  over very new ones.
- Parser unit test. The default CLT SDK on this Mac is broken for C++, so pin the macOS 15 SDK:
  ```bash
  SDK=/Library/Developer/CommandLineTools/SDKs/MacOSX15.sdk; clang++ -std=c++17 -Wall -Wextra -isysroot $SDK -nostdinc++ -isystem $SDK/usr/include/c++/v1 -I firmware/02_matter_occupancy test/test_ld2410.cpp firmware/02_matter_occupancy/LD2410.cpp -o build/test_ld2410 && build/test_ld2410
  ```
- Setup page preview: extract the `R"HTML(...)HTML"` string from `SetupPage.h` into
  `build/`, stub `fetch`, and open it in the browser at mobile size.

## Possible next steps (discussed, not done)
- Configure LD2410C gate sensitivities / max gates over UART from the ESP32, plus an
  engineering-mode diagnostic that prints per-gate energy.
- Two radars or two units for large or L-shaped rooms.
- Thread instead of Wi-Fi (needs a Thread border router; deferred).

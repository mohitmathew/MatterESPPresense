// Step 2: HLK-LD2410C presence sensor as a Matter Occupancy Sensor (Alexa / SmartThings).
//
// Board : Seeed Studio XIAO ESP32C6  (Arduino core "esp32" by Espressif, v3.x)
// Radar : HLK-LD2410C 24 GHz, UART 256000 baud
//
// Same wiring and presence logic as step 1, plus:
//   - Wi-Fi setup from your phone (see WifiSetup.h): the board makes a hotspot
//     with a setup page the first time, or after 4 failed connection attempts.
//   - Once on Wi-Fi, a Matter Occupancy Sensor that Alexa shows as a motion sensor.
//
// LED (yellow, next to USB-C):
//   blinking 2x/second = Wi-Fi pairing mode     solid on = connecting to Wi-Fi
//   off                = connected (or offline)
//
// BOOT button (hold, then release):
//   3 s  -> Wi-Fi pairing mode (pick a different network)
//   10 s -> full factory reset (forget Wi-Fi AND Alexa/Matter pairing)
//
// Arduino IDE settings:
//   Tools -> Board            -> XIAO_ESP32C6
//   Tools -> USB CDC On Boot  -> Enabled
//   Tools -> Partition Scheme -> Huge APP (3MB No OTA/1MB SPIFFS)   (Matter is big)
//   Serial Monitor @ 115200

#include <Matter.h>
#include <nvs_flash.h>
#include "LD2410.h"
#include "WifiSetup.h"

#if !ARDUINO_USB_CDC_ON_BOOT
#error "Enable Tools -> USB CDC On Boot -> Enabled (Serial must be the USB port, not GPIO16/17)."
#endif

// ---------------- Pins ----------------
constexpr int kRadarRxPin  = 17;  // D7:  ESP receives here  <- LD2410C TX
constexpr int kRadarTxPin  = 16;  // D6:  ESP transmits here -> LD2410C RX
constexpr int kRadarOutPin = 18;  // D10: LD2410C OUT (HIGH = presence)
constexpr int kBootButton  = 9;   // XIAO ESP32-C6 BOOT button (LOW when pressed)
#ifdef LED_BUILTIN
constexpr int kLedPin = LED_BUILTIN;
#else
constexpr int kLedPin = 15;       // XIAO ESP32-C6 user LED
#endif
constexpr uint32_t kRadarBaud = 256000;

// ---------------- Tuning knobs ----------------
constexpr uint16_t kMaxRangeCm       = 600;     // ignore targets farther than this
constexpr uint32_t kHoldMs           = 5000;    // stay occupied this long after last detection
constexpr uint32_t kPrintEveryMs     = 10000;   // status line interval
constexpr uint32_t kNoDataWarnMs     = 2000;    // radar silent this long => warn
constexpr uint32_t kPairingHoldMs    = 3000;    // hold BOOT => Wi-Fi pairing mode
constexpr uint32_t kFactoryResetMs   = 10000;   // hold BOOT => factory reset
constexpr uint32_t kMatterHintMs     = 60000;   // re-print Matter code while unpaired

// ---------------- Objects ----------------
MatterOccupancySensor occupancySensor;
WifiSetup wifi;
HardwareSerial RadarSerial(1);  // UART1
ld2410::Parser parser;
ld2410::Report last{};

// ---------------- State ----------------
bool     occupied        = false;
uint32_t lastSeenMs      = 0;
uint32_t lastFrameMs     = 0;
uint32_t lastPrintMs     = 0;
uint32_t framesThisSec   = 0;
uint32_t frameRate       = 0;
uint32_t rateWindowMs    = 0;
bool     warnedNoData    = false;
bool     matterStarted   = false;
bool     wasCommissioned = false;
uint32_t lastMatterHintMs = 0;
uint32_t buttonDownMs    = 0;
uint8_t  buttonStage     = 0;   // 0 none, 1 past 3 s, 2 past 10 s

static bool personInRange(const ld2410::Report& r) {
  return (r.hasMoving() && r.moving_cm <= kMaxRangeCm) ||
         (r.hasStill()  && r.still_cm  <= kMaxRangeCm);
}

static const char* matterStatus() {
  if (!matterStarted) return "waiting for Wi-Fi";
  return Matter.isDeviceCommissioned() ? "paired" : "not paired";
}

static void printMatterPairingInfo() {
  Serial.println();
  Serial.println("------------- MATTER: NOT PAIRED YET -------------");
  Serial.println("Add it in the Alexa app: Devices -> + -> Add Device -> Matter.");
  Serial.printf ("Manual pairing code : %s\n", Matter.getManualPairingCode().c_str());
  Serial.printf ("QR code (open in a browser, then scan it with the app):\n  %s\n",
                 Matter.getOnboardingQRCodeUrl().c_str());
  Serial.println("--------------------------------------------------");
}

static void printReport(const ld2410::Report& r) {
  Serial.printf("[%7lu ms] %-8s | %2u fps | radar: %-12s | OUT: %-4s | Wi-Fi: %s | Matter: %s\n",
                (unsigned long)millis(), occupied ? "OCCUPIED" : "vacant",
                (unsigned)frameRate, ld2410::stateName(r.state),
                digitalRead(kRadarOutPin) ? "HIGH" : "low", wifi.stateName(), matterStatus());
  if (r.hasMoving())
    Serial.printf("    moving: %4u cm  energy %3u%s\n", r.moving_cm, r.moving_energy,
                  r.moving_cm <= kMaxRangeCm ? "" : "  (out of range, ignored)");
  if (r.hasStill())
    Serial.printf("    still : %4u cm  energy %3u%s\n", r.still_cm, r.still_energy,
                  r.still_cm <= kMaxRangeCm ? "" : "  (out of range, ignored)");
}

// Forget Wi-Fi and the Matter pairing, then reboot into Wi-Fi pairing mode.
static void factoryReset() {
  Serial.println("\n*** FACTORY RESET: forgetting Wi-Fi and Matter pairing ***");
  Serial.println("Also remove the old device from the Alexa app.");
  Serial.flush();
  wifi.forget();
  if (matterStarted) Matter.decommission();  // clears Matter fabrics (may reboot by itself)
  WiFi.disconnect(true);
  nvs_flash_erase();                          // wipe everything else stored in flash
  ESP.restart();
}

// BOOT button: act on release so 3 s and 10 s holds can be told apart.
static void checkButton(uint32_t now) {
  const bool down = digitalRead(kBootButton) == LOW;
  if (down) {
    if (buttonDownMs == 0) buttonDownMs = now;
    const uint32_t held = now - buttonDownMs;
    if (buttonStage < 1 && held >= kPairingHoldMs) {
      buttonStage = 1;
      Serial.println("BOOT held 3 s: release now for Wi-Fi pairing mode, keep holding for factory reset...");
    }
    if (buttonStage < 2 && held >= kFactoryResetMs) {
      buttonStage = 2;
      Serial.println("BOOT held 10 s: release now for FACTORY RESET.");
    }
    return;
  }
  if (buttonDownMs == 0) return;  // wasn't pressed
  const uint8_t stage = buttonStage;
  buttonDownMs = 0;
  buttonStage = 0;
  if (stage == 2) factoryReset();
  else if (stage == 1) wifi.requestPairing();
}

// Start Matter the first time Wi-Fi comes up.
static void startMatterOnce() {
  if (matterStarted || !wifi.isConnected()) return;
  Matter.begin();
  matterStarted = true;
  wifi.setNetworkInUse();
  occupancySensor.setOccupancy(occupied);

  wasCommissioned = Matter.isDeviceCommissioned();
  if (wasCommissioned) {
    Serial.println("Matter: already paired. Reporting occupancy to your hub.");
  } else {
    printMatterPairingInfo();
    lastMatterHintMs = millis();
  }
}

static void checkMatterPairing(uint32_t now) {
  if (!matterStarted) return;
  const bool commissioned = Matter.isDeviceCommissioned();
  if (commissioned && !wasCommissioned) {
    Serial.println("\n*** Paired with a Matter hub! Occupancy is now visible in the app. ***");
    occupancySensor.setOccupancy(occupied);
  }
  wasCommissioned = commissioned;
  if (!commissioned && wifi.isConnected() && now - lastMatterHintMs >= kMatterHintMs) {
    lastMatterHintMs = now;
    printMatterPairingInfo();
  }
}

void setup() {
  Serial.begin(115200);
  for (uint32_t t0 = millis(); !Serial && millis() - t0 < 3000;) delay(10);

  pinMode(kRadarOutPin, INPUT_PULLDOWN);
  pinMode(kBootButton, INPUT_PULLUP);

  RadarSerial.setRxBufferSize(1024);
  RadarSerial.begin(kRadarBaud, SERIAL_8N1, kRadarRxPin, kRadarTxPin);

  Serial.println();
  Serial.println("=== LD2410C presence: step 2 (Wi-Fi setup + Matter occupancy sensor) ===");

  // The Matter endpoint is created now; the Matter stack starts once Wi-Fi is up.
  occupancySensor.begin(false);

  WifiSetup::Config cfg;
  cfg.ledPin = kLedPin;
  cfg.ledActiveLow = true;  // XIAO user LED lights when the pin is LOW
  wifi.begin(cfg);
}

void loop() {
  const uint32_t now = millis();

  // 1) Read radar frames (runs in every Wi-Fi state, even pairing mode).
  while (RadarSerial.available()) {
    ld2410::Report r;
    if (!parser.push(static_cast<uint8_t>(RadarSerial.read()), r)) continue;
    last        = r;
    lastFrameMs = now;
    ++framesThisSec;
    if (warnedNoData) {
      Serial.println("Radar data is flowing again.");
      warnedNoData = false;
    }
    if (personInRange(r)) lastSeenMs = now;
  }

  // 2) Occupancy decision. On change, log it and tell Matter.
  const bool nowOccupied = (lastSeenMs != 0) && (now - lastSeenMs < kHoldMs);
  if (nowOccupied != occupied) {
    occupied = nowOccupied;
    if (matterStarted) occupancySensor.setOccupancy(occupied);
    Serial.printf("\n>>> ROOM %s%s <<<\n", occupied ? "OCCUPIED" : "VACANT",
                  matterStarted ? "  (sent to Matter)" : "");
    printReport(last);
  }

  // 3) Wi-Fi, Matter and button housekeeping.
  wifi.loop();
  startMatterOnce();
  checkMatterPairing(now);
  checkButton(now);

  // 4) Frame rate, no-data warning, periodic status.
  if (now - rateWindowMs >= 1000) {
    frameRate = framesThisSec; framesThisSec = 0; rateWindowMs = now;
  }
  if (!warnedNoData && now - lastFrameMs > kNoDataWarnMs) {
    warnedNoData = true;
    Serial.printf("WARNING: no frames from radar (bad frames: %lu). "
                  "Check VCC->5V, GND, and LD2410C TX -> D7.\n",
                  (unsigned long)parser.badFrames());
  }
  if (now - lastPrintMs >= kPrintEveryMs && !warnedNoData) {
    lastPrintMs = now;
    printReport(last);
  }
}

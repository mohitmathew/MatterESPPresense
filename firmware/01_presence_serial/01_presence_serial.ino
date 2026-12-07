// Step 1 — HLK-LD2410C presence detection, printed to the USB serial monitor.
//
// Board : Seeed Studio XIAO ESP32C6  (Arduino core "esp32" by Espressif, v3.x)
// Radar : HLK-LD2410C 24 GHz, UART 256000 baud
//
// Wiring (see docs/wiring.svg):
//   LD2410C VCC -> XIAO 5V
//   LD2410C GND -> XIAO GND
//   LD2410C TX  -> XIAO D7  (GPIO17)  radar talks, ESP listens
//   LD2410C RX  -> XIAO D6  (GPIO16)  ESP talks, radar listens (unused for now)
//   LD2410C OUT -> XIAO D10 (GPIO18)  HIGH while the radar sees someone
//
// Arduino IDE: Tools -> "USB CDC On Boot" -> Enabled, then Serial Monitor @ 115200.

#include "LD2410.h"

// The ESP32-C6's UART0 defaults to GPIO16/17 — the same pins we use for the
// radar. With "USB CDC On Boot" enabled, `Serial` is the USB port instead and
// UART0 stays free, so we can hand GPIO16/17 to the radar on UART1.
#if !ARDUINO_USB_CDC_ON_BOOT
#error "Enable Tools -> USB CDC On Boot -> Enabled (Serial must be the USB port, not GPIO16/17)."
#endif

// ---------------- Pins ----------------
constexpr int kRadarRxPin = 17;  // D7:  ESP receives here  <- LD2410C TX
constexpr int kRadarTxPin = 16;  // D6:  ESP transmits here -> LD2410C RX
constexpr int kRadarOutPin = 18; // D10: LD2410C OUT (HIGH = presence)
constexpr uint32_t kRadarBaud = 256000;

// ---------------- Tuning knobs ----------------
// Ignore anything farther than this (walls, people in the hallway, ...).
constexpr uint16_t kMaxRangeCm = 400;
// How long the room stays "occupied" after the last detection. The radar
// already holds presence for ~5 s itself (its "unmanned duration" setting);
// this adds a little more so a brief dropout doesn't flip the room to vacant.
constexpr uint32_t kHoldMs = 5000;
// How often to print the live readings.
constexpr uint32_t kPrintEveryMs = 10000;
// Warn if the radar goes quiet for this long (usually a wiring problem).
constexpr uint32_t kNoDataWarnMs = 2000;

// ---------------- State ----------------
HardwareSerial RadarSerial(1);   // UART1
ld2410::Parser parser;
ld2410::Report last{};

bool     occupied      = false;
uint32_t lastSeenMs    = 0;   // last time someone was detected within range
uint32_t lastFrameMs   = 0;   // last time any valid frame arrived
uint32_t lastPrintMs   = 0;
uint32_t framesThisSec = 0;
uint32_t frameRate     = 0;
uint32_t rateWindowMs  = 0;
bool     warnedNoData  = false;

static void setLed(bool on) {
#ifdef LED_BUILTIN
  digitalWrite(LED_BUILTIN, on ? LOW : HIGH);  // XIAO user LED is active-low
#endif
}

// Someone counts if the radar reports a moving or still target within range.
static bool personInRange(const ld2410::Report& r) {
  return (r.hasMoving() && r.moving_cm <= kMaxRangeCm) ||
         (r.hasStill()  && r.still_cm  <= kMaxRangeCm);
}

static void printReport(const ld2410::Report& r) {
  Serial.printf("[%7lu ms] %-8s | %2u fps | radar: %-12s | OUT pin: %s\n",
                (unsigned long)millis(), occupied ? "OCCUPIED" : "vacant",
                (unsigned)frameRate, ld2410::stateName(r.state),
                digitalRead(kRadarOutPin) ? "HIGH" : "low");
  if (r.hasMoving())
    Serial.printf("    moving: %4u cm  energy %3u%s\n", r.moving_cm, r.moving_energy,
                  r.moving_cm <= kMaxRangeCm ? "" : "  (out of range, ignored)");
  if (r.hasStill())
    Serial.printf("    still : %4u cm  energy %3u%s\n", r.still_cm, r.still_energy,
                  r.still_cm <= kMaxRangeCm ? "" : "  (out of range, ignored)");
}

void setup() {
  Serial.begin(115200);
  // Wait up to 3 s for the Serial Monitor so we don't miss the banner.
  for (uint32_t t0 = millis(); !Serial && millis() - t0 < 3000;) delay(10);

#ifdef LED_BUILTIN
  pinMode(LED_BUILTIN, OUTPUT);
#endif
  setLed(false);
  pinMode(kRadarOutPin, INPUT_PULLDOWN);  // reads low if OUT is not connected

  RadarSerial.setRxBufferSize(1024);  // 256 kbaud fills the default buffer fast
  RadarSerial.begin(kRadarBaud, SERIAL_8N1, kRadarRxPin, kRadarTxPin);

  Serial.println();
  Serial.println("=== LD2410C presence — step 1 (serial only) ===");
  Serial.printf("Radar UART1 @ %lu baud, RX=GPIO%d (D7), TX=GPIO%d (D6), OUT=GPIO%d (D10)\n",
                (unsigned long)kRadarBaud, kRadarRxPin, kRadarTxPin, kRadarOutPin);
  Serial.printf("Range limit %u cm, hold time %lu s\n", kMaxRangeCm,
                (unsigned long)(kHoldMs / 1000));
  Serial.println("Waiting for radar frames...");
}

void loop() {
  const uint32_t now = millis();

  // 1) Drain every byte the radar has sent and parse complete frames.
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

  // 2) Decide occupancy: someone seen recently => occupied.
  const bool nowOccupied = (lastSeenMs != 0) && (now - lastSeenMs < kHoldMs);
  if (nowOccupied != occupied) {
    occupied = nowOccupied;
    setLed(occupied);
    Serial.println(occupied ? "\n>>> ROOM OCCUPIED <<<"
                            : "\n>>> ROOM VACANT (no one seen for hold time) <<<");
    printReport(last);
  }

  // 3) Frame-rate counter (expect ~10 fps).
  if (now - rateWindowMs >= 1000) {
    frameRate     = framesThisSec;
    framesThisSec = 0;
    rateWindowMs  = now;
  }

  // 4) Warn if nothing is arriving.
  if (!warnedNoData && now - lastFrameMs > kNoDataWarnMs) {
    warnedNoData = true;
    Serial.printf("WARNING: no frames from radar (bad frames: %lu). "
                  "Check VCC->5V, GND, and LD2410C TX -> D7.\n",
                  (unsigned long)parser.badFrames());
  }

  // 5) Periodic status print.
  if (now - lastPrintMs >= kPrintEveryMs && !warnedNoData) {
    lastPrintMs = now;
    printReport(last);
  }
}

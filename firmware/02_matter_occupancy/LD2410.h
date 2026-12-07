// LD2410.h — minimal, dependency-free parser for HLK-LD2410 / LD2410B / LD2410C.
//
// Out of the box the radar streams a "report frame" about 10 times per second:
//
//   F4 F3 F2 F1 | LEN (2 B, little-endian) | DATA (LEN bytes) | F8 F7 F6 F5
//   ^ header                                                   ^ tail
//
// In normal ("basic") mode LEN = 13 and DATA is:
//
//   [0]    data type   0x02 = basic, 0x01 = engineering (extra per-gate data)
//   [1]    0xAA        start marker
//   [2]    target state 0 = nobody, 1 = moving, 2 = still, 3 = moving + still
//   [3..4] moving target distance   (cm)
//   [5]    moving target energy     (0..100)
//   [6..7] still target distance    (cm)
//   [8]    still target energy      (0..100)
//   [9..10] detection distance      (cm)
//   [11]   0x55        end marker      (in engineering mode these come after
//   [12]   0x00        check byte       the extra per-gate data)
//
// Unlike a tracking radar it doesn't say *where* left/right a person is —
// it reports whether someone is moving or still, how far away, and how strong
// (how confident) the reflection is. "Still" detection picks up breathing, so
// it keeps seeing a person who is sitting or sleeping.
//
// No Arduino dependency, so it can also be unit-tested on a PC.

#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ld2410 {

enum TargetState : uint8_t {
  kNone        = 0x00,
  kMoving      = 0x01,
  kStill       = 0x02,
  kMovingStill = 0x03,
};

struct Report {
  bool        engineering;     // true if the radar is in engineering mode
  TargetState state;
  uint16_t    moving_cm;
  uint8_t     moving_energy;
  uint16_t    still_cm;
  uint8_t     still_energy;
  uint16_t    detect_cm;

  bool hasMoving() const { return state & kMoving; }
  bool hasStill()  const { return state & kStill; }
};

const char* stateName(TargetState s);

// Feed bytes one at a time from the UART. Whenever a complete, well-formed
// report frame has arrived, push() returns true and `out` is filled in.
// Anything else on the line (command ACKs, noise) is skipped.
class Parser {
 public:
  bool push(uint8_t b, Report& out);
  uint32_t badFrames() const { return bad_frames_; }

 private:
  static constexpr size_t kMaxData = 64;  // engineering frames are ~35 bytes
  enum Phase { kHeader, kLength, kData, kTail } phase_ = kHeader;
  uint8_t  data_[kMaxData];
  size_t   idx_ = 0;
  uint16_t len_ = 0;
  uint32_t bad_frames_ = 0;

  void reset() { phase_ = kHeader; idx_ = 0; }
  bool decode(Report& out);
};

}  // namespace ld2410

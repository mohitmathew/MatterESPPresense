#include "LD2410.h"

namespace ld2410 {

static const uint8_t kFrameHead[4] = {0xF4, 0xF3, 0xF2, 0xF1};
static const uint8_t kFrameTail[4] = {0xF8, 0xF7, 0xF6, 0xF5};

const char* stateName(TargetState s) {
  switch (s) {
    case kNone:        return "nobody";
    case kMoving:      return "moving";
    case kStill:       return "still";
    case kMovingStill: return "moving+still";
  }
  return "?";
}

static uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

bool Parser::push(uint8_t b, Report& out) {
  switch (phase_) {
    case kHeader:
      // Hunt for F4 F3 F2 F1 one byte at a time.
      if (b == kFrameHead[idx_]) {
        if (++idx_ == sizeof(kFrameHead)) { phase_ = kLength; idx_ = 0; }
      } else {
        idx_ = (b == kFrameHead[0]) ? 1 : 0;  // this byte may start a new header
      }
      return false;

    case kLength:
      data_[idx_++] = b;
      if (idx_ == 2) {
        len_ = le16(data_);
        if (len_ < 13 || len_ > kMaxData) { ++bad_frames_; reset(); return false; }
        phase_ = kData; idx_ = 0;
      }
      return false;

    case kData:
      data_[idx_++] = b;
      if (idx_ == len_) { phase_ = kTail; idx_ = 0; }
      return false;

    case kTail:
      if (b != kFrameTail[idx_]) { ++bad_frames_; reset(); return false; }
      if (++idx_ < sizeof(kFrameTail)) return false;
      reset();
      if (decode(out)) return true;
      ++bad_frames_;
      return false;
  }
  return false;
}

bool Parser::decode(Report& out) {
  const uint8_t type = data_[0];
  if ((type != 0x01 && type != 0x02) || data_[1] != 0xAA) return false;
  if (data_[len_ - 2] != 0x55) return false;  // in-frame end marker

  out.engineering   = (type == 0x01);
  out.state         = static_cast<TargetState>(data_[2] & 0x03);
  out.moving_cm     = le16(&data_[3]);
  out.moving_energy = data_[5];
  out.still_cm      = le16(&data_[6]);
  out.still_energy  = data_[8];
  out.detect_cm     = le16(&data_[9]);
  return true;
}

}  // namespace ld2410

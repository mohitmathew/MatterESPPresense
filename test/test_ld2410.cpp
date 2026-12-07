// Host-side test for the LD2410 parser (no hardware needed).
//   c++ -std=c++17 -I firmware/01_presence_serial test/test_ld2410.cpp \
//       firmware/01_presence_serial/LD2410.cpp -o /tmp/test_ld2410 && /tmp/test_ld2410
#include <cassert>
#include <cstdio>
#include <vector>
#include "LD2410.h"

using namespace ld2410;
using Bytes = std::vector<uint8_t>;

static Bytes wrap(const Bytes& data) {
  Bytes f = {0xF4, 0xF3, 0xF2, 0xF1,
             static_cast<uint8_t>(data.size() & 0xFF), static_cast<uint8_t>(data.size() >> 8)};
  f.insert(f.end(), data.begin(), data.end());
  f.insert(f.end(), {0xF8, 0xF7, 0xF6, 0xF5});
  return f;
}

// Basic-mode frame: state, moving cm/energy, still cm/energy, detect cm.
static Bytes basic(uint8_t state, uint16_t mcm, uint8_t me, uint16_t scm, uint8_t se, uint16_t dcm) {
  return wrap({0x02, 0xAA, state,
               static_cast<uint8_t>(mcm), static_cast<uint8_t>(mcm >> 8), me,
               static_cast<uint8_t>(scm), static_cast<uint8_t>(scm >> 8), se,
               static_cast<uint8_t>(dcm), static_cast<uint8_t>(dcm >> 8),
               0x55, 0x00});
}

static int feed(Parser& p, const Bytes& bytes, Report& out) {
  int n = 0;
  for (uint8_t b : bytes) n += p.push(b, out) ? 1 : 0;
  return n;
}

int main() {
  // 1) Basic frame: person sitting still at 1.20 m, also moving at 0.85 m.
  {
    Parser p; Report r{};
    assert(feed(p, basic(0x03, 85, 60, 120, 45, 120), r) == 1);
    assert(r.state == kMovingStill && r.hasMoving() && r.hasStill());
    assert(r.moving_cm == 85 && r.moving_energy == 60);
    assert(r.still_cm == 120 && r.still_energy == 45);
    assert(r.detect_cm == 120 && !r.engineering);
  }

  // 2) Empty room.
  {
    Parser p; Report r{};
    assert(feed(p, basic(0x00, 0, 0, 0, 0, 0), r) == 1);
    assert(r.state == kNone && !r.hasMoving() && !r.hasStill());
  }

  // 3) Garbage (including a stray F4 and a command ACK header) before a frame is skipped.
  {
    Parser p; Report r{};
    Bytes s = {0x00, 0xF4, 0xF4, 0xF3, 0x11, 0xFD, 0xFC, 0xFB, 0xFA};
    Bytes f = basic(0x02, 0, 0, 300, 70, 300);
    s.insert(s.end(), f.begin(), f.end());
    assert(feed(p, s, r) == 1);
    assert(r.state == kStill && r.still_cm == 300);
  }

  // 4) Corrupted tail is rejected; the following good frame still parses.
  {
    Parser p; Report r{};
    Bytes bad = basic(0x01, 50, 90, 0, 0, 50); bad.back() = 0x00;
    Bytes s = bad;
    Bytes good = basic(0x01, 77, 90, 0, 0, 77);
    s.insert(s.end(), good.begin(), good.end());
    assert(feed(p, s, r) == 1);
    assert(r.moving_cm == 77 && p.badFrames() == 1);
  }

  // 5) Engineering-mode frame (longer, extra per-gate data) still yields basic fields.
  {
    Parser p; Report r{};
    Bytes d = {0x01, 0xAA, 0x01, 0x64, 0x00, 0x50, 0x00, 0x00, 0x00, 0x64, 0x00};
    d.push_back(8); d.push_back(8);              // max moving / still gate
    for (int i = 0; i < 18; ++i) d.push_back(i); // per-gate energies
    d.insert(d.end(), {0x00, 0x00, 0x55, 0x00}); // padding + end marker + check
    assert(feed(p, wrap(d), r) == 1);
    assert(r.engineering && r.state == kMoving && r.moving_cm == 100 && r.moving_energy == 80);
  }

  // 6) Back-to-back stream.
  {
    Parser p; Report r{};
    Bytes s;
    for (int i = 0; i < 10; ++i) { Bytes f = basic(0x02, 0, 0, 100 + i, 50, 100 + i); s.insert(s.end(), f.begin(), f.end()); }
    assert(feed(p, s, r) == 10);
    assert(r.still_cm == 109);
  }

  std::puts("All LD2410 parser tests passed.");
  return 0;
}

#pragma once
#include <stdint.h>

// Only reuse a known HIGH on resets where the ESP8266 SDK preserves GPIO.
// The caller allocates a checksummed RTC preference, never a flash slot.
constexpr uint32_t U2_HIGH_MARKER = 0x55324849;
inline bool resume_high(uint32_t reason, uint32_t marker) {
  return marker == U2_HIGH_MARKER &&
         (reason == REASON_EXCEPTION_RST || reason == REASON_SOFT_WDT_RST || reason == REASON_SOFT_RESTART);
}

// GPIO0 is shared with the setup button. It carries no direction bit.
// Call pressed/released on inverted GPIO0 edges and clear after 4 s idle.
class U2Guard {
 public:
  void pressed(uint32_t now) {
    if (!in_band(now - edge_)) pulses_ = 0;
    edge_ = now;
    active_ = true;
    pending_ = false;
  }

  bool released(uint32_t now, bool command) {
    const bool valid = active_ && in_band(now - edge_);
    active_ = false;
    edge_ = now;
    if (!valid) pulses_ = 0;
    if (consumed_ || !valid) return false;
    if (pulses_ < 3) ++pulses_;
    // Require extra evidence before driving GPIO12 low (possible shutdown).
    pending_ = pulses_ >= (command ? 3 : 2);
    return pending_;
  }

  // A new press cancels the 50 ms confirmation in the caller.
  bool confirm(uint32_t now, bool expected, bool command) {
    const uint32_t elapsed = now - edge_;
    if (!pending_ || command != expected || elapsed < 50 || elapsed > 140) return false;
    pending_ = false;
    consumed_ = true;
    return true;
  }

 private:
  static bool in_band(uint32_t ms) { return ms >= 160 && ms <= 240; }
  uint32_t edge_{0};
  uint8_t pulses_{0};
  bool active_{false};
  bool pending_{false};
  bool consumed_{false};
};

inline U2Guard u2_guard;

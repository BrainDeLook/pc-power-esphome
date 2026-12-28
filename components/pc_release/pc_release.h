#pragma once
#include "esphome/components/update/update_entity.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/core/component.h"

namespace esphome::pc_release {
// Little-endian, signed as a fixed 64-byte message. A distinct magic binds the hardware family.
struct Manifest {
  char magic[4];
  uint32_t sequence;
  uint32_t size;
  char version[20];
  uint8_t digest[32];
};
static_assert(sizeof(Manifest) == 64);

class Release : public update::UpdateEntity, public Component {
 public:
  void configure(uint32_t sequence, switch_::Switch *power, binary_sensor::BinarySensor *ready) {
    sequence_ = sequence;
    power_ = power;
    ready_ = ready;
  }
  void setup() override;
  void check() override;
  void perform(bool force) override;

 protected:
  bool fetch_();
  bool install_();
  bool idle_() const { return ready_->state && !power_->state; }
  uint32_t sequence_;
  switch_::Switch *power_;
  binary_sensor::BinarySensor *ready_;
  Manifest next_{};
  bool busy_{false};
};
}  // namespace esphome::pc_release

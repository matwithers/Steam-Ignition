// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Steam fades the bar out just before it puts the PC to sleep: about nine steps down to 0 in 0.2 s.
// When a sleep or power-off look is due, the bar should go straight to it, so the fade is held back
// until the PC says what it's doing. No ESPHome in here, so it can be tested on a PC.

#include <cstdint>

namespace esphome::lightbar_link {

class FadeHold {
 public:
  static constexpr uint32_t FADE_MS = 450;    // a fade to 0 is over by then; a hand on the slider is slower
  static constexpr uint32_t CHECK_MS = 500;   // so any other dimming shows this much later
  static constexpr uint32_t HOLD_MS = 5000;   // how long to wait for the PC after a fade
  static constexpr uint32_t FADE_STEPS = 4;   // fewer is somebody switching it to 0

  bool active() const { return this->active_; }
  void stop() { this->active_ = false; }

  /// A new, lower brightness. dark: it is 0.
  void dimmed(bool dark, uint32_t now) {
    if (!this->active_) {
      this->active_ = true;
      this->start_ = now;
      this->steps_ = 0;
      this->faded_ = false;
    }
    this->steps_++;
    if (!dark) {
      this->faded_ = false;
    } else if (now - this->start_ <= FADE_MS && this->steps_ >= FADE_STEPS) {
      this->faded_ = true;
    }
  }

  /// Time to show the new brightness after all.
  bool over(uint32_t now) const {
    return this->active_ && now - this->start_ >= (this->faded_ ? HOLD_MS : CHECK_MS);
  }

 protected:
  bool active_{false};
  bool faded_{false};
  uint32_t start_{0};
  uint32_t steps_{0};
};

}  // namespace esphome::lightbar_link

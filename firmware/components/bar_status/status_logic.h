// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Which status animation to show, and when. No ESPHome in here, so it can be tested on a PC.

#include <cstdint>

namespace esphome::bar_status {

enum class Anim : uint8_t { NONE, WAKING, REFUSED, BOOT_FAILED };

static constexpr uint32_t REFUSED_LENGTH_MS = 1800;   // three flashes of 600 ms
static constexpr uint32_t POWER_UP_MS = 1500;         // the bar gets power at about the same time as the PC
static constexpr uint32_t WAKING_MIN_MS = 4000;       // two pulses, however fast the PC is back
static constexpr uint32_t WAKING_NO_BRIDGE_MS = 30000;
static constexpr uint32_t ALIVE_BYTES = 500;          // about four messages: more than power-up noise

class StatusLogic {
 public:
  uint32_t boot_timeout_ms{180000};
  uint32_t wake_timeout_ms{60000};
  uint32_t refused_memory_ms{120000};

  /// Counters from the USB link, and whether this PC has ever run the light bar bridge.
  struct Link {
    uint32_t good_lines;
    uint32_t bytes;
    bool bridge_known;
  };

  void wake_started(uint32_t now) {
    this->waking_ = true;
    this->wake_ms_ = now;
  }

  /// A controller called the PC but isn't allowed to wake it. It calls again and again, so only
  /// restart the flashes once they are well over.
  void refused(uint32_t now) {
    this->refused_pending_ = true;
    this->refused_ms_ = now;
    if (!this->flashed_ || now - this->flash_ms_ >= 10000)
      this->flash_(now);
  }

  void pc_on(uint32_t now, const Link &link) {
    if (this->on_)
      return;
    this->on_ = true;
    this->linked_ = false;
    this->on_ms_ = now;
    this->at_on_ = link;
    // The bar has no power while the PC is off, so a refusal is shown once it does.
    if (this->refused_pending_ && now - this->refused_ms_ < this->refused_memory_ms)
      this->flash_(now + POWER_UP_MS);
    this->refused_pending_ = false;
  }

  void pc_off() {
    if (this->on_)
      this->waking_ = false;
    this->on_ = false;
  }

  Anim update(uint32_t now, const Link &link) {
    if (this->on_ && !this->linked_ &&
        (link.good_lines != this->at_on_.good_lines || link.bytes - this->at_on_.bytes >= ALIVE_BYTES))
      this->linked_ = true;

    const uint32_t on_for = now - this->on_ms_;
    const bool failed =
        this->on_ && !this->linked_ && link.bridge_known && on_for >= this->boot_timeout_ms;

    if (this->waking_) {
      if (!this->on_) {
        this->waking_ = now - this->wake_ms_ < this->wake_timeout_ms;
      } else if (failed || (this->linked_ && on_for >= WAKING_MIN_MS) ||
                 (!link.bridge_known && on_for >= WAKING_NO_BRIDGE_MS)) {
        this->waking_ = false;
      }
    }

    // Negative while a flash is still to come.
    const int32_t flash_for = static_cast<int32_t>(now - this->flash_ms_);
    Anim next = Anim::NONE;
    if (this->flashed_ && flash_for >= 0 && flash_for < static_cast<int32_t>(REFUSED_LENGTH_MS)) {
      next = Anim::REFUSED;
    } else if (failed) {
      next = Anim::BOOT_FAILED;
    } else if (this->waking_) {
      next = Anim::WAKING;
    }
    if (next != this->anim_) {
      this->anim_ = next;
      this->anim_ms_ = now;
    }
    return next;
  }

  uint32_t elapsed(uint32_t now) const { return now - this->anim_ms_; }

 protected:
  void flash_(uint32_t at) {
    this->flashed_ = true;
    this->flash_ms_ = at;
  }

  Anim anim_{Anim::NONE};
  uint32_t anim_ms_{0};
  bool on_{false};
  bool linked_{false};  // heard from the PC since it was switched on
  bool waking_{false};
  bool refused_pending_{false};
  bool flashed_{false};
  uint32_t on_ms_{0};
  uint32_t wake_ms_{0};
  uint32_t refused_ms_{0};
  uint32_t flash_ms_{0};
  Link at_on_{};
};

}  // namespace esphome::bar_status

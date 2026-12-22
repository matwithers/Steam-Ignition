// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Which status animation or look to show, and when. No ESPHome in here, so it can be tested on a PC.

#include <cstdint>

namespace esphome::bar_status {

enum class Anim : uint8_t {
  NONE,
  WAKING,
  REFUSED,
  BOOT_FAILED,
  BLANK,  // dark, while the PC is off or asleep and a look is due when it's back
  // Looks chosen in Home Assistant
  LOOK_POWER_ON,
  LOOK_WAKE,
  LOOK_POWER_OFF,
  LOOK_SLEEP,
};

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
  /// Off: no waking or refused animations. Looks still show.
  bool animations_on{true};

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

  /// look: LOOK_POWER_ON or LOOK_WAKE to show that look until the PC's bridge is heard from (or
  /// 30 s on a PC without it), NONE for no look.
  void pc_on(uint32_t now, const Link &link, Anim look = Anim::NONE) {
    if (this->on_)
      return;
    this->on_ = true;
    this->linked_ = false;
    this->on_ms_ = now;
    this->at_on_ = link;
    this->start_look_ = look;
    if (look != Anim::NONE)
      this->waking_ = false;  // the look takes the place of the blue pulse
    // The bar has no power while the PC is off, so a refusal is shown once it does.
    if (this->refused_pending_ && now - this->refused_ms_ < this->refused_memory_ms)
      this->flash_(now + POWER_UP_MS);
    this->refused_pending_ = false;
  }

  void pc_off() {
    if (this->on_)
      this->waking_ = false;
    this->on_ = false;
    this->start_look_ = Anim::NONE;
  }

  /// Whether a look will show when the PC is back. The bar gets power a moment before the board sees
  /// that the PC is on, so it is kept dark until then rather than flash its usual colours.
  void set_look_due(bool due) { this->look_due_ = due; }

  /// Stop showing the power-on or wake look: something else has taken the bar.
  void end_start_look() { this->start_look_ = Anim::NONE; }

  /// leaving: LOOK_POWER_OFF or LOOK_SLEEP while the PC says it is about to, otherwise NONE.
  Anim update(uint32_t now, const Link &link, Anim leaving = Anim::NONE) {
    if (this->on_ && !this->linked_ &&
        (link.good_lines != this->at_on_.good_lines || link.bytes - this->at_on_.bytes >= ALIVE_BYTES))
      this->linked_ = true;

    const uint32_t on_for = now - this->on_ms_;
    const bool failed =
        this->on_ && !this->linked_ && link.bridge_known && on_for >= this->boot_timeout_ms;
    const bool started = failed || (this->linked_ && on_for >= WAKING_MIN_MS) ||
                         (!link.bridge_known && on_for >= WAKING_NO_BRIDGE_MS);

    if (this->waking_)
      this->waking_ = this->on_ ? !started : now - this->wake_ms_ < this->wake_timeout_ms;
    if (this->on_ && started)
      this->start_look_ = Anim::NONE;

    // Negative while a flash is still to come.
    const int32_t flash_for = static_cast<int32_t>(now - this->flash_ms_);
    Anim next = Anim::NONE;
    if (!this->on_ && this->look_due_) {
      next = Anim::BLANK;
    } else if (this->animations_on && this->flashed_ && flash_for >= 0 &&
        flash_for < static_cast<int32_t>(REFUSED_LENGTH_MS)) {
      next = Anim::REFUSED;
    } else if (this->on_ && leaving != Anim::NONE) {
      next = leaving;
    } else if (failed) {
      next = Anim::BOOT_FAILED;
    } else if (this->start_look_ != Anim::NONE) {
      next = this->start_look_;
    } else if (this->animations_on && this->waking_) {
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
  Anim start_look_{Anim::NONE};
  uint32_t anim_ms_{0};
  bool on_{false};
  bool linked_{false};  // heard from the PC since it was switched on
  bool waking_{false};
  bool look_due_{false};
  bool refused_pending_{false};
  bool flashed_{false};
  uint32_t on_ms_{0};
  uint32_t wake_ms_{0};
  uint32_t refused_ms_{0};
  uint32_t flash_ms_{0};
  Link at_on_{};
};

}  // namespace esphome::bar_status

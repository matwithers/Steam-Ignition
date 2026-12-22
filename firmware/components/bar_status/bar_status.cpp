// SPDX-License-Identifier: GPL-3.0-or-later
#include "bar_status.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::bar_status {

static const char *const TAG = "bar_status";
static constexpr uint32_t FRAME_MS = 20;
// Animations use the bar's own brightness, but not less than this, so they can be made out when
// Steam has the bar very dim. Night mode then dims them, down to MIN_NIGHT_LEVEL.
static constexpr float MIN_LEVEL = 0.6f;
static constexpr float MIN_NIGHT_LEVEL = 0.3f;

static const char *anim_name(Anim anim) {
  switch (anim) {
    case Anim::WAKING:
      return "PC waking";
    case Anim::REFUSED:
      return "controller refused";
    case Anim::BOOT_FAILED:
      return "PC failed to boot";
    default:
      return "none";
  }
}

void BarStatus::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Bar status animations:\n"
                "  Failed boot after: %" PRIu32 " s without the PC's light bar bridge",
                this->logic_.boot_timeout_ms / 1000);
}

StatusLogic::Link BarStatus::link_counters_() const {
  return {this->link_->good_lines(), this->link_->rx_bytes(),
          this->bridge_used_ && this->link_->has_state()};
}

void BarStatus::set_pc_on(bool on) {
  if (on) {
    this->logic_.pc_on(millis(), this->link_counters_());
  } else {
    this->logic_.pc_off();
  }
}

void BarStatus::loop() {
  const uint32_t now = millis();
  const Anim anim = this->logic_.update(now, this->link_counters_());
  if (anim != this->last_) {
    if (anim == Anim::BOOT_FAILED) {
      ESP_LOGW(TAG, "Nothing from the PC %" PRIu32 " s after it was switched on: it may have failed to boot",
               this->logic_.boot_timeout_ms / 1000);
    } else {
      ESP_LOGD(TAG, "Status animation: %s", anim_name(anim));
    }
    this->last_ = anim;
  }

  // A bar that is switched off (in Steam or HA) or darkened by night mode stays dark.
  const bool show = anim != Anim::NONE && this->enabled_ && this->dim_ > 0.0f && this->light_->remote_values.is_on();
  if (!show) {
    if (this->drawing_)
      this->release_();
    return;
  }

  // Hold the light back while an animation has the strip. Its entity still takes changes from
  // Steam and HA; they show when the animation ends. Every loop, as each change wakes it again.
  this->drawing_ = true;
  this->light_->disable_loop();
  if (now - this->last_frame_ms_ >= FRAME_MS) {
    this->last_frame_ms_ = now;
    this->draw_(anim, this->logic_.elapsed(now));
  }
}

void BarStatus::draw_(Anim anim, uint32_t elapsed) {
  Color color;
  float shape;  // 0-1
  switch (anim) {
    case Anim::WAKING:  // blue pulse, 2 s
      color = Color(0, 120, 255);
      shape = 0.55f - 0.45f * cosf((elapsed % 2000) / 2000.0f * 2.0f * static_cast<float>(M_PI));
      break;
    case Anim::REFUSED:  // amber flashes, 300 ms on, 300 ms off
      color = Color(255, 120, 0);
      shape = elapsed % 600 < 300 ? 1.0f : 0.0f;
      break;
    default:  // red pulse, 3 s
      color = Color(255, 0, 0);
      shape = 0.65f - 0.35f * cosf((elapsed % 3000) / 3000.0f * 2.0f * static_cast<float>(M_PI));
      break;
  }
  const float level =
      std::max(std::max(this->light_->remote_values.get_brightness(), MIN_LEVEL) * this->dim_, MIN_NIGHT_LEVEL);
  // Raw, because the strip's own correction holds the light's brightness; so do the gamma here.
  auto channel = [&](uint8_t v) {
    return static_cast<uint8_t>(lroundf(this->light_->gamma_correct_lut(v / 255.0f * level * shape) * 255.0f));
  };
  const Color raw(channel(color.r), channel(color.g), channel(color.b));

  auto *strip = static_cast<light::AddressableLight *>(this->light_->get_output());
  for (int32_t i = 0; i < strip->size(); i++)
    (*strip)[i].set_raw(raw);
  strip->write_state(this->light_);
}

void BarStatus::release_() {
  this->drawing_ = false;
  auto *strip = static_cast<light::AddressableLight *>(this->light_->get_output());
  for (int32_t i = 0; i < strip->size(); i++)
    (*strip)[i].set_raw(Color::BLACK);
  // An effect or a transition redraws by itself; a plain colour has to be put back.
  if (!this->light_->is_transitioning())
    strip->update_state(this->light_);
  strip->schedule_show();  // wakes the light's loop
}

}  // namespace esphome::bar_status

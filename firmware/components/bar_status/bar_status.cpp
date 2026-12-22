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
static constexpr uint32_t SLEEP_LOOK_MS = 2000;  // how long the sleep look shows before the PC sleeps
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
    case Anim::BLANK:
      return "dark until the PC is back";
    case Anim::LOOK_POWER_ON:
      return "power-on look";
    case Anim::LOOK_WAKE:
      return "wake look";
    case Anim::LOOK_POWER_OFF:
      return "power-off look";
    case Anim::LOOK_SLEEP:
      return "sleep look";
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

Anim BarStatus::chosen_(Anim moment) const {
  const light::LightState *look = this->look_(moment);
  return look != nullptr && look->remote_values.is_on() ? moment : Anim::NONE;
}

void BarStatus::pc_on(Anim moment) {
  this->logic_.pc_on(millis(), this->link_counters_(), this->chosen_(moment));
}

void BarStatus::loop() {
  const uint32_t now = millis();
  Anim leaving = Anim::NONE;
  if (this->link_->pc_word() == lightbar_link::PcWord::SHUTTING_DOWN) {
    leaving = this->chosen_(Anim::LOOK_POWER_OFF);
  } else if (this->link_->pc_word() == lightbar_link::PcWord::GOING_TO_SLEEP) {
    leaving = this->chosen_(Anim::LOOK_SLEEP);
  }
  // Ask the PC to wait that long before it sleeps, but only if there is something to see.
  this->link_->set_sleep_hold(this->chosen_(Anim::LOOK_SLEEP) != Anim::NONE && this->dim_ > 0.0f ? SLEEP_LOOK_MS : 0);

  this->link_->set_hold_fades(this->chosen_(Anim::LOOK_SLEEP) != Anim::NONE ||
                              this->chosen_(Anim::LOOK_POWER_OFF) != Anim::NONE);
  this->logic_.set_look_due(this->chosen_(this->next_moment_) != Anim::NONE);
  const Anim anim = this->logic_.update(now, this->link_counters_(), leaving);
  if (anim != this->last_) {
    if (anim == Anim::BOOT_FAILED) {
      ESP_LOGW(TAG, "Nothing from the PC %" PRIu32 " s after it was switched on: it may have failed to boot",
               this->logic_.boot_timeout_ms / 1000);
    } else {
      ESP_LOGD(TAG, "Status animation: %s", anim_name(anim));
    }
    if (this->look_(anim) != nullptr)
      this->look_clock_.restart(now);
    this->last_ = anim;
  }

  const light::LightState *look = this->look_(anim);
  // A bar darkened by night mode stays dark, and one that is switched off (in Steam or HA) shows no
  // animations. Looks have their own switches and show anyway: Steam switches the bar off on its
  // way to sleep, just when the sleep look is due.
  bool wanted = anim == Anim::BLANK || (this->logic_.animations_on && this->light_->remote_values.is_on());
  if (look != nullptr)
    wanted = look->remote_values.is_on();
  const bool show = anim != Anim::NONE && wanted && this->dim_ > 0.0f;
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
    if (look != nullptr) {
      this->draw_look_(look->remote_values, look->get_current_effect_index());
    } else {
      this->draw_(anim, this->logic_.elapsed(now));
    }
  }
}

void BarStatus::draw_look_(const light::LightColorValues &values, uint32_t effect) {
  // Drawn like the light would: its own brightness and night mode's, then gamma.
  const float level = values.get_brightness() * this->dim_;
  const bar_effects::Rgb color = bar_effects::Rgb{values.get_red(), values.get_green(), values.get_blue()} *
                                 values.get_color_brightness();
  // Effect 0 is none, a plain colour. The rest are in the order of Style (see light.py).
  const auto style = effect == 0 ? bar_effects::Style::COUNT : static_cast<bar_effects::Style>(effect - 1);
  const uint32_t t = this->look_clock_.advance(millis());
  auto channel = [&](float v) {
    return bar_effects::to_byte(this->light_->gamma_correct_lut(bar_effects::clamp01(v) * level));
  };
  auto *strip = static_cast<light::AddressableLight *>(this->light_->get_output());
  const int n = strip->size();
  for (int i = 0; i < n; i++) {
    const bar_effects::Rgb c = bar_effects::draw(style, t, i, n, color);
    (*strip)[i].set_raw(Color(channel(c.r), channel(c.g), channel(c.b)));
  }
  strip->write_state(this->light_);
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
    case Anim::BLANK:
      color = Color::BLACK;
      shape = 0.0f;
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

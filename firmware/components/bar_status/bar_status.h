// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "esphome/components/bar_effects/effects.h"
#include "esphome/components/light/addressable_light.h"
#include "esphome/components/light/light_output.h"
#include "esphome/components/lightbar_link/lightbar_link.h"
#include "esphome/core/component.h"

#include "status_logic.h"

namespace esphome::bar_status {

/// The output of a look's light (light.py): none, the light only holds the settings.
class LookLight : public light::LightOutput {
 public:
  light::LightTraits get_traits() override {
    auto traits = light::LightTraits();
    traits.set_supported_color_modes({light::ColorMode::RGB});
    return traits;
  }
  void write_state(light::LightState *state) override {}
};

class BarStatus : public Component {
 public:
  void loop() override;
  void dump_config() override;
  // Just before the light, so its loop() can be held back before it draws over an animation.
  float get_setup_priority() const override { return setup_priority::HARDWARE - 0.5f; }

  void set_light(light::LightState *light) { this->light_ = light; }
  void set_link(lightbar_link::LightbarLink *link) { this->link_ = link; }
  void set_boot_timeout(uint32_t ms) { this->logic_.boot_timeout_ms = ms; }
  void set_wake_timeout(uint32_t ms) { this->logic_.wake_timeout_ms = ms; }
  void set_refused_memory(uint32_t ms) { this->logic_.refused_memory_ms = ms; }

  /// The light that holds the look for one of the LOOK_ moments. No look while it is off.
  void set_look(Anim moment, light::LightState *look) { this->looks_[look_index_(moment)] = look; }

  /// Off: events are still followed, but only looks are drawn.
  void set_enabled(bool v) { this->logic_.animations_on = v; }
  /// 1-100, for the looks' effects.
  void set_speed(float speed) { this->look_clock_.set_speed(speed); }
  /// False for a PC without the light bar bridge: a boot without it then isn't a failed one.
  void set_bridge_used(bool v) { this->bridge_used_ = v; }
  /// Night mode's brightness, 0-1. At 0 nothing is drawn.
  void set_dim(float v) { this->dim_ = v; }

  /// A controller is waking the PC.
  void wake_started() { this->logic_.wake_started(millis()); }
  /// A controller that isn't allowed to wake the PC tried to.
  void refused() { this->logic_.refused(millis()); }
  /// The PC is on. moment: LOOK_POWER_ON if it was off, LOOK_WAKE if it was asleep, NONE if it was
  /// on before the board started.
  void pc_on(Anim moment);
  void pc_off() { this->logic_.pc_off(); }
  /// The bar was changed in Home Assistant: that replaces the power-on or wake look.
  void light_changed() { this->logic_.end_start_look(); }

 protected:
  StatusLogic::Link link_counters_() const;
  static int look_index_(Anim moment) {
    return static_cast<int>(moment) - static_cast<int>(Anim::LOOK_POWER_ON);
  }
  /// The light with this moment's look, or nullptr if it isn't a look.
  light::LightState *look_(Anim moment) const {
    return moment < Anim::LOOK_POWER_ON ? nullptr : this->looks_[look_index_(moment)];
  }
  /// The moment, or NONE if its look is switched off.
  Anim chosen_(Anim moment) const;
  /// False for a bar that is switched off (in Steam or HA) or darkened by night mode: it stays dark.
  bool bar_lit_() const { return this->dim_ > 0.0f && this->light_->remote_values.is_on(); }
  void draw_(Anim anim, uint32_t elapsed);
  void draw_look_(const light::LightColorValues &values, uint32_t effect);
  void release_();

  light::LightState *light_{nullptr};
  lightbar_link::LightbarLink *link_{nullptr};
  light::LightState *looks_[4]{};
  bar_effects::EffectClock look_clock_;
  StatusLogic logic_;
  Anim last_{Anim::NONE};
  bool bridge_used_{true};
  bool drawing_{false};
  float dim_{1.0f};
  uint32_t last_frame_ms_{0};
};

}  // namespace esphome::bar_status

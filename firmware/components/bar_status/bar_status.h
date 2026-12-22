// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "esphome/components/light/addressable_light.h"
#include "esphome/components/lightbar_link/lightbar_link.h"
#include "esphome/core/component.h"

#include "status_logic.h"

namespace esphome::bar_status {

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

  /// Off: events are still followed, but nothing is drawn.
  void set_enabled(bool v) { this->enabled_ = v; }
  /// False for a PC without the light bar bridge: a boot without it then isn't a failed one.
  void set_bridge_used(bool v) { this->bridge_used_ = v; }
  /// Night mode's brightness, 0-1. At 0 nothing is drawn.
  void set_dim(float v) { this->dim_ = v; }

  /// A controller is waking the PC.
  void wake_started() { this->logic_.wake_started(millis()); }
  /// A controller that isn't allowed to wake the PC tried to.
  void refused() { this->logic_.refused(millis()); }
  void set_pc_on(bool on);

 protected:
  StatusLogic::Link link_counters_() const;
  void draw_(Anim anim, uint32_t elapsed);
  void release_();

  light::LightState *light_{nullptr};
  lightbar_link::LightbarLink *link_{nullptr};
  StatusLogic logic_;
  Anim last_{Anim::NONE};
  bool enabled_{true};
  bool bridge_used_{true};
  bool drawing_{false};
  float dim_{1.0f};
  uint32_t last_frame_ms_{0};
};

}  // namespace esphome::bar_status

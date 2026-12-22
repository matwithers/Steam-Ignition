// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "esphome/components/light/addressable_light.h"
#include "esphome/core/hal.h"

#include "effects.h"

namespace esphome::bar_effects {

class BarEffects {
 public:
  /// 1-100. 50 is normal; every 25 more or less doubles or halves it.
  void set_speed(float speed) { this->clock_.set_speed(speed); }

  /// Draw one frame. Call from an addressable_lambda. Brightness is left to the light.
  void render(light::AddressableLight &it, Style style, const Color &color) {
    const uint32_t t = this->clock_.advance(millis());
    const int n = it.size();
    for (int i = 0; i < n; i++) {
      const Rgb c = draw(style, t, i, n, Rgb{color.r / 255.0f, color.g / 255.0f, color.b / 255.0f});
      it[i] = Color(to_byte(c.r), to_byte(c.g), to_byte(c.b));
    }
  }

 protected:
  EffectClock clock_;
};

}  // namespace esphome::bar_effects

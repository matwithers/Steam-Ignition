// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The light bar effects. No ESPHome in here, so they can be tested and previewed on a PC.
//
// Each LED's colour is worked out from the effect's time and its place on the bar, so the effects
// fit any LED count. Levels are as the eye sees them: the light's gamma correction comes after, so
// anything under about 0.2 is close to dark.

#include <cmath>
#include <cstdint>

namespace esphome::bar_effects {

enum class Style : uint8_t {
  // Steam's kinds of effect
  BREATHE,
  RAINBOW,
  PATROL,
  // Ours, in the light's colour
  COLOR_WIPE,
  TWINKLE,
  COMET,
  HEARTBEAT,
  REACTOR,
  LAVA_LAMP,
  // Ours, with their own colours
  EMBER,
  AURORA,
  OCEAN,
  SYNTHWAVE,
  COUNT,
};

struct Rgb {
  float r, g, b;
};

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline uint8_t to_byte(float v) { return static_cast<uint8_t>(clamp01(v) * 255.0f + 0.5f); }
inline Rgb operator*(const Rgb &c, float f) { return {c.r * f, c.g * f, c.b * f}; }
inline Rgb mix(const Rgb &a, const Rgb &b, float f) {
  return {a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f};
}

/// Effect time in ms, running faster or slower with the speed. A change of speed carries on from
/// the same point, so the effect doesn't jump.
class EffectClock {
 public:
  void set_speed(float speed) { this->rate_ = exp2f((speed - 50.0f) / 25.0f); }
  /// Start again from time 0.
  void restart(uint32_t now) {
    this->last_ = now;
    this->time_ = 0;
    this->part_ = 0.0f;
  }
  uint32_t advance(uint32_t now) {
    uint32_t dt = now - this->last_;
    this->last_ = now;
    if (dt > 100)  // the effect has only just started, or the board was busy
      dt = 100;
    this->part_ += dt * this->rate_;
    const uint32_t whole = static_cast<uint32_t>(this->part_);
    this->part_ -= whole;
    this->time_ += whole;
    return this->time_;
  }

 protected:
  float rate_{1.0f};
  float part_{0.0f};
  uint32_t last_{0};
  uint32_t time_{0};
};

// ---------------------------------------------------------------------------------------------
// Building blocks

/// How far through a repeating period we are, 0-1. Whole numbers, so it stays exact for weeks.
inline float cycle(uint32_t t, uint32_t period) { return static_cast<float>(t % period) / period; }

/// A quick sine wave: v in turns, result 0-1, starting at 0.5 and rising.
inline float wave(float v) {
  v -= floorf(v);
  const float s = v < 0.5f ? 16.0f * v * (0.5f - v) : -16.0f * (v - 0.5f) * (1.0f - v);  // -1 to 1
  return 0.5f + 0.5f * s;
}

inline float smooth(float v) {
  v = clamp01(v);
  return v * v * (3.0f - 2.0f * v);
}

/// A repeatable random number, 0-1.
inline float noise_at(uint32_t a, uint32_t b) {
  uint32_t h = a * 374761393u + b * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}

/// Smooth noise, 0-1: x along the bar in blobs, changing completely every period.
inline float noise(float x, uint32_t t, uint32_t period, uint32_t seed) {
  const uint32_t xi = static_cast<uint32_t>(x), ti = t / period;
  const float xf = smooth(x - xi), tf = smooth(cycle(t, period));
  auto at = [&](uint32_t dx, uint32_t dt) { return noise_at(xi + dx + seed * 1000u, ti + dt); };
  const float now = at(0, 0) + (at(1, 0) - at(0, 0)) * xf;
  const float next = at(0, 1) + (at(1, 1) - at(0, 1)) * xf;
  return now + (next - now) * tf;
}

/// A soft bump: 1 at distance 0, nothing from about 1.5 widths away.
inline float bump(float distance, float width) {
  const float d = distance / width;
  return expf(-2.0f * d * d);
}

inline Rgb hue(float h) {  // 0-1 round the colour wheel
  h = (h - floorf(h)) * 6.0f;
  return {clamp01(fabsf(h - 3.0f) - 1.0f), clamp01(2.0f - fabsf(h - 2.0f)), clamp01(2.0f - fabsf(h - 4.0f))};
}

/// Blend through a list of colours, v 0-1.
template<int N> inline Rgb palette(const Rgb (&colors)[N], float v) {
  const float p = clamp01(v) * (N - 1);
  const int i = p >= N - 1 ? N - 2 : static_cast<int>(p);
  return mix(colors[i], colors[i + 1], p - i);
}

/// Lean a colour towards its neighbour on the wheel (red to yellow, blue to magenta and so on).
inline Rgb warm_shift(const Rgb &c, float f) {
  return {clamp01(c.r + c.b * f), clamp01(c.g + c.r * f), clamp01(c.b + c.g * f)};
}

static constexpr Rgb WHITE{1.0f, 1.0f, 1.0f};

// ---------------------------------------------------------------------------------------------

/// The colour of LED i of n at effect time t (ms).
inline Rgb draw(Style style, uint32_t t, int i, int n, const Rgb &color) {
  const float x = n > 1 ? static_cast<float>(i) / (n - 1) : 0.5f;  // place on the bar, 0-1
  const float from_middle = fabsf(x - 0.5f) * 2.0f;
  switch (style) {
    case Style::BREATHE:
      return color * (0.2f + 0.8f * wave(cycle(t, 4000) - 0.25f));

    case Style::RAINBOW:
      return hue(x * 0.8f - cycle(t, 6000));

    case Style::PATROL: {  // a light going back and forth
      const float c = cycle(t, 4000) * 2.0f;
      return color * bump(x - (c < 1.0f ? c : 2.0f - c), 0.18f);
    }

    case Style::COLOR_WIPE: {  // fills from one end, then empties the same way
      const float c = cycle(t, 5000) * 2.0f;
      const float edge = (c < 1.0f ? c : c - 1.0f) * 1.1f;
      const float passed = smooth((edge - x) / 0.1f);
      return color * (c < 1.0f ? passed : 1.0f - passed);
    }

    case Style::TWINKLE: {  // each LED glints in its own time, over a low glow
      const uint32_t period = 1500 + static_cast<uint32_t>(noise_at(i, 1) * 2000);
      const uint32_t own = t + static_cast<uint32_t>(noise_at(i, 2) * period);
      const bool lit = noise_at(i + 500, own / period) < 0.45f;
      const float glint = lit ? powf(wave(cycle(own, period) - 0.25f), 3.0f) : 0.0f;
      return mix(color * 0.35f, mix(color, WHITE, 0.4f), glint);
    }

    case Style::COMET: {  // a bright head with a long fading tail
      const float head = cycle(t, 2600) * 1.9f - 0.1f;
      const float behind = head - x;
      if (behind < 0.0f)
        return color * bump(behind, 0.04f);
      return mix(color, WHITE, 0.7f * bump(behind, 0.05f)) * expf(-behind * 3.0f);
    }

    case Style::HEARTBEAT: {  // two beats and a rest, spreading from the middle
      const float c = cycle(t, 1400);
      auto beat = [c](float at) { return c < at ? 0.0f : smooth((c - at) / 0.06f) * expf(-(c - at) * 7.0f); };
      const float strength = clamp01(2.2f * (beat(0.0f) + 0.7f * beat(0.24f)));
      const float reach = 0.4f + 1.1f * strength;
      return color * (0.25f + 0.75f * strength * bump(from_middle, reach));
    }

    case Style::REACTOR: {  // rings of energy running out from a hot core
      const float ring = wave(from_middle * 1.5f - cycle(t, 1600));
      const float core = bump(from_middle, 0.22f) * (0.75f + 0.25f * wave(cycle(t, 800)));
      const Rgb rings = color * (0.25f + 0.75f * ring * ring * (1.0f - 0.45f * from_middle));
      return mix(rings, mix(color, WHITE, 0.6f), core);
    }

    case Style::LAVA_LAMP: {  // slow blobs that merge and part
      const float a = bump(x - wave(cycle(t, 17000)), 0.16f);
      const float b = bump(x - wave(cycle(t, 23000) + 0.4f), 0.22f);
      const float c = bump(x - wave(cycle(t, 29000) + 0.7f), 0.12f);
      const float heat = clamp01(a + b + c);
      return mix(color * 0.3f, warm_shift(color, 0.45f * heat), heat);
    }

    case Style::EMBER: {  // glowing coals
      static constexpr Rgb COALS[] = {{0.3f, 0.0f, 0.0f}, {0.7f, 0.08f, 0.0f}, {1.0f, 0.3f, 0.0f}, {1.0f, 0.62f, 0.12f}};
      const float slow = noise(x * 6.0f, t, 1800, 1), quick = noise(x * 14.0f, t, 350, 2);
      return palette(COALS, 0.75f * slow + 0.35f * quick - 0.05f);
    }

    case Style::AURORA: {  // curtains of green, teal and violet
      static constexpr Rgb SKY[] = {{0.0f, 1.0f, 0.4f}, {0.0f, 0.85f, 0.75f}, {0.25f, 0.35f, 1.0f}, {0.7f, 0.15f, 0.95f}};
      const float tint = noise(x * 2.5f, t, 7000, 3);
      const float curtain = noise(x * 5.0f, t, 2600, 4);
      return palette(SKY, tint * 1.3f - 0.15f) * (0.3f + 0.7f * smooth(curtain * 1.4f - 0.2f));
    }

    case Style::OCEAN: {  // deep blue swell with pale crests
      static constexpr Rgb SEA[] = {{0.0f, 0.12f, 0.5f}, {0.0f, 0.4f, 0.9f}, {0.0f, 0.8f, 0.85f}, {0.7f, 1.0f, 1.0f}};
      const float swell = wave(x * 1.5f - cycle(t, 5000)), chop = wave(x * 3.0f + cycle(t, 7300));
      const float height = 0.7f * swell + 0.3f * chop;
      return palette(SEA, height * height * 1.05f);
    }

    case Style::SYNTHWAVE: {  // pink, purple and cyan sliding by, with a bright beat running through
      static constexpr Rgb NEON[] = {{1.0f, 0.0f, 0.55f}, {0.55f, 0.0f, 1.0f}, {0.0f, 0.75f, 1.0f}};
      const Rgb base = palette(NEON, wave(x * 0.7f - cycle(t, 8000))) * 0.75f;
      return mix(base, WHITE, 0.55f * bump(x - (cycle(t, 2000) * 1.6f - 0.3f), 0.08f));
    }

    default:
      return color;
  }
}

}  // namespace esphome::bar_effects

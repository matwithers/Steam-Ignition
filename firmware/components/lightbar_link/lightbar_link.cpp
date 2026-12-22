// SPDX-License-Identifier: GPL-3.0-or-later
#include "lightbar_link.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::lightbar_link {

static const char *const TAG = "lightbar_link";
static const char *const EFFECT_NAMES[EFFECT_COUNT] = {"off",    "manual", "normal",  "rainbow",
                                                       "breath", "patrol", "factory", "demo"};
static constexpr uint32_t PREF_HASH = 0x4C42534BUL;  // "LBSK"
static constexpr uint32_t HELLO_INTERVAL_MS = 2000;
static constexpr uint32_t LINK_QUIET_MS = 90000;

void LightbarLink::setup() {
  this->pref_ = global_preferences->make_preference<BarState>(PREF_HASH, true);
  BarState loaded{};
  if (this->pref_.load(&loaded) && loaded.version == 1 && loaded.effect < EFFECT_COUNT) {
    this->state_ = loaded;
    this->saved_ = loaded;
    this->have_state_ = true;
    ESP_LOGI(TAG, "Restored last light bar: %s", this->describe().c_str());
  } else {
    // Nothing from SteamOS yet: start like a Steam Machine does, dim blue
    // (the driver's multi_intensity_startup 0 0 255, brightness 0x38), so the bar is never
    // dark while Home Assistant shows it as on.
    this->state_.enabled = 1;
    this->state_.effect = MANUAL;
    this->state_.scale = 0x38;
    for (auto &px : this->state_.rgb) {
      px[0] = 0;
      px[1] = 0;
      px[2] = 255;
    }
  }
  this->remember_main_color_();
  this->effect_start_ms_ = millis();
}

void LightbarLink::remember_main_color_() {
  Color c;
  if (this->main_color(c)) {
    this->last_main_ = c;
    this->have_last_main_ = true;
  } else if (!this->have_last_main_) {
    // Rainbow since the board started: Steam still sends the colour that was set before it.
    const auto &px = this->state_.rgb[0];
    if (px[0] || px[1] || px[2]) {
      this->last_main_ = Color(px[0], px[1], px[2]);
      this->have_last_main_ = true;
    }
  }
}

void LightbarLink::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Light bar link:\n"
                "  LEDs: %d\n"
                "  Save after: %" PRIu32 " ms unchanged\n"
                "  Bridge version: %d\n"
                "  Remembered state: %s",
                this->num_leds_, this->save_delay_ms_, this->bridge_version_, this->have_state_ ? "yes" : "no");
}

void LightbarLink::loop() {
  const uint32_t now = millis();

  uint8_t c;
  while (this->available() && this->read_byte(&c)) {
    if (this->quiet_reinits_ > 0) {
      ESP_LOGD(TAG, "Data from the PC again (serial port restarted %" PRIu32 " times while it was quiet)",
               this->quiet_reinits_);
      this->quiet_reinits_ = 0;
      this->resuming_ = true;
    }
    this->recent_[this->rx_bytes_ % sizeof(this->recent_)] = c;
    this->rx_bytes_++;
    this->last_rx_ms_ = now;
    if (c == '\n' || c == '\r') {
      if (!this->line_overflow_ && this->line_len_ > 0) {
        this->line_[this->line_len_] = 0;
        this->handle_line_();
      }
      this->line_len_ = 0;
      this->line_overflow_ = false;
    } else if (this->line_len_ < sizeof(this->line_) - 1) {
      this->line_[this->line_len_++] = static_cast<char>(c);
    } else {
      this->line_overflow_ = true;
    }
  }

  if (this->fade_.over(millis()))
    this->end_fade_hold_();

  // The PC sends at least every 2 s while the bridge runs. If nothing has arrived for 10 s
  // (for example after the PC's USB went to sleep and came back), restart our side of the
  // serial port, in case the receiver got stuck. Harmless while the PC is off.
  if (now - this->last_rx_ms_ > 10000 && now - this->last_reinit_ms_ > 10000) {
    this->last_reinit_ms_ = now;
    this->reinits_++;
    // Normal while the PC is off, so only say it once per quiet spell.
    if (this->quiet_reinits_++ == 0)
      ESP_LOGD(TAG, "Nothing from the PC for 10 s; restarting the serial port every 10 s until it's back");
    this->parent_->load_settings(false);
    this->line_len_ = 0;
    this->line_overflow_ = false;
  }

  // Let the PC find us among other USB-serial devices.
  if (now - this->last_hello_ms_ >= HELLO_INTERVAL_MS) {
    this->last_hello_ms_ = now;
    char hello[80];
    // ok= tells the PC how many of its messages arrived, so it can notice when they stop.
    // bridge= is the bridge version this firmware goes with, so the bridge can say it's old.
    // hold= is how long the PC should wait before it sleeps, for the sleep look.
    snprintf(hello, sizeof(hello), "C0M4T Ignition leds=%d ok=%" PRIu32 " bridge=%d hold=%" PRIu32 "\n",
             this->num_leds_, this->lines_ok_, this->bridge_version_, this->sleep_hold_ms_);
    this->write_str(hello);
  }

  // Save to flash only once the settings have stopped changing, and only if they differ.
  // Read the clock again: handle_line_() above may have set changed_ms_ after `now`, and
  // `now - changed_ms_` would then wrap round to a huge number and save straight away.
  if (this->dirty_ && millis() - this->changed_ms_ >= this->save_delay_ms_) {
    this->dirty_ = false;
    const BarState &keep = this->have_next_ ? this->next_ : this->state_;
    if (memcmp(&keep, &this->saved_, sizeof(BarState)) != 0) {
      this->pref_.save(&keep);
      this->saved_ = keep;
      ESP_LOGD(TAG, "Saved light bar settings");
    }
  }
}

static int hex_nibble(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

void LightbarLink::pc_started() {
  this->pc_word_ = PcWord::NONE;
  this->fade_.stop();
  if (!this->have_next_)
    return;
  this->have_next_ = false;
  this->state_ = this->next_;
  this->have_state_ = true;
  this->effect_start_ms_ = millis();
  this->remember_main_color_();
}

void LightbarLink::apply_(const BarState &s) {
  this->fade_.stop();
  if (this->have_state_ && memcmp(&s, &this->state_, sizeof(BarState)) == 0)
    return;
  const uint32_t now = millis();
  if (!this->have_state_ || s.effect != this->state_.effect)
    this->effect_start_ms_ = now;
  this->state_ = s;
  this->have_state_ = true;
  this->dirty_ = true;
  this->changed_ms_ = now;
  this->remember_main_color_();
  ESP_LOGD(TAG, "From SteamOS: %s", this->describe().c_str());
  this->change_callbacks_.call();
}

void LightbarLink::end_fade_hold_() {
  if (this->fade_.active())
    this->apply_(this->held_);
}

void LightbarLink::handle_line_() {
  if (strcmp(this->line_, "SLEEP") == 0) {
    ESP_LOGD(TAG, "The PC is going to sleep");
    this->pc_word_ = PcWord::GOING_TO_SLEEP;
    this->end_fade_hold_();  // the sleep look covers it, if there is one
    return;
  }
  if (strncmp(this->line_, "BYE ", 4) == 0) {
    ESP_LOGD(TAG, "The PC's light bar bridge is stopping (%s)", this->line_ + 4);
    this->pc_word_ = strcmp(this->line_ + 4, "off") == 0 ? PcWord::SHUTTING_DOWN : PcWord::STOPPED;
    this->end_fade_hold_();
    return;
  }
  // Steam fades the bar out before the PC sleeps or shuts down. After "SLEEP" or "BYE" the bridge
  // sends the look from before that, as "NEXT" and then the same as an LB line.
  const bool next = strncmp(this->line_, "NEXT ", 5) == 0;
  if (next) {
    this->line_len_ -= 2;
    memmove(this->line_, this->line_ + 2, this->line_len_ + 1);
    memcpy(this->line_, "LB", 2);
  }
  // LB <enabled> <effect> <delay> <scale> <RRGGBB x 17>
  // The first line after the link comes back may be cut short or start with noise from the
  // PC opening its serial port (the USB-UART bridge powering up). That's expected, so only
  // complain about bad lines after a good one.
  const bool resuming = this->resuming_;
  if (strncmp(this->line_, "LB ", 3) == 0)
    this->resuming_ = false;
  if (strncmp(this->line_, "LB ", 3) != 0) {
    if (resuming) {
      ESP_LOGD(TAG, "Ignored %zu bytes of noise while the link to the PC started", this->line_len_);
      return;
    }
    // Garbage usually means the PC's serial port is at the wrong speed.
    this->lines_bad_++;
    ESP_LOGW(TAG, "Unexpected data from PC (%zu bytes, starts 0x%02X)", this->line_len_,
             static_cast<uint8_t>(this->line_[0]));
    return;
  }
  char effect_name[16];
  unsigned enabled, delay, scale;
  char hex[SRC_LEDS * 6 + 2];
  if (sscanf(this->line_ + 3, "%u %15s %u %u %103s", &enabled, effect_name, &delay, &scale, hex) != 5) {
    this->lines_bad_++;
    ESP_LOGW(TAG, "Bad line from PC (%zu chars)", this->line_len_);
    return;
  }
  if (strlen(hex) != SRC_LEDS * 6) {
    this->lines_bad_++;
    ESP_LOGW(TAG, "Bad colour list from PC (%zu hex digits)", strlen(hex));
    return;
  }
  BarState s{};
  s.enabled = enabled ? 1 : 0;
  s.effect = MANUAL;
  for (uint8_t i = 0; i < EFFECT_COUNT; i++) {
    if (strcmp(effect_name, EFFECT_NAMES[i]) == 0)
      s.effect = i;
  }
  s.delay = delay > 20 ? 20 : delay;
  s.scale = scale > 255 ? 255 : scale;
  for (int i = 0; i < SRC_LEDS * 3; i++) {
    int hi = hex_nibble(hex[i * 2]), lo = hex_nibble(hex[i * 2 + 1]);
    if (hi < 0 || lo < 0) {
      this->lines_bad_++;
      ESP_LOGW(TAG, "Bad colour list from PC");
      return;
    }
    s.rgb[i / 3][i % 3] = static_cast<uint8_t>(hi * 16 + lo);
  }

  // v=<n> after the colours: the bridge's version. Bridges from before it was sent are v1.
  int pc_version = 1;
  const char *v = strstr(this->line_ + 3, " v=");
  if (v != nullptr) {
    int parsed = atoi(v + 3);
    if (parsed > 0)
      pc_version = parsed;
  }
  if (pc_version != this->pc_bridge_version_) {
    this->pc_bridge_version_ = pc_version;
    if (pc_version < this->bridge_version_) {
      ESP_LOGW(TAG, "The light bar bridge on the PC is out of date (v%d, this firmware goes with v%d)", pc_version,
               this->bridge_version_);
    } else if (pc_version > this->bridge_version_) {
      ESP_LOGW(TAG, "The light bar bridge on the PC (v%d) is newer than this firmware (v%d): update the board",
               pc_version, this->bridge_version_);
    } else {
      ESP_LOGI(TAG, "Light bar bridge on the PC is v%d, as expected", pc_version);
    }
  }

  const uint32_t now = millis();
  if (next) {
    this->next_ = s;
    this->have_next_ = true;
    this->dirty_ = true;
    this->changed_ms_ = now;
    return;
  }
  this->have_next_ = false;
  this->lines_ok_++;
  this->pc_word_ = PcWord::RUNNING;
  ESP_LOGV(TAG, "Line %" PRIu32 " from PC: %s", this->lines_ok_, this->line_);
  this->last_line_ms_ = now;
  this->got_line_ = true;
  // Only the brightness went down: perhaps Steam's fade before sleep.
  BarState same = s;
  same.scale = this->state_.scale;
  if (this->hold_fades_ && this->have_state_ && s.scale < this->state_.scale && this->is_lit() &&
      memcmp(&same, &this->state_, sizeof(BarState)) == 0) {
    if (!this->fade_.active() || s.scale != this->held_.scale) {
      this->held_ = s;
      this->fade_.dimmed(s.scale == 0, now);
    }
    return;
  }
  this->apply_(s);
}

std::string LightbarLink::link_stats() const {
  char buf[160];
  int n = snprintf(buf, sizeof(buf),
                   "rx %" PRIu32 " B, %" PRIu32 " ok, %" PRIu32 " bad, last %" PRIu32 " s ago, %" PRIu32 " restarts, last bytes",
                   this->rx_bytes_, this->lines_ok_, this->lines_bad_, (millis() - this->last_rx_ms_) / 1000,
                   this->reinits_);
  // Oldest first, as hex.
  const size_t k = sizeof(this->recent_);
  for (size_t i = 0; i < k && n > 0 && static_cast<size_t>(n) < sizeof(buf) - 4; i++) {
    uint32_t idx = this->rx_bytes_ + i;
    if (this->rx_bytes_ < k && idx < k)
      continue;
    n += snprintf(buf + n, sizeof(buf) - n, " %02X", this->recent_[idx % k]);
  }
  return buf;
}

const char *LightbarLink::link_status() const {
  const uint32_t now = millis();
  if (this->got_line_ && now - this->last_line_ms_ < LINK_QUIET_MS)
    return "Working";
  // The bridge sends every 2 s, so bytes this recent without a good line are not just noise.
  if (this->rx_bytes_ > 0 && now - this->last_rx_ms_ < 10000)
    return "Garbled data from the PC";
  return "Nothing from the PC";
}

std::string LightbarLink::bridge_status() const {
  char buf[96];
  const int pc = this->pc_bridge_version_, latest = this->bridge_version_;
  if (pc < 0) {
    snprintf(buf, sizeof(buf), "Not heard from yet (expects v%d)", latest);
  } else if (pc < latest) {
    snprintf(buf, sizeof(buf), "Out of date (v%d, latest v%d)", pc, latest);
  } else if (pc > latest) {
    snprintf(buf, sizeof(buf), "Newer than the firmware (v%d, firmware v%d)", pc, latest);
  } else {
    snprintf(buf, sizeof(buf), "Up to date (v%d)", pc);
  }
  return buf;
}

int32_t LightbarLink::seconds_since_update() const {
  if (!this->got_line_)
    return -1;
  return static_cast<int32_t>((millis() - this->last_line_ms_) / 1000);
}

std::string LightbarLink::describe() const {
  char buf[96];
  snprintf(buf, sizeof(buf), "%s, %s, speed %u, brightness %u, first colour #%02X%02X%02X",
           this->state_.enabled ? "on" : "off", EFFECT_NAMES[this->state_.effect % EFFECT_COUNT],
           this->state_.delay, this->state_.scale, this->state_.rgb[0][0], this->state_.rgb[0][1],
           this->state_.rgb[0][2]);
  return buf;
}

// ---------------------------------------------------------------------------------------------
// Effects, drawn at Steam's 17 LEDs and then stretched over the strip. They follow
// steamos-led-wled's steam_effects.py (MIT), which Steam Machine light bar owners already use.

static float speed_ms(float base, uint8_t delay) {
  int d = 20 - delay + 1;
  return base / (d < 1 ? 1 : d);  // delay 0 = slow, 20 = fast
}

static Color scaled(uint8_t r, uint8_t g, uint8_t b, float f) {
  return Color(static_cast<uint8_t>(r * f), static_cast<uint8_t>(g * f), static_cast<uint8_t>(b * f));
}

static Color hue_to_rgb(float hue) {  // hue 0-360, full saturation and value
  float h = fmodf(hue, 360.0f) / 60.0f;
  float x = 1.0f - fabsf(fmodf(h, 2.0f) - 1.0f);
  float r = 0, g = 0, b = 0;
  switch (static_cast<int>(h)) {
    case 0: r = 1; g = x; break;
    case 1: r = x; g = 1; break;
    case 2: g = 1; b = x; break;
    case 3: g = x; b = 1; break;
    case 4: r = x; b = 1; break;
    default: r = 1; b = x; break;
  }
  return Color(static_cast<uint8_t>(r * 255), static_cast<uint8_t>(g * 255), static_cast<uint8_t>(b * 255));
}

void LightbarLink::render_effect_(uint8_t effect, uint32_t elapsed, Color *out) {
  const BarState &s = this->state_;
  const int n = SRC_LEDS;
  const uint8_t r = s.rgb[0][0], g = s.rgb[0][1], b = s.rgb[0][2];
  switch (effect) {
    case RAINBOW: {
      float offset = fmodf(elapsed / speed_ms(8000.0f, s.delay) * 360.0f, 360.0f);
      for (int i = 0; i < n; i++)
        out[i] = hue_to_rgb(offset + i * (360 / n));
      break;
    }
    case BREATH: {
      float f = 0.5f + 0.5f * sinf(elapsed / speed_ms(5000.0f, s.delay) * 2.0f * static_cast<float>(M_PI));
      f = f < 0.2f ? 0.2f : (f > 1.0f ? 1.0f : f);
      for (int i = 0; i < n; i++)
        out[i] = scaled(r, g, b, f);
      break;
    }
    case PATROL: {
      float pos = fmodf(elapsed / speed_ms(3000.0f, s.delay), 2.0f * n);
      if (pos >= n)
        pos = 2.0f * n - pos;
      for (int i = 0; i < n; i++) {
        float f = expf(-((i - pos) * (i - pos)) / (n / 4.0f));
        out[i] = scaled(r, g, b, f > 1.0f ? 1.0f : f);
      }
      break;
    }
    case FACTORY: {
      uint32_t cycle = static_cast<uint32_t>(elapsed / speed_ms(2000.0f, s.delay)) % 2;
      for (int i = 0; i < n; i++)
        out[i] = ((i + cycle) % 2 == 0) ? Color(r, g, b) : Color(255 - r, 255 - g, 255 - b);
      break;
    }
    case DEMO: {
      static const uint8_t ORDER[5] = {RAINBOW, BREATH, PATROL, FACTORY, MANUAL};
      this->render_effect_(ORDER[(elapsed / 5000) % 5], elapsed % 5000, out);
      return;
    }
    default:  // off, manual, normal: the colours Steam set
      for (int i = 0; i < n; i++)
        out[i] = Color(s.rgb[i][0], s.rgb[i][1], s.rgb[i][2]);
      break;
  }
}

void LightbarLink::render(light::AddressableLight &it) {
  const int count = it.size();
  if (!this->state_.enabled) {
    for (int i = 0; i < count; i++)
      it[i] = Color::BLACK;
    return;
  }
  Color src[SRC_LEDS];
  this->render_effect_(this->state_.effect, millis() - this->effect_start_ms_, src);
  // Steam's brightness is the light's brightness (see brightness()), applied by ESPHome
  // together with gamma, exactly as scaling here would be.
  for (int i = 0; i < count; i++)
    it[i] = src[i * SRC_LEDS / count];
}

bool LightbarLink::main_color(Color &out) const {
  const BarState &s = this->state_;
  switch (s.effect) {
    case RAINBOW:
      return false;
    case BREATH:
    case PATROL:
    case FACTORY:
    case DEMO:
      // Built from the first colour.
      out = Color(s.rgb[0][0], s.rgb[0][1], s.rgb[0][2]);
      return out.r || out.g || out.b;
    default: {
      // off, manual, normal: one colour per LED. Usually all the same; if not, average the lit ones.
      uint32_t r = 0, g = 0, b = 0, lit = 0;
      for (const auto &px : s.rgb) {
        if (px[0] || px[1] || px[2]) {
          r += px[0];
          g += px[1];
          b += px[2];
          lit++;
        }
      }
      if (lit == 0)
        return false;
      out = Color(r / lit, g / lit, b / lit);
      return true;
    }
  }
}

bool LightbarLink::last_main_color(Color &out) const {
  if (this->have_last_main_)
    out = this->last_main_;
  return this->have_last_main_;
}

const char *LightbarLink::own_effect() const {
  switch (this->state_.effect) {
    case RAINBOW:
    case DEMO:
      return "Rainbow";
    case BREATH:
      return "Breathe";
    case PATROL:
      return "Patrol";
    default:
      return "None";
  }
}

bool LightbarLink::is_lit() const {
  if (!this->state_.enabled || this->state_.scale == 0)
    return false;
  if (this->state_.effect == RAINBOW)
    return true;
  Color c;
  return this->main_color(c);
}

}  // namespace esphome::lightbar_link

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

#include "esphome/components/light/addressable_light.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

namespace esphome::lightbar_link {

static constexpr int SRC_LEDS = 17;  // Steam's light bar has 17 LEDs

enum Effect : uint8_t { OFF = 0, MANUAL, NORMAL, RAINBOW, BREATH, PATROL, FACTORY, DEMO, EFFECT_COUNT };

struct BarState {
  uint8_t version{1};
  uint8_t enabled{0};
  uint8_t effect{OFF};
  uint8_t delay{8};
  uint8_t scale{0x38};
  uint8_t rgb[SRC_LEDS][3]{};
} __attribute__((packed));

class LightbarLink : public Component, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_num_leds(int n) { this->num_leds_ = n; }
  void set_save_delay(uint32_t ms) { this->save_delay_ms_ = ms; }
  void set_bridge_version(int v) { this->bridge_version_ = v; }

  /// Draw the current SteamOS light bar into the strip. Call from an addressable_lambda.
  /// Steam's brightness is not applied here: set the light's brightness to brightness().
  void render(light::AddressableLight &it);

  /// What the bar looks like, for showing it in Home Assistant.
  /// False when Steam has the bar switched off (or all black, or at zero brightness).
  bool is_lit() const;
  /// Steam's brightness, 0-1.
  float brightness() const { return this->state_.scale / 255.0f; }
  /// One colour that stands for the bar: the colour its effects are built from, or for
  /// per-LED colours the average of the lit ones. False for rainbow, which has no one colour.
  bool main_color(Color &out) const;
  /// The last such colour Steam set, for while it shows rainbow. False if there hasn't been one
  /// since the board started.
  bool last_main_color(Color &out) const;

  /// The effect in Home Assistant's list that looks most like Steam's current one ("None" for
  /// plain colours), for when HA takes the bar over.
  const char *own_effect() const;

  /// True once settings have been received from SteamOS (now or before a restart). Until then
  /// render() shows Steam's start-up look (dim blue).
  bool has_state() const { return this->have_state_; }
  /// Seconds since the last line from the PC, or -1 if none since boot.
  int32_t seconds_since_update() const;
  std::string describe() const;
  /// The light bar bridge version this firmware goes with (BRIDGE_VERSION in the bridge).
  int bridge_version() const { return this->bridge_version_; }
  /// Version of the bridge on the PC, from its last good line: 1 for bridges from before
  /// versions were sent, -1 if nothing has arrived since boot.
  int pc_bridge_version() const { return this->pc_bridge_version_; }
  /// True when the PC's bridge is known to be older than bridge_version().
  bool bridge_outdated() const { return this->pc_bridge_version_ > 0 && this->pc_bridge_version_ < this->bridge_version_; }
  /// "Up to date (v2)", "Out of date (v1, latest v2)" and so on, for Home Assistant.
  std::string bridge_status() const;
  /// Counters for troubleshooting the USB link: "rx <bytes> B, <good> ok, <bad> bad".
  std::string link_stats() const;
  /// Good lines and bytes received since boot.
  uint32_t good_lines() const { return this->lines_ok_; }
  uint32_t rx_bytes() const { return this->rx_bytes_; }
  /// The link in words: "Working", "Garbled data from the PC" or "Nothing from the PC". Only
  /// leaves "Working" after LINK_QUIET_MS, so a PC restart doesn't show.
  const char *link_status() const;

  void add_on_change_callback(std::function<void()> &&cb) { this->change_callbacks_.add(std::move(cb)); }

 protected:
  void handle_line_();
  void remember_main_color_();
  void render_effect_(uint8_t effect, uint32_t elapsed, Color *out);

  int num_leds_{24};
  int bridge_version_{1};
  int pc_bridge_version_{-1};
  uint32_t save_delay_ms_{30000};

  BarState state_{};
  BarState saved_{};
  bool have_state_{false};
  bool dirty_{false};
  uint32_t changed_ms_{0};
  uint32_t last_line_ms_{0};
  bool got_line_{false};
  bool resuming_{true};  // no good line yet since boot or since the PC was last quiet
  uint32_t effect_start_ms_{0};
  Color last_main_{};
  bool have_last_main_{false};
  uint32_t last_hello_ms_{0};

  uint32_t rx_bytes_{0};
  uint8_t recent_[8]{};  // last bytes received, for troubleshooting
  uint32_t last_rx_ms_{0};
  uint32_t last_reinit_ms_{0};
  uint32_t reinits_{0};
  uint32_t quiet_reinits_{0};  // restarts since the PC last sent anything
  uint32_t lines_ok_{0};
  uint32_t lines_bad_{0};

  char line_[192];
  size_t line_len_{0};
  bool line_overflow_{false};

  ESPPreferenceObject pref_;
  CallbackManager<void()> change_callbacks_;
};

class SteamChangeTrigger : public Trigger<> {
 public:
  explicit SteamChangeTrigger(LightbarLink *parent) {
    parent->add_on_change_callback([this]() { this->trigger(); });
  }
};

}  // namespace esphome::lightbar_link

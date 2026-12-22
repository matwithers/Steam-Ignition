// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

namespace esphome::controller_wake {

using BdAddr = std::array<uint8_t, 6>;  // most significant byte first, as printed

/// What the Bluetooth controller task hands to the main loop.
struct RxEvent {
  enum Type : uint8_t { CMD_DONE, CLASSIC_CONN_REQ, BLE_ADV } type;
  uint8_t adv_type;    // BLE: 0 ADV_IND, 1 ADV_DIRECT_IND, ...
  uint8_t addr_type;   // BLE: 0 public, 1 random
  int8_t rssi;         // BLE only
  uint8_t ncmd;        // CMD_DONE: commands the controller can take now
  uint8_t status;      // CMD_DONE: status
  uint16_t opcode;     // CMD_DONE
  uint32_t cod;        // CLASSIC_CONN_REQ: class of device
  BdAddr addr;
};

class ControllerWake : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  // Build-time options
  void set_classic_enabled(bool v) { this->classic_enabled_ = v; }
  void set_cooldown(uint32_t ms) { this->cooldown_ms_ = ms; }
  void set_min_rssi(int v) { this->min_rssi_ = v; }

  /// Scan for BLE controllers too. Can change at run time: restarts the radio if it is listening.
  void set_ble_enabled(bool v);
  /// The PC's Bluetooth address ("AA:BB:CC:DD:EE:FF"). Empty clears it.
  /// Takes effect the next time listening starts. Returns false if it is not a valid address.
  bool set_host_address(const std::string &address);
  /// Comma or space separated list of controller addresses allowed to wake the PC.
  /// Empty: any device that pages the PC's address (Classic) or sends it a directed advert (BLE).
  /// Returns the number of valid addresses parsed.
  size_t set_controllers(const std::string &list);

  /// Start or stop listening. Safe to call repeatedly; the work happens in loop().
  void start() { this->want_running_ = true; }
  void stop() { this->want_running_ = false; }
  /// The allowed list as understood, normalised ("AA:BB:CC:DD:EE:FF, ..."), and how many
  /// entries of the last set_controllers() call could not be read.
  std::string controllers_string() const;
  size_t invalid_controllers() const { return this->invalid_controllers_; }
  /// Is this address already on the allowed list? (Any format set_controllers() accepts.)
  bool has_controller(const std::string &address) const;
  bool is_running() const { return this->state_ == State::RUNNING; }
  bool is_spoofing() const { return this->is_running() && this->spoofing_; }
  std::string host_address() const;

  void add_on_detected_callback(std::function<void(const std::string &, const std::string &)> &&cb) {
    this->detected_callback_.add(std::move(cb));
  }
  void add_on_seen_callback(std::function<void(const std::string &, const std::string &)> &&cb) {
    this->seen_callback_.add(std::move(cb));
  }
  void add_on_refused_callback(std::function<void(const std::string &, const std::string &)> &&cb) {
    this->refused_callback_.add(std::move(cb));
  }

  // Called from the Bluetooth controller task.
  int on_hci_packet_(uint8_t *data, uint16_t len);

 protected:
  enum class State : uint8_t { IDLE, RUNNING, FAILED };

  bool start_radio_();
  void stop_radio_();
  void queue_cmd_(uint16_t opcode, std::initializer_list<uint8_t> params);
  void queue_cmd_(uint16_t opcode, const uint8_t *params, size_t len);
  void send_pending_cmds_();
  void handle_event_(const RxEvent &ev);
  void report_(const BdAddr &addr, const char *kind, bool allowed, bool controller = true);
  bool is_allowed_(const BdAddr &addr) const;
  bool in_list_locked_(const BdAddr &addr) const;

  static bool parse_addr_(const std::string &s, BdAddr &out);
  static std::string format_addr_(const BdAddr &a);

  bool classic_enabled_{true};
  bool ble_enabled_{true};
  uint32_t cooldown_ms_{20000};
  int min_rssi_{-100};

  bool host_valid_{false};
  BdAddr host_{};
  BdAddr own_bt_mac_{};  // factory Bluetooth MAC, restored when not spoofing
  std::vector<BdAddr> controllers_;  // guarded by lock_
  size_t invalid_controllers_{0};
  mutable portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;

  bool want_running_{false};
  State state_{State::IDLE};
  bool spoofing_{false};
  uint32_t last_detect_ms_{0};
  bool detected_once_{false};

  QueueHandle_t rx_queue_{nullptr};
  std::atomic<int> cmd_credits_{1};
  // Radio activity, for the debug summary. Counted in the Bluetooth task, read in loop().
  std::atomic<uint32_t> adv_heard_{0};
  std::atomic<uint32_t> adv_kept_{0};
  uint32_t last_summary_ms_{0};
  std::deque<std::vector<uint8_t>> pending_cmds_;

  CallbackManager<void(const std::string &, const std::string &)> detected_callback_;
  CallbackManager<void(const std::string &, const std::string &)> seen_callback_;
  CallbackManager<void(const std::string &, const std::string &)> refused_callback_;
};

class DetectedTrigger : public Trigger<std::string, std::string> {
 public:
  explicit DetectedTrigger(ControllerWake *parent) {
    parent->add_on_detected_callback(
        [this](const std::string &address, const std::string &kind) { this->trigger(address, kind); });
  }
};

class SeenTrigger : public Trigger<std::string, std::string> {
 public:
  explicit SeenTrigger(ControllerWake *parent) {
    parent->add_on_seen_callback(
        [this](const std::string &address, const std::string &kind) { this->trigger(address, kind); });
  }
};

class RefusedTrigger : public Trigger<std::string, std::string> {
 public:
  explicit RefusedTrigger(ControllerWake *parent) {
    parent->add_on_refused_callback(
        [this](const std::string &address, const std::string &kind) { this->trigger(address, kind); });
  }
};

template<typename... Ts> class StartAction : public Action<Ts...>, public Parented<ControllerWake> {
 public:
  void play(const Ts &...x) override { this->parent_->start(); }
};

template<typename... Ts> class StopAction : public Action<Ts...>, public Parented<ControllerWake> {
 public:
  void play(const Ts &...x) override { this->parent_->stop(); }
};

}  // namespace esphome::controller_wake

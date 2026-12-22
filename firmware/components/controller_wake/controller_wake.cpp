// SPDX-License-Identifier: GPL-3.0-or-later
#include "controller_wake.h"

#include <cctype>
#include <cinttypes>
#include <cstring>

#include <esp_bt.h>
#include <esp_mac.h>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::controller_wake {

static const char *const TAG = "controller_wake";

// HCI packet indicators (H4) and opcodes.
static constexpr uint8_t H4_CMD = 0x01;
static constexpr uint8_t H4_EVT = 0x04;

static constexpr uint16_t op(uint16_t ogf, uint16_t ocf) { return (ogf << 10) | ocf; }
static constexpr uint16_t HCI_REJECT_CONNECTION_REQUEST = op(0x01, 0x000A);
static constexpr uint16_t HCI_SET_EVENT_MASK = op(0x03, 0x0001);
static constexpr uint16_t HCI_RESET = op(0x03, 0x0003);
static constexpr uint16_t HCI_WRITE_SCAN_ENABLE = op(0x03, 0x001A);
static constexpr uint16_t HCI_WRITE_PAGE_SCAN_ACTIVITY = op(0x03, 0x001C);
static constexpr uint16_t HCI_LE_SET_SCAN_PARAMETERS = op(0x08, 0x000B);
static constexpr uint16_t HCI_LE_SET_SCAN_ENABLE = op(0x08, 0x000C);

static constexpr uint8_t EVT_CONNECTION_REQUEST = 0x04;
static constexpr uint8_t EVT_COMMAND_COMPLETE = 0x0E;
static constexpr uint8_t EVT_COMMAND_STATUS = 0x0F;
static constexpr uint8_t EVT_LE_META = 0x3E;
static constexpr uint8_t LE_ADVERTISING_REPORT = 0x02;

static constexpr uint8_t ADV_DIRECT_IND = 0x01;
static constexpr uint32_t SUMMARY_INTERVAL_MS = 30000;

static ControllerWake *global_instance = nullptr;

static void vhci_send_available() {}
static int vhci_recv(uint8_t *data, uint16_t len) {
  if (global_instance == nullptr)
    return 0;
  return global_instance->on_hci_packet_(data, len);
}
static esp_vhci_host_callback_t vhci_callbacks = {
    .notify_host_send_available = vhci_send_available,
    .notify_host_recv = vhci_recv,
};

// Class of device: major class "peripheral", without the keyboard and pointing device bits.
// Headphones, keyboards and mice paired with the PC call it too.
static bool is_game_controller(uint32_t cod) { return (cod & 0x1F00) == 0x0500 && (cod & 0x00C0) == 0; }

// HCI sends addresses least significant byte first.
static BdAddr addr_from_hci(const uint8_t *p) {
  BdAddr a;
  for (int i = 0; i < 6; i++)
    a[i] = p[5 - i];
  return a;
}

// ---------------------------------------------------------------------------
// Setup and configuration

void ControllerWake::setup() {
  global_instance = this;
  // Starting the Bluetooth controller (esp_bt_controller_init/enable) blocks for about 0.3 s inside ESP-IDF.
  // It only happens when the PC turns off or sleeps, so allow it rather than warn about it.
  this->warn_if_blocking_over_ = 50;  // centiseconds: 500 ms
  esp_read_mac(this->own_bt_mac_.data(), ESP_MAC_BT);
  this->rx_queue_ = xQueueCreate(32, sizeof(RxEvent));
  if (this->rx_queue_ == nullptr) {
    ESP_LOGE(TAG, "Could not create queue");
    this->mark_failed();
  }
}

void ControllerWake::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Controller wake:\n"
                "  Classic BT: %s\n"
                "  BLE: %s\n"
                "  PC address: %s\n"
                "  Allowed controllers: %u (0 = any device that calls the PC)\n"
                "  Cooldown: %u ms\n"
                "  Min RSSI: %d dBm",
                YESNO(this->classic_enabled_), YESNO(this->ble_enabled_),
                this->host_valid_ ? format_addr_(this->host_).c_str() : "(not set)",
                (unsigned) this->controllers_.size(), (unsigned) this->cooldown_ms_, this->min_rssi_);
}

bool ControllerWake::set_host_address(const std::string &address) {
  BdAddr a;
  if (address.empty()) {
    this->host_valid_ = false;
    return true;
  }
  if (!parse_addr_(address, a) || (a[0] & 0x01)) {  // must be a unicast address
    ESP_LOGW(TAG, "Ignoring invalid PC Bluetooth address '%s'", address.c_str());
    return false;
  }
  bool changed = !this->host_valid_ || a != this->host_;
  this->host_ = a;
  this->host_valid_ = true;
  if (changed && this->state_ == State::RUNNING) {
    // The address is read when the controller starts, so restart it.
    ESP_LOGI(TAG, "PC address changed, restarting radio");
    this->stop_radio_();
  }
  return true;
}

void ControllerWake::set_ble_enabled(bool v) {
  if (v == this->ble_enabled_)
    return;
  this->ble_enabled_ = v;
  if (this->state_ == State::RUNNING) {
    // The radio mode is chosen when the controller starts, so restart it.
    ESP_LOGI(TAG, "BLE scanning %s, restarting radio", v ? "on" : "off");
    this->stop_radio_();
  }
}

size_t ControllerWake::set_controllers(const std::string &list) {
  std::vector<BdAddr> parsed;
  size_t invalid = 0;
  std::string token;
  auto flush = [&]() {
    if (token.empty())
      return;
    BdAddr a{};
    if (parse_addr_(token, a)) {
      bool dup = false;
      for (const auto &p : parsed)
        dup |= p == a;
      if (!dup)
        parsed.emplace_back(a);
    } else {
      invalid++;
      ESP_LOGW(TAG, "Ignoring invalid controller address '%s'", token.c_str());
    }
    token.clear();
  };
  for (char c : list) {
    if (c == ',' || c == ';' || std::isspace((unsigned char) c)) {
      flush();
    } else {
      token.push_back(c);
    }
  }
  flush();
  taskENTER_CRITICAL(&this->lock_);
  this->controllers_ = std::move(parsed);
  size_t n = this->controllers_.size();
  taskEXIT_CRITICAL(&this->lock_);
  this->invalid_controllers_ = invalid;
  ESP_LOGD(TAG, "%u allowed controller(s)", (unsigned) n);
  return n;
}

std::string ControllerWake::controllers_string() const {
  taskENTER_CRITICAL(&this->lock_);
  std::vector<BdAddr> copy = this->controllers_;
  taskEXIT_CRITICAL(&this->lock_);
  std::string out;
  for (const auto &a : copy) {
    if (!out.empty())
      out += ", ";
    out += format_addr_(a);
  }
  return out;
}

bool ControllerWake::has_controller(const std::string &address) const {
  BdAddr a;
  if (!parse_addr_(address, a))
    return false;
  taskENTER_CRITICAL(&this->lock_);
  bool found = this->in_list_locked_(a);
  taskEXIT_CRITICAL(&this->lock_);
  return found;
}

std::string ControllerWake::host_address() const {
  return this->host_valid_ ? format_addr_(this->host_) : std::string();
}

// ---------------------------------------------------------------------------
// Main loop

void ControllerWake::loop() {
  if (this->state_ == State::FAILED)
    return;

  if (this->want_running_ && this->state_ == State::IDLE) {
    if (!this->start_radio_()) {
      this->stop_radio_();
      this->state_ = State::FAILED;
      ESP_LOGE(TAG, "Bluetooth failed to start");
      this->status_set_error();
      return;
    }
  } else if (!this->want_running_ && this->state_ == State::RUNNING) {
    this->stop_radio_();
  }

  RxEvent ev;
  while (this->rx_queue_ != nullptr && xQueueReceive(this->rx_queue_, &ev, 0) == pdTRUE) {
    if (this->state_ == State::RUNNING)
      this->handle_event_(ev);
  }

  if (this->state_ == State::RUNNING) {
    this->send_pending_cmds_();
    // With debug logging on: show the radio is alive and what it hears, even when nothing calls the PC.
    const uint32_t now = millis();
    if (now - this->last_summary_ms_ >= SUMMARY_INTERVAL_MS) {
      this->last_summary_ms_ = now;
      if (this->ble_enabled_) {
        ESP_LOGV(TAG, "Still listening as %s: %" PRIu32 " BLE adverts heard, %" PRIu32 " from allowed or bonded devices",
                 this->spoofing_ ? "the PC" : "the board", this->adv_heard_.exchange(0), this->adv_kept_.exchange(0));
      } else {
        ESP_LOGV(TAG, "Still listening as %s (Classic only)", this->spoofing_ ? "the PC" : "the board");
      }
    }
  }
}

bool ControllerWake::start_radio_() {
  // The controller reads its address once, while it initialises.
  this->spoofing_ = this->host_valid_;
  const uint8_t *mac = this->spoofing_ ? this->host_.data() : this->own_bt_mac_.data();
  esp_err_t err = esp_iface_mac_addr_set(mac, ESP_MAC_BT);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Setting the Bluetooth address failed: %s", esp_err_to_name(err));
    return false;
  }

  esp_bt_mode_t mode;
  if (this->classic_enabled_ && this->ble_enabled_) {
    mode = ESP_BT_MODE_BTDM;
  } else if (this->classic_enabled_) {
    mode = ESP_BT_MODE_CLASSIC_BT;
  } else {
    mode = ESP_BT_MODE_BLE;
  }

  esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
  cfg.mode = mode;
  err = esp_bt_controller_init(&cfg);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_bt_controller_init failed: %s", esp_err_to_name(err));
    return false;
  }
  err = esp_bt_controller_enable(mode);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_bt_controller_enable failed: %s", esp_err_to_name(err));
    return false;
  }
  err = esp_vhci_host_register_callback(&vhci_callbacks);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_vhci_host_register_callback failed: %s", esp_err_to_name(err));
    return false;
  }

  this->pending_cmds_.clear();
  this->cmd_credits_ = 1;
  this->adv_heard_ = 0;
  this->adv_kept_ = 0;
  this->last_summary_ms_ = millis();
  this->state_ = State::RUNNING;

  this->queue_cmd_(HCI_RESET, {});
  // Default event mask plus LE Meta events (bit 61).
  this->queue_cmd_(HCI_SET_EVENT_MASK, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x1F, 0x00, 0x20});

  bool classic = this->classic_enabled_ && this->spoofing_;
  if (classic) {
    // Page scan every 640 ms for 22.5 ms: well inside the 1.28 s a paging device repeats over.
    this->queue_cmd_(HCI_WRITE_PAGE_SCAN_ACTIVITY, {0x00, 0x04, 0x24, 0x00});
    this->queue_cmd_(HCI_WRITE_SCAN_ENABLE, {0x02});  // page scan on, inquiry scan off
  }
  if (this->ble_enabled_) {
    // Passive scan, 60 ms interval, 30 ms window, public own address, accept all.
    this->queue_cmd_(HCI_LE_SET_SCAN_PARAMETERS, {0x00, 0x60, 0x00, 0x30, 0x00, 0x00, 0x00});
    this->queue_cmd_(HCI_LE_SET_SCAN_ENABLE, {0x01, 0x00});
  }

  ESP_LOGI(TAG, "Listening for controllers (%s%s%s), Bluetooth address %s", classic ? "Classic" : "",
           classic && this->ble_enabled_ ? " + " : "", this->ble_enabled_ ? "BLE" : "",
           format_addr_(this->spoofing_ ? this->host_ : this->own_bt_mac_).c_str());
  if (this->classic_enabled_ && !this->spoofing_)
    ESP_LOGW(TAG, "No PC Bluetooth address set: Classic controllers can't be detected");
  this->status_clear_warning();
  return true;
}

void ControllerWake::stop_radio_() {
  esp_bt_controller_status_t st = esp_bt_controller_get_status();
  if (st == ESP_BT_CONTROLLER_STATUS_ENABLED)
    esp_bt_controller_disable();
  if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED)
    esp_bt_controller_deinit();
  this->pending_cmds_.clear();
  if (this->rx_queue_ != nullptr)
    xQueueReset(this->rx_queue_);
  // Give the Bluetooth MAC back, so the next start does not reuse the PC's by accident.
  esp_iface_mac_addr_set(this->own_bt_mac_.data(), ESP_MAC_BT);
  if (this->state_ == State::RUNNING)
    ESP_LOGI(TAG, "Stopped listening%s", this->spoofing_ ? ", PC Bluetooth address released" : "");
  this->spoofing_ = false;
  this->state_ = State::IDLE;
}

// ---------------------------------------------------------------------------
// HCI

void ControllerWake::queue_cmd_(uint16_t opcode, std::initializer_list<uint8_t> params) {
  std::vector<uint8_t> p(params);
  this->queue_cmd_(opcode, p.data(), p.size());
}

void ControllerWake::queue_cmd_(uint16_t opcode, const uint8_t *params, size_t len) {
  std::vector<uint8_t> pkt;
  pkt.reserve(4 + len);
  pkt.push_back(H4_CMD);
  pkt.push_back(opcode & 0xFF);
  pkt.push_back(opcode >> 8);
  pkt.push_back(static_cast<uint8_t>(len));
  pkt.insert(pkt.end(), params, params + len);
  this->pending_cmds_.push_back(std::move(pkt));
}

void ControllerWake::send_pending_cmds_() {
  while (!this->pending_cmds_.empty() && this->cmd_credits_ > 0 && esp_vhci_host_check_send_available()) {
    auto &pkt = this->pending_cmds_.front();
    this->cmd_credits_--;
    ESP_LOGV(TAG, "HCI command 0x%02X%02X sent (%u parameter bytes)", pkt[2], pkt[1], (unsigned) pkt[3]);
    esp_vhci_host_send_packet(pkt.data(), pkt.size());
    this->pending_cmds_.pop_front();
  }
}

int ControllerWake::on_hci_packet_(uint8_t *data, uint16_t len) {
  // Runs in the Bluetooth controller task: parse, filter, queue. No logging here.
  if (len < 3 || data[0] != H4_EVT)
    return 0;
  const uint8_t code = data[1];
  const uint8_t plen = data[2];
  const uint8_t *p = data + 3;
  if (plen + 3 > len)
    return 0;

  RxEvent ev{};
  switch (code) {
    case EVT_COMMAND_COMPLETE:
      if (plen < 3)
        return 0;
      ev.type = RxEvent::CMD_DONE;
      ev.ncmd = p[0];
      ev.opcode = p[1] | (p[2] << 8);
      ev.status = plen >= 4 ? p[3] : 0;
      this->cmd_credits_ = ev.ncmd;
      break;
    case EVT_COMMAND_STATUS:
      if (plen < 4)
        return 0;
      ev.type = RxEvent::CMD_DONE;
      ev.status = p[0];
      ev.ncmd = p[1];
      ev.opcode = p[2] | (p[3] << 8);
      this->cmd_credits_ = ev.ncmd;
      break;
    case EVT_CONNECTION_REQUEST:
      if (plen < 10)
        return 0;
      ev.type = RxEvent::CLASSIC_CONN_REQ;
      ev.addr = addr_from_hci(p);
      ev.cod = p[6] | (p[7] << 8) | (p[8] << 16);
      break;
    case EVT_LE_META: {
      if (plen < 2 || p[0] != LE_ADVERTISING_REPORT)
        return 0;
      uint8_t n = p[1];
      const uint8_t *r = p + 2;
      const uint8_t *end = p + plen;
      for (uint8_t i = 0; i < n; i++) {
        if (r + 9 > end)
          break;
        uint8_t dlen = r[8];
        if (r + 9 + dlen + 1 > end)
          break;
        RxEvent adv{};
        adv.type = RxEvent::BLE_ADV;
        adv.adv_type = r[0];
        adv.addr_type = r[1];
        adv.addr = addr_from_hci(r + 2);
        adv.rssi = static_cast<int8_t>(r[9 + dlen]);
        r += 10 + dlen;
        this->adv_heard_++;
        // Most adverts are from unrelated devices: only pass on directed adverts (addressed to us,
        // which means to the PC while spoofing) and adverts from allowed controllers.
        bool keep = adv.adv_type == ADV_DIRECT_IND;
        if (!keep) {
          taskENTER_CRITICAL(&this->lock_);
          keep = this->in_list_locked_(adv.addr);
          taskEXIT_CRITICAL(&this->lock_);
        }
        if (keep) {
          this->adv_kept_++;
          xQueueSend(this->rx_queue_, &adv, 0);
        }
      }
      return 0;
    }
    default:
      return 0;
  }
  xQueueSend(this->rx_queue_, &ev, 0);
  return 0;
}

void ControllerWake::handle_event_(const RxEvent &ev) {
  switch (ev.type) {
    case RxEvent::CMD_DONE:
      if (ev.status != 0) {
        ESP_LOGW(TAG, "HCI command 0x%04X failed, status 0x%02X", ev.opcode, ev.status);
      } else {
        ESP_LOGV(TAG, "HCI command 0x%04X ok", ev.opcode);
      }
      break;

    case RxEvent::CLASSIC_CONN_REQ: {
      // Turn it down straight away: the controller keeps trying and connects to the PC once it is up.
      uint8_t params[7];
      for (int i = 0; i < 6; i++)
        params[i] = ev.addr[5 - i];
      params[6] = 0x0F;  // rejected: unacceptable BD_ADDR
      this->queue_cmd_(HCI_REJECT_CONNECTION_REQUEST, params, sizeof(params));
      ESP_LOGD(TAG, "Classic connection request from %s (class 0x%06X)", format_addr_(ev.addr).c_str(),
               (unsigned) ev.cod);
      this->report_(ev.addr, "classic", this->is_allowed_(ev.addr), is_game_controller(ev.cod));
      break;
    }

    case RxEvent::BLE_ADV: {
      if (ev.rssi < this->min_rssi_) {
        ESP_LOGV(TAG, "BLE advert from %s ignored: RSSI %d below %d", format_addr_(ev.addr).c_str(), ev.rssi,
                 this->min_rssi_);
        break;
      }
      bool directed = ev.adv_type == ADV_DIRECT_IND;
      ESP_LOGV(TAG, "BLE advert type %u from %s, RSSI %d", ev.adv_type, format_addr_(ev.addr).c_str(), ev.rssi);
      // A directed advert only reaches us while we hold the PC's address, so it is a device bonded to the PC.
      bool allowed = directed ? this->is_allowed_(ev.addr) : true;  // undirected already matched the list
      this->report_(ev.addr, directed ? "ble-directed" : "ble", allowed);
      break;
    }
  }
}

void ControllerWake::report_(const BdAddr &addr, const char *kind, bool allowed, bool controller) {
  const std::string a = format_addr_(addr);
  const std::string k(kind);
  this->seen_callback_.call(a, k);
  if (!allowed) {
    ESP_LOGI(TAG, "%s (%s) is not on the allowed list, ignoring", a.c_str(), kind);
    if (controller)
      this->refused_callback_.call(a, k);
    return;
  }
  const uint32_t now = millis();
  if (this->detected_once_ && now - this->last_detect_ms_ < this->cooldown_ms_) {
    ESP_LOGV(TAG, "%s (%s) allowed, but still in the %" PRIu32 " s cooldown since the last wake", a.c_str(), kind,
             this->cooldown_ms_ / 1000);
    return;
  }
  this->detected_once_ = true;
  this->last_detect_ms_ = now;
  ESP_LOGI(TAG, "Controller %s detected (%s)", a.c_str(), kind);
  this->detected_callback_.call(a, k);
}

bool ControllerWake::is_allowed_(const BdAddr &addr) const {
  taskENTER_CRITICAL(&this->lock_);
  bool ok = this->controllers_.empty() || this->in_list_locked_(addr);
  taskEXIT_CRITICAL(&this->lock_);
  return ok;
}

bool ControllerWake::in_list_locked_(const BdAddr &addr) const {
  for (const auto &c : this->controllers_) {
    if (c == addr)
      return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// Helpers

bool ControllerWake::parse_addr_(const std::string &s, BdAddr &out) {
  int nibbles = 0;
  uint8_t bytes[6] = {0};
  for (char c : s) {
    if (c == ':' || c == '-')
      continue;
    int v;
    if (c >= '0' && c <= '9') {
      v = c - '0';
    } else if (c >= 'a' && c <= 'f') {
      v = c - 'a' + 10;
    } else if (c >= 'A' && c <= 'F') {
      v = c - 'A' + 10;
    } else {
      return false;
    }
    if (nibbles >= 12)
      return false;
    bytes[nibbles / 2] = (bytes[nibbles / 2] << 4) | v;
    nibbles++;
  }
  if (nibbles != 12)
    return false;
  std::memcpy(out.data(), bytes, 6);
  return true;
}

std::string ControllerWake::format_addr_(const BdAddr &a) {
  char buf[18];
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", a[0], a[1], a[2], a[3], a[4], a[5]);
  return buf;
}

}  // namespace esphome::controller_wake

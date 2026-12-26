#include "emax_weather.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace emax_weather {

static const char *const TAG = "emax_weather";

// A new station must be heard in two bursts at least this far apart (and
// within the window) before a slot takes it, so a noise frame that happens
// to pass the 8-bit checksum cannot claim a slot.
static const uint32_t CONFIRM_MIN_GAP_MS = 10000;
static const uint32_t CONFIRM_WINDOW_MS = 10 * 60 * 1000;
static const size_t MAX_CANDIDATES = 16;

std::vector<EmaxWeather *> EmaxWeather::instances_;
std::vector<EmaxWeather::Candidate> EmaxWeather::candidates_;
std::vector<EmaxWeather::Heard> EmaxWeather::heard_;
static const size_t MAX_HEARD = 8;
static const uint32_t HEARD_KEEP_MS = 30 * 60 * 1000;

static const char *layout_name(EmaxLayout l) {
  switch (l) {
    case EmaxLayout::UV_LUX:
      return "Emax-W6 (UV/lux)";
    case EmaxLayout::GUST:
      return "Emax-EM3551H (gust)";
    case EmaxLayout::TEMP_HUM:
      return "Temp/hum sensor";
    default:
      return "Emax (unknown layout)";
  }
}

void EmaxWeather::setup() {
  instances_.push_back(this);  // the radio listener is registered by codegen
  if (this->fixed_ && this->station_id_ == 0)
    this->publish_station_text_("not set - see Stations heard");
  if (this->auto_) {
    this->pref_ = global_preferences->make_preference<uint32_t>(this->pref_hash_);
    uint32_t key = 0;
    if (this->pref_.load(&key) && key != 0) {
      this->key_ = key;
      this->station_id_ = key & 0xFFF;
      this->assigned_ = true;
      char buf[48];
      snprintf(buf, sizeof(buf), "id %u (%s, waiting)", this->station_id_,
               (key & 0x20000u) ? "temp/hum" : "weather");
      this->publish_station_text_(buf);
    } else {
      this->publish_station_text_("free - listening");
    }
  }
  if (this->rain_stats_on_) {
    this->rain_pref_ = global_preferences->make_preference<RainStats::State>(this->rain_pref_hash_);
    RainStats::State state;
    if (this->rain_pref_.load(&state))
      this->rain_stats_.restore(state);
    this->set_interval(30000, [this]() { this->update_rain_stats_(); });
  }
}

void EmaxWeather::rain_received_(const EmaxReading &r, uint32_t now) {
  // Without a fixed station or slot, frames of several stations mix here.
  if (!this->rain_stats_on_ || !(this->fixed_ || this->auto_))
    return;
  if (this->rain_stats_.on_counter(r.id, r.rain_raw, now))
    this->rain_pref_.save(&this->rain_stats_.state());
  this->update_rain_stats_();
}

void EmaxWeather::update_rain_stats_() {
  const uint32_t now = millis();
  uint32_t month = 0;
#ifdef USE_TIME
  if (this->time_ != nullptr) {
    const ESPTime t = this->time_->now();
    if (t.is_valid())
      month = RainStats::month_index(t.year, t.month);
  }
#endif
  // save() only marks the value; ESPHome writes it to flash at most once per
  // flash_write_interval (1 min by default).
  if (this->rain_stats_.tick(now, month))
    this->rain_pref_.save(&this->rain_stats_.state());
#ifdef USE_SENSOR
  if (this->rain_hour_ != nullptr) {
    const float mm = this->rain_stats_.hour_valid(now) ? this->rain_stats_.hour_ticks() * RAIN_MM_PER_TICK : NAN;
    if (std::isnan(mm) ? this->rain_hour_->has_state() && !std::isnan(this->rain_hour_->state)
                       : !this->rain_hour_->has_state() || this->rain_hour_->state != mm)
      this->rain_hour_->publish_state(mm);
  }
  if (this->rain_month_ != nullptr && month != 0 && this->rain_stats_.month_valid()) {
    const float mm = this->rain_stats_.month_ticks() * RAIN_MM_PER_TICK;
    if (!this->rain_month_->has_state() || this->rain_month_->state != mm)
      this->rain_month_->publish_state(mm);
  }
#endif
}

void EmaxWeather::dump_config() {
  ESP_LOGCONFIG(TAG, "Emax weather station receiver:");
  if (this->fixed_ && this->station_id_ == 0) {
    ESP_LOGW(TAG, "  Station id: not set - pick one from the stations heard");
  } else if (this->fixed_) {
    ESP_LOGCONFIG(TAG, "  Station id: %u (0x%03X)", this->station_id_, this->station_id_);
  } else if (this->auto_) {
    if (this->assigned_) {
      ESP_LOGCONFIG(TAG, "  Slot: holds station id %u (0x%03X)", this->station_id_, this->station_id_);
    } else {
      ESP_LOGCONFIG(TAG, "  Slot: free, takes the next new station");
    }
  } else {
    ESP_LOGW(TAG, "  Station id: ANY - every station in range is published here. Set station_id.");
  }
  ESP_LOGCONFIG(TAG, "  Repeat window: %" PRIu32 " ms", this->repeat_window_ms_);
}

bool EmaxWeather::owns_(const EmaxReading &r) const {
  if (this->fixed_)
    return this->station_id_ != 0 && r.id == this->station_id_;
  if (this->auto_)
    return this->assigned_ && key_of(r) == this->key_;
  return true;  // neither: discovery mode, takes everything
}

bool EmaxWeather::owned_by_anyone_(const EmaxReading &r) const {
  for (auto *inst : instances_) {
    if ((inst->fixed_ || inst->auto_) && inst->owns_(r))
      return true;
  }
  return false;
}

bool EmaxWeather::first_free_slot_() const {
  for (auto *inst : instances_) {
    if (inst->auto_ && !inst->assigned_)
      return inst == this;
  }
  return false;
}

bool EmaxWeather::candidate_confirmed_(uint32_t key, uint32_t now) {
  for (auto it = candidates_.begin(); it != candidates_.end(); ++it) {
    if (it->key != key)
      continue;
    const uint32_t age = now - it->first_ms;
    if (age >= CONFIRM_MIN_GAP_MS && age <= CONFIRM_WINDOW_MS) {
      candidates_.erase(it);
      return true;
    }
    if (age > CONFIRM_WINDOW_MS)
      it->first_ms = now;  // too old: start over
    return false;
  }
  if (candidates_.size() >= MAX_CANDIDATES)
    candidates_.erase(candidates_.begin());
  candidates_.push_back({key, now});
  return false;
}

void EmaxWeather::claim_(const EmaxReading &r) {
  this->key_ = key_of(r);
  this->station_id_ = r.id;
  this->assigned_ = true;
  this->pref_.save(&this->key_);
  global_preferences->sync();
  ESP_LOGI(TAG, "Slot now holds %s id %u (0x%03X) ch %u", layout_name(r.layout), r.id, r.id, r.channel);
}

void EmaxWeather::release() {
  if (!this->auto_)
    return;
  ESP_LOGI(TAG, "Slot released station id %u", this->station_id_);
  this->assigned_ = false;
  this->key_ = 0;
  this->last_frame_bytes_.clear();
  uint32_t zero = 0;
  this->pref_.save(&zero);
  global_preferences->sync();
  this->publish_station_text_("free - listening");
}

void EmaxWeather::change_station_id(uint16_t id) {
  if (this->auto_ || (this->fixed_ && id == this->station_id_))
    return;
  this->fixed_ = true;
  this->station_id_ = id;
  this->last_frame_bytes_.clear();
  if (id == 0) {
    ESP_LOGI(TAG, "Station id cleared");
    this->publish_station_text_("not set - see Stations heard");
    return;
  }
  ESP_LOGI(TAG, "Station id set to %u (0x%03X)", id, id);
  char buf[40];
  snprintf(buf, sizeof(buf), "id %u (waiting)", id);
  this->publish_station_text_(buf);
  for (auto *inst : instances_) {
    if (inst->auto_ && inst->assigned_ && inst->station_id_ == id)
      inst->release();
  }
}

void EmaxWeather::note_heard_(const EmaxReading &r, float rssi, uint32_t now) {
  const uint32_t key = key_of(r);
  Heard *slot = nullptr;
  for (auto &h : heard_) {
    if (h.key == key)
      slot = &h;
  }
  if (slot == nullptr) {
    if (heard_.size() >= MAX_HEARD) {
      auto oldest = heard_.begin();
      for (auto it = heard_.begin(); it != heard_.end(); ++it) {
        if (now - it->last_ms > now - oldest->last_ms)
          oldest = it;
      }
      heard_.erase(oldest);
    }
    heard_.push_back({});
    slot = &heard_.back();
  }
  *slot = {key, r.id, r.channel, emax_is_weather_station(r), r.temperature_c, r.humidity, rssi, now};
}

std::string EmaxWeather::heard_ids() {
  const uint32_t now = millis();
  std::vector<const Heard *> list;
  for (auto &h : heard_) {
    if (now - h.last_ms <= HEARD_KEEP_MS)
      list.push_back(&h);
  }
  // By id, so the text only changes when a station comes or goes.
  std::sort(list.begin(), list.end(), [](const Heard *a, const Heard *b) { return a->key < b->key; });
  if (list.empty())
    return "none yet";
  std::string out;
  char buf[16];
  for (const Heard *h : list) {
    snprintf(buf, sizeof(buf), "%s%u%s", out.empty() ? "" : ", ", h->id, h->weather_station ? "" : " (T/H)");
    out += buf;
  }
  return out;
}

void EmaxWeather::publish_station_text_(const char *text) {
#ifdef USE_TEXT_SENSOR
  if (this->station_ != nullptr)
    this->station_->publish_state(text);
#endif
}

void EmaxWeather::on_packet(const std::vector<uint8_t> &packet, float rssi, float snr) {
  char hex[2 * EMAX_FRAME_LEN + 1];  // packet is at most payload_length (32) bytes
  format_hex_to(hex, packet);
  // Only the first instance logs shared events, so the log is not repeated.
  const bool log_shared = !instances_.empty() && instances_.front() == this;
  if (log_shared) {
    ESP_LOGV(TAG, "frame %s rssi=%.1f", hex, rssi);
  }

  EmaxReading r;
  const EmaxStatus st = emax_decode(packet.data(), packet.size(), r);
  if (st == EmaxStatus::TOO_SHORT) {
    if (log_shared)
      ESP_LOGW(TAG, "Frame too short: %u bytes", (unsigned) packet.size());
    return;
  }
  if (st == EmaxStatus::BAD_CHECKSUM) {
    this->n_bad_++;
#ifdef USE_SENSOR
    if (this->checksum_errors_ != nullptr)
      this->checksum_errors_->publish_state(this->n_bad_);
#endif
    if (log_shared)
      ESP_LOGD(TAG, "Checksum fail (calc %02X, frame %02X) rssi=%.1f", emax_checksum(packet.data()), packet[31],
               rssi);
    return;
  }

  const uint32_t now = millis();
  if (log_shared)
    note_heard_(r, rssi, now);
  if (!this->owns_(r)) {
    if (this->auto_ && !this->assigned_ && !this->owned_by_anyone_(r) && this->first_free_slot_()) {
      if (!this->candidate_confirmed_(key_of(r), now)) {
        ESP_LOGD(TAG, "New %s id %u ch %u heard (rssi %.1f); a slot takes it if heard again", layout_name(r.layout),
                 r.id, r.channel, rssi);
        return;
      }
      this->claim_(r);
    } else {
      bool free_slot = false;
      for (auto *inst : instances_)
        free_slot |= inst->auto_ && !inst->assigned_;
      if (log_shared && !free_slot && !this->owned_by_anyone_(r))
        ESP_LOGD(TAG, "Unassigned %s id %u ch %u: %.1f C %u%% (rssi %.1f) - no free slot", layout_name(r.layout), r.id,
                 r.channel, r.temperature_c, r.humidity, rssi);
      return;
    }
  }

  // One burst carries the same frame several times: publish it once.
  if (packet == this->last_frame_bytes_ && now - this->last_frame_ms_ < this->repeat_window_ms_)
    return;
  this->last_frame_bytes_ = packet;
  this->last_frame_ms_ = now;
  this->last_rssi_ = rssi;
  this->last_reading_ = r;
  this->n_good_++;

  if (emax_is_weather_station(r)) {
    ESP_LOGD(TAG, "%s id %u ch %u: %.2f C %u%% wind %.1f gust %.1f km/h dir %u rain %.1f mm bat %s rssi %.1f",
             layout_name(r.layout), r.id, r.channel, r.temperature_c, r.humidity, r.wind_avg_km_h, r.wind_max_km_h,
             r.wind_dir_deg, r.rain_mm, r.battery_low ? "LOW" : "ok", rssi);
  } else {
    ESP_LOGD(TAG, "%s id %u ch %u: %.2f C %u%% bat %s rssi %.1f", layout_name(r.layout), r.id, r.channel,
             r.temperature_c, r.humidity, r.battery_low ? "LOW" : "ok", rssi);
  }
  ESP_LOGD(TAG, "  frame %s", hex);
  this->publish_(r, hex, rssi);
  if (emax_is_weather_station(r))
    this->rain_received_(r, now);
}

void EmaxWeather::publish_(const EmaxReading &r, const char *frame_hex, float rssi) {
  const bool ws = emax_is_weather_station(r);
#ifdef USE_SENSOR
  if (this->temperature_ != nullptr)
    this->temperature_->publish_state(r.temperature_c);
  if (this->humidity_ != nullptr)
    this->humidity_->publish_state(r.humidity);
  if (ws) {
    if (this->wind_speed_ != nullptr)
      this->wind_speed_->publish_state(r.wind_avg_km_h);
    if (this->wind_gust_ != nullptr && r.layout == EmaxLayout::GUST)
      this->wind_gust_->publish_state(r.wind_max_km_h);
    if (this->wind_direction_ != nullptr)
      this->wind_direction_->publish_state(r.wind_dir_deg);
    if (this->rain_ != nullptr)
      this->rain_->publish_state(r.rain_mm);
    if (this->uv_index_ != nullptr && r.layout == EmaxLayout::UV_LUX)
      this->uv_index_->publish_state(r.uv_index);
    if (this->illuminance_ != nullptr && r.layout == EmaxLayout::UV_LUX)
      this->illuminance_->publish_state(r.light_lux);
  }
  if (this->rssi_ != nullptr)
    this->rssi_->publish_state(rssi);
  if (this->frames_received_ != nullptr)
    this->frames_received_->publish_state(this->n_good_);
#endif
#ifdef USE_BINARY_SENSOR
  if (this->battery_low_ != nullptr)
    this->battery_low_->publish_state(r.battery_low);
  if (this->pairing_ != nullptr)
    this->pairing_->publish_state(r.pairing);
#endif
#ifdef USE_TEXT_SENSOR
  if (this->last_frame_ != nullptr)
    this->last_frame_->publish_state(frame_hex);
  if (this->station_ != nullptr) {
    char buf[48];
    snprintf(buf, sizeof(buf), "%s id %u ch %u", layout_name(r.layout), r.id, r.channel);
    if (this->station_->get_state() != buf)
      this->station_->publish_state(buf);
  }
#endif
}

}  // namespace emax_weather
}  // namespace esphome

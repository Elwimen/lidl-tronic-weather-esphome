#pragma once

#include <cmath>
#include <string>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#ifdef EMAX_WEATHER_SX126X
#include "esphome/components/sx126x/sx126x.h"
#endif
#ifdef EMAX_WEATHER_SX127X
#include "esphome/components/sx127x/sx127x.h"
#endif
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif

#include "emax_decode.h"
#include "rain_stats.h"

namespace esphome {
namespace emax_weather {

// One instance = one outdoor unit. Either
//   - fixed:  station_id set, takes frames with that id;
//   - slot:   auto_assign, claims the first station no other instance takes
//             (after it was heard in two separate bursts), and keeps it in
//             flash across reboots until release() is called.
class EmaxWeather : public Component
#ifdef EMAX_WEATHER_SX126X
    ,
                    public sx126x::SX126xListener
#endif
#ifdef EMAX_WEATHER_SX127X
    ,
                    public sx127x::SX127xListener
#endif
{
 public:
  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }
  void on_packet(const std::vector<uint8_t> &packet, float rssi, float snr) override;

  void set_station_id(uint16_t id) {
    this->station_id_ = id;
    this->fixed_ = true;
  }
  void set_auto_assign(uint32_t pref_hash) {
    this->auto_ = true;
    this->pref_hash_ = pref_hash;
  }
  void set_repeat_window(uint32_t ms) { this->repeat_window_ms_ = ms; }

  // Forget the claimed station (slot mode): the next new station is taken.
  void release();

  // Change the main station's id at runtime (e.g. from a number entity).
  // 0 = not set: nothing is published until an id is given. A slot that
  // holds the new id lets it go.
  void change_station_id(uint16_t id);

  // Ids of the stations heard in the last 30 min, "234, 416 (T/H)" - for a
  // text sensor or the OLED.
  static std::string heard_ids();
  struct Heard {
    uint32_t key;
    uint16_t id;
    uint8_t channel;
    bool weather_station;
    float temperature_c;
    uint8_t humidity;
    float rssi;
    uint32_t last_ms;
  };
  static const std::vector<Heard> &heard() { return heard_; }

  // For display lambdas.
  uint32_t get_last_frame_ms() const { return this->last_frame_ms_; }
  bool has_frame() const { return this->n_good_ > 0; }
  uint32_t get_frames_received() const { return this->n_good_; }
  uint32_t get_checksum_errors() const { return this->n_bad_; }
  float get_last_rssi() const { return this->last_rssi_; }
  const EmaxReading &get_last_reading() const { return this->last_reading_; }
  bool is_slot() const { return this->auto_; }
  bool is_assigned() const { return this->fixed_ || this->assigned_; }
  uint16_t get_station_id() const { return this->station_id_; }
  static const std::vector<EmaxWeather *> &instances() { return instances_; }

  // Flash key of the rain statistics; also turns them on.
  void set_rain_stats(uint32_t pref_hash) {
    this->rain_stats_on_ = true;
    this->rain_pref_hash_ = pref_hash;
  }
#ifdef USE_TIME
  void set_time(time::RealTimeClock *t) { this->time_ = t; }
#endif

#ifdef USE_SENSOR
  void set_temperature_sensor(sensor::Sensor *s) { this->temperature_ = s; }
  void set_humidity_sensor(sensor::Sensor *s) { this->humidity_ = s; }
  void set_wind_speed_sensor(sensor::Sensor *s) { this->wind_speed_ = s; }
  void set_wind_gust_sensor(sensor::Sensor *s) { this->wind_gust_ = s; }
  void set_wind_direction_sensor(sensor::Sensor *s) { this->wind_direction_ = s; }
  void set_rain_sensor(sensor::Sensor *s) { this->rain_ = s; }
  void set_rain_hour_sensor(sensor::Sensor *s) { this->rain_hour_ = s; }
  void set_rain_month_sensor(sensor::Sensor *s) { this->rain_month_ = s; }
  void set_uv_index_sensor(sensor::Sensor *s) { this->uv_index_ = s; }
  void set_illuminance_sensor(sensor::Sensor *s) { this->illuminance_ = s; }
  void set_rssi_sensor(sensor::Sensor *s) { this->rssi_ = s; }
  void set_frames_received_sensor(sensor::Sensor *s) { this->frames_received_ = s; }
  void set_checksum_errors_sensor(sensor::Sensor *s) { this->checksum_errors_ = s; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_battery_low_binary_sensor(binary_sensor::BinarySensor *s) { this->battery_low_ = s; }
  void set_pairing_binary_sensor(binary_sensor::BinarySensor *s) { this->pairing_ = s; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_last_frame_text_sensor(text_sensor::TextSensor *s) { this->last_frame_ = s; }
  void set_station_text_sensor(text_sensor::TextSensor *s) { this->station_ = s; }
#endif

 protected:
  // Station key: id plus frame type, so a temp/hum sensor and a weather
  // station that happen to share an id stay apart in slots.
  static uint32_t key_of(const EmaxReading &r) {
    return (emax_is_weather_station(r) ? 0x10000u : 0x20000u) | r.id;
  }
  bool owns_(const EmaxReading &r) const;
  bool owned_by_anyone_(const EmaxReading &r) const;
  bool first_free_slot_() const;
  bool candidate_confirmed_(uint32_t key, uint32_t now);
  void claim_(const EmaxReading &r);
  void publish_station_text_(const char *text);
  void publish_(const EmaxReading &r, const char *frame_hex, float rssi);

  void rain_received_(const EmaxReading &r, uint32_t now);
  void update_rain_stats_();

  static std::vector<EmaxWeather *> instances_;
  struct Candidate {
    uint32_t key;
    uint32_t first_ms;
  };
  static std::vector<Candidate> candidates_;
  static std::vector<Heard> heard_;
  static void note_heard_(const EmaxReading &r, float rssi, uint32_t now);

  bool fixed_{false};
  bool auto_{false};
  bool assigned_{false};
  uint32_t key_{0};  // slot mode: claimed key
  uint32_t pref_hash_{0};
  ESPPreferenceObject pref_;
  uint16_t station_id_{0};
  uint32_t repeat_window_ms_{5000};
  std::vector<uint8_t> last_frame_bytes_;
  uint32_t last_frame_ms_{0};
  uint32_t n_good_{0};
  uint32_t n_bad_{0};
  float last_rssi_{NAN};
  EmaxReading last_reading_{};
  bool rain_stats_on_{false};
  uint32_t rain_pref_hash_{0};
  ESPPreferenceObject rain_pref_;
  RainStats rain_stats_;
#ifdef USE_TIME
  time::RealTimeClock *time_{nullptr};
#endif

#ifdef USE_SENSOR
  sensor::Sensor *temperature_{nullptr};
  sensor::Sensor *humidity_{nullptr};
  sensor::Sensor *wind_speed_{nullptr};
  sensor::Sensor *wind_gust_{nullptr};
  sensor::Sensor *wind_direction_{nullptr};
  sensor::Sensor *rain_{nullptr};
  sensor::Sensor *rain_hour_{nullptr};
  sensor::Sensor *rain_month_{nullptr};
  sensor::Sensor *uv_index_{nullptr};
  sensor::Sensor *illuminance_{nullptr};
  sensor::Sensor *rssi_{nullptr};
  sensor::Sensor *frames_received_{nullptr};
  sensor::Sensor *checksum_errors_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *battery_low_{nullptr};
  binary_sensor::BinarySensor *pairing_{nullptr};
#endif
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *last_frame_{nullptr};
  text_sensor::TextSensor *station_{nullptr};
#endif
};

}  // namespace emax_weather
}  // namespace esphome

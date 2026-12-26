#pragma once
// Rain in the last 60 minutes and in the current calendar month, from the
// sensor's running counter (no ESPHome dependencies, so it can be unit-tested
// on a PC). All amounts are in counter ticks of 0.2 mm.

#include <cstdint>

namespace esphome {
namespace emax_weather {

static const float RAIN_MM_PER_TICK = 0.2f;

class RainStats {
 public:
  // Kept in flash. Change RAIN_STATE_VERSION in sensor.py with this layout.
  struct State {
    uint32_t station;     // id the counter belongs to, NO_STATION = none yet
    uint32_t counter;     // last accepted counter value
    uint32_t month;       // year * 12 + month - 1 of month_ticks, 0 = none yet
    uint32_t month_ticks;
    uint32_t undated_ticks;  // rain seen while the clock was not set yet
  };
  static const uint32_t NO_STATION = 0xFFFFFFFF;

  static uint32_t month_index(uint32_t year, uint32_t month) { return year * 12 + month - 1; }

  void restore(const State &s) { this->state_ = s; }
  const State &state() const { return this->state_; }

  // One received counter value. Returns true if the state changed (save it).
  // A new value counts only when the next frame agrees with it: the 8-bit
  // checksum lets some corrupted frames through, and one of those would
  // otherwise add up to 13 m of rain.
  bool on_counter(uint32_t station, uint16_t counter, uint32_t now_ms) {
    this->advance_(now_ms);
    const bool gap = !this->heard_ || now_ms - this->last_ms_ > HOUR_MS;
    this->heard_ = true;
    this->last_ms_ = now_ms;
    if (gap)
      this->after_gap_ = true;

    const bool same_station = station == this->state_.station;
    if (same_station && counter == this->state_.counter) {
      this->pending_ = false;
      this->after_gap_ = false;
      return false;
    }
    if (!this->pending_ || station != this->pending_station_ || counter < this->pending_counter_ ||
        counter - this->pending_counter_ > MAX_STEP) {
      this->pending_ = true;
      this->pending_station_ = station;
      this->pending_counter_ = counter;
      return false;
    }

    this->pending_ = false;
    if (same_station) {
      // Lower than before: the counter restarted from 0 (battery change).
      const uint32_t delta = counter >= this->state_.counter ? counter - this->state_.counter : counter;
      this->state_.undated_ticks += delta;
      // Rain from while the receiver was off has no known time: month only.
      if (!this->after_gap_)
        this->minutes_[this->minute_ % 60] += delta;
    }
    // Another station (or a new id after a battery change): only a new start
    // value, the difference between two counters is not rain.
    this->state_.station = station;
    this->state_.counter = counter;
    this->after_gap_ = false;
    return true;
  }

  // Call at least once a minute. month = month_index(), or 0 while the clock
  // is not set. Returns true if the state changed (save it).
  bool tick(uint32_t now_ms, uint32_t month) {
    this->advance_(now_ms);
    if (month == 0)
      return false;
    bool changed = false;
    // Forward only: the time zone may still change shortly after boot.
    if (month > this->state_.month) {
      this->state_.month = month;
      this->state_.month_ticks = 0;
      changed = true;
    }
    if (this->state_.undated_ticks != 0) {
      this->state_.month_ticks += this->state_.undated_ticks;
      this->state_.undated_ticks = 0;
      changed = true;
    }
    return changed;
  }

  // False when nothing was received for an hour: then the amount is unknown.
  bool hour_valid(uint32_t now_ms) const { return this->heard_ && now_ms - this->last_ms_ <= HOUR_MS; }
  uint32_t hour_ticks() const {
    uint32_t sum = 0;
    for (uint32_t t : this->minutes_)
      sum += t;
    return sum;
  }
  bool month_valid() const { return this->state_.station != NO_STATION && this->state_.month != 0; }
  uint32_t month_ticks() const { return this->state_.month_ticks; }

 protected:
  static const uint32_t MINUTE_MS = 60000;
  static const uint32_t HOUR_MS = 60 * MINUTE_MS;
  static const uint32_t MAX_STEP = 50;  // 10 mm between two frames

  // Move the ring of minutes on to now, clearing the minutes passed.
  void advance_(uint32_t now_ms) {
    if (!this->started_) {
      this->started_ = true;
      this->minute_start_ms_ = now_ms;
      return;
    }
    const uint32_t steps = (now_ms - this->minute_start_ms_) / MINUTE_MS;
    for (uint32_t i = 0; i < steps && i < 60; i++)
      this->minutes_[(this->minute_ + 1 + i) % 60] = 0;
    this->minute_ = (this->minute_ + steps) % 60;
    this->minute_start_ms_ += steps * MINUTE_MS;  // works across millis() overflow
  }

  State state_{NO_STATION, 0, 0, 0, 0};
  uint32_t minutes_[60]{};
  uint32_t minute_{0};
  uint32_t minute_start_ms_{0};
  bool started_{false};
  bool heard_{false};
  bool after_gap_{false};
  uint32_t last_ms_{0};
  bool pending_{false};
  uint32_t pending_station_{0};
  uint32_t pending_counter_{0};
};

}  // namespace emax_weather
}  // namespace esphome

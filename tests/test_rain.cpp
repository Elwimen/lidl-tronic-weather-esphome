// Host test for rain_stats.h.
//   g++ -std=c++17 -Wall -Wextra -Icomponents/emax_weather -o tests/test_rain tests/test_rain.cpp
//   tests/test_rain
#include <cstdio>
#include <initializer_list>

#include "rain_stats.h"

using namespace esphome::emax_weather;

static int fails = 0;
#define CHECK_EQ(got, want)                                                             \
  do {                                                                                  \
    const unsigned long g_ = (got), w_ = (want);                                        \
    if (g_ != w_) {                                                                     \
      fails++;                                                                          \
      std::printf("FAIL line %d: %s = %lu, want %lu\n", __LINE__, #got, g_, w_);        \
    }                                                                                   \
  } while (0)

static const uint32_t MIN = 60000;
static const uint32_t DEC = RainStats::month_index(2026, 12), JAN = RainStats::month_index(2027, 1);

// Two frames 30 s apart with the same value, then a tick.
static void feed(RainStats &s, uint32_t id, uint16_t counter, uint32_t &now, uint32_t month) {
  s.on_counter(id, counter, now);
  now += 30000;
  s.on_counter(id, counter, now);
  now += 30000;
  s.tick(now, month);
}

int main() {
  CHECK_EQ(JAN, DEC + 1);

  {  // first value is only the start; then rain counts, and leaves the hour
    RainStats s;
    uint32_t now = 1000;
    CHECK_EQ(s.hour_valid(now), false);
    CHECK_EQ(s.month_valid(), false);
    feed(s, 234, 500, now, DEC);
    CHECK_EQ(s.hour_ticks(), 0);
    CHECK_EQ(s.month_valid(), true);
    CHECK_EQ(s.month_ticks(), 0);
    feed(s, 234, 503, now, DEC);
    CHECK_EQ(s.hour_ticks(), 3);
    CHECK_EQ(s.month_ticks(), 3);
    for (int i = 0; i < 30; i++)
      feed(s, 234, 503, now, DEC);
    feed(s, 234, 505, now, DEC);
    CHECK_EQ(s.hour_ticks(), 5);
    for (int i = 0; i < 31; i++)
      feed(s, 234, 505, now, DEC);
    CHECK_EQ(s.hour_ticks(), 2);
    for (int i = 0; i < 31; i++)
      feed(s, 234, 505, now, DEC);
    CHECK_EQ(s.hour_ticks(), 0);
    CHECK_EQ(s.month_ticks(), 5);
    CHECK_EQ(s.hour_valid(now), true);
    CHECK_EQ(s.hour_valid(now + 61 * MIN), false);
    // new month; a clock that steps back does not reset it again
    s.tick(now, JAN);
    CHECK_EQ(s.month_ticks(), 0);
    feed(s, 234, 506, now, JAN);
    s.tick(now, DEC);
    s.tick(now, JAN);
    CHECK_EQ(s.month_ticks(), 1);
  }

  {  // steady rain: every frame has a new value
    RainStats s;
    uint32_t now = 0;
    feed(s, 1, 100, now, DEC);
    for (uint16_t c = 101; c <= 120; c++, now += 30000)
      s.on_counter(1, c, now);
    s.tick(now, DEC);
    CHECK_EQ(s.month_ticks(), 20);
    CHECK_EQ(s.hour_ticks(), 20);
  }

  {  // single corrupted values (high, low, small step) count nothing
    RainStats s;
    uint32_t now = 0;
    feed(s, 1, 100, now, DEC);
    for (uint16_t bad : {60000, 3, 101}) {
      s.on_counter(1, bad, now += 30000);
      feed(s, 1, 100, now, DEC);
    }
    CHECK_EQ(s.month_ticks(), 0);
    CHECK_EQ(s.state().counter, 100);
  }

  {  // battery change: same id restarts from 0; a new id is a new start value
    RainStats s;
    uint32_t now = 0;
    feed(s, 1, 100, now, DEC);
    feed(s, 1, 110, now, DEC);
    feed(s, 1, 2, now, DEC);
    CHECK_EQ(s.month_ticks(), 12);
    feed(s, 2, 900, now, DEC);
    CHECK_EQ(s.month_ticks(), 12);
    feed(s, 2, 901, now, DEC);
    CHECK_EQ(s.month_ticks(), 13);
  }

  {  // reboot: rain in between goes to the month only, also before clock sync
    RainStats a;
    uint32_t now = 0;
    feed(a, 1, 100, now, DEC);
    feed(a, 1, 104, now, DEC);
    RainStats b;
    b.restore(a.state());
    now = 5000;
    feed(b, 1, 110, now, 0);
    CHECK_EQ(b.hour_ticks(), 0);
    CHECK_EQ(b.month_ticks(), 4);
    b.tick(now, DEC);
    CHECK_EQ(b.month_ticks(), 10);
    feed(b, 1, 111, now, DEC);
    CHECK_EQ(b.hour_ticks(), 1);
    CHECK_EQ(b.month_ticks(), 11);
    // rebooted across the month change: December's total is dropped
    RainStats c;
    c.restore(a.state());
    now = 5000;
    feed(c, 1, 107, now, 0);
    c.tick(now, JAN);
    CHECK_EQ(c.month_ticks(), 3);
  }

  {  // millis() overflow
    RainStats s;
    uint32_t now = 0xFFFFFFFFu - 2 * MIN;
    feed(s, 1, 100, now, DEC);
    feed(s, 1, 105, now, DEC);
    for (int i = 0; i < 5; i++)
      feed(s, 1, 105, now, DEC);
    CHECK_EQ(s.hour_ticks(), 5);
    for (int i = 0; i < 60; i++)
      feed(s, 1, 105, now, DEC);
    CHECK_EQ(s.hour_ticks(), 0);
  }

  std::printf("rain stats: %d failures\n", fails);
  return fails != 0;
}

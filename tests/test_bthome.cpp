// Host test for nrf52-bthome/src/bthome.h.
//   g++ -std=c++17 -Wall -Wextra -I../components/emax_weather -I../nrf52-bthome/src test_bthome.cpp -o test_bthome
//   ./test_bthome vectors_synth.txt
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "bthome.h"

using namespace esphome::emax_weather;

static int fails = 0;
#define CHECK(cond, ...)                 \
  do {                                   \
    if (!(cond)) {                       \
      fails++;                           \
      std::printf("FAIL: " __VA_ARGS__); \
      std::printf("\n");                 \
    }                                    \
  } while (0)

static std::string hex(const uint8_t *b, size_t n) {
  std::string s;
  char t[3];
  for (size_t i = 0; i < n; i++) {
    std::snprintf(t, sizeof(t), "%02X", b[i]);
    s += t;
  }
  return s;
}

// Object id -> payload size, for the objects bthome.h writes.
static int obj_size(uint8_t id) {
  switch (id) {
    case 0x00: case 0x15: case 0x2E: case 0x46: return 1;
    case 0x02: case 0x44: case 0x5E: case 0x5F: return 2;
    case 0x05: return 3;
    default: return -1;
  }
}

// Checks the framing rules: UUID, device info, known objects in ascending
// order, total fits a legacy advertisement with flags.
static void check_structure(const uint8_t *s, size_t n, const char *what) {
  CHECK(n <= bthome::MAX_SERVICE_DATA, "%s: %zu bytes > %zu", what, n, bthome::MAX_SERVICE_DATA);
  CHECK(3 /*flags*/ + 2 /*AD header*/ + n <= 31, "%s: advertisement > 31 bytes", what);
  CHECK(s[0] == 0xD2 && s[1] == 0xFC && s[2] == 0x40, "%s: bad header %s", what, hex(s, 3).c_str());
  int prev = -1;
  size_t i = 3;
  while (i < n) {
    const int sz = obj_size(s[i]);
    CHECK(sz > 0, "%s: unknown object 0x%02X", what, s[i]);
    if (sz <= 0)
      return;
    CHECK(s[i] >= prev, "%s: object 0x%02X after 0x%02X", what, s[i], prev);
    prev = s[i];
    i += 1 + sz;
  }
  CHECK(i == n, "%s: objects overrun (%zu vs %zu)", what, i, n);
}

static void expect(const EmaxReading &r, uint8_t pid, const char *want, const char *what) {
  uint8_t s[bthome::MAX_SERVICE_DATA];
  const size_t n = bthome::build_service_data(r, pid, s);
  check_structure(s, n, what);
  CHECK(hex(s, n) == want, "%s:\n  got  %s\n  want %s", what, hex(s, n).c_str(), want);
}

int main(int argc, char **argv) {
  // GUST layout (HG11911): 8.28 C, 64 %, wind 7.2 km/h = 2.00 m/s, gust 3.6 km/h = 1.00 m/s,
  // 270 deg, rain 12.4 mm, battery ok.
  EmaxReading g;
  g.layout = EmaxLayout::GUST;
  g.temperature_c = 8.278f;
  g.humidity = 64;
  g.wind_avg_km_h = 7.2f;
  g.wind_max_km_h = 3.6f;
  g.wind_dir_deg = 270;
  g.rain_mm = 12.4f;
  expect(g, 7,
         "D2FC40"
         "0007"      // packet id 7
         "023C03"    // 828 -> 8.28 C
         "1500"      // battery normal
         "2E40"      // 64 %
         "44C800"    // 200 -> 2.00 m/s
         "446400"    // 100 -> 1.00 m/s
         "5E7869"    // 27000 -> 270.00 deg
         "5F7C00",   // 124 -> 12.4 mm
         "gust layout");

  // Negative temperature, battery low.
  g.temperature_c = -12.34f;  // -1234 = 0xFB2E
  g.battery_low = true;
  expect(g, 255, "D2FC40" "00FF" "022EFB" "1501" "2E40" "44C800" "446400" "5E7869" "5F7C00", "negative temperature");

  // UV_LUX layout: no packet id, illuminance and UV.
  EmaxReading u;
  u.layout = EmaxLayout::UV_LUX;
  u.temperature_c = 20.0f;
  u.humidity = 50;
  u.wind_avg_km_h = 0;
  u.wind_dir_deg = 0;
  u.rain_mm = 0;
  u.uv_index = 5;
  u.light_lux = 12340;
  expect(u, 1, "D2FC40" "02D007" "0550D412" "1500" "2E32" "440000" "4632" "5E0000" "5F0000", "uv/lux layout");

  // Temp/hum-only sensor.
  EmaxReading t;
  t.layout = EmaxLayout::TEMP_HUM;
  t.temperature_c = 21.0f;
  t.humidity = 40;
  expect(t, 3, "D2FC40" "0003" "023408" "1500" "2E28", "temp/hum sensor");

  // Clamping: rain above the uint16 range.
  g.battery_low = false;
  g.temperature_c = 0;
  g.rain_mm = 13107.0f;
  uint8_t s[bthome::MAX_SERVICE_DATA];
  size_t n = bthome::build_service_data(g, 0, s);
  CHECK(s[n - 2] == 0xFF && s[n - 1] == 0xFF, "rain clamp: %s", hex(s + n - 2, 2).c_str());

  // Every decodable frame in the vector file gives a well-formed packet.
  int vectors = 0;
  if (argc > 1) {
    std::ifstream in(argv[1]);
    std::string line;
    while (std::getline(in, line)) {
      std::istringstream ls(line);
      std::string h;
      ls >> h;
      if (h.size() != 64)
        continue;
      uint8_t b[32];
      for (int i = 0; i < 32; i++)
        b[i] = static_cast<uint8_t>(std::stoul(h.substr(2 * i, 2), nullptr, 16));
      EmaxReading r;
      if (emax_decode(b, sizeof(b), r) != EmaxStatus::OK)
        continue;
      n = bthome::build_service_data(r, static_cast<uint8_t>(vectors), s);
      check_structure(s, n, h.c_str());
      vectors++;
    }
  }

  std::printf("%s (%d vectors)\n", fails ? "FAILED" : "OK", vectors);
  return fails ? 1 : 0;
}

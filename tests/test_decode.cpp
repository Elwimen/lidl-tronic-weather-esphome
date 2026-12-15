// Host test for emax_decode.h.
//   g++ -std=c++17 -Wall -Wextra -I../components/emax_weather test_decode.cpp -o test_decode
//   ./test_decode vectors_real.txt
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "emax_decode.h"

using namespace esphome::emax_weather;

static int fails = 0;
#define CHECK(cond, ...)                \
  do {                                  \
    if (!(cond)) {                      \
      fails++;                          \
      std::printf("FAIL: " __VA_ARGS__); \
      std::printf("\n");                \
    }                                   \
  } while (0)

static std::vector<uint8_t> unhex(const std::string &h) {
  std::vector<uint8_t> v;
  for (size_t i = 0; i + 1 < h.size(); i += 2)
    v.push_back(static_cast<uint8_t>(std::stoul(h.substr(i, 2), nullptr, 16)));
  return v;
}

int main(int argc, char **argv) {
  // Edge cases.
  {
    uint8_t b[32] = {0};
    EmaxReading r;
    CHECK(emax_decode(b, 31, r) == EmaxStatus::TOO_SHORT, "short frame not rejected");
    b[0] = 1;  // checksum now wrong (b[31] == 0)
    CHECK(emax_decode(b, 32, r) == EmaxStatus::BAD_CHECKSUM, "bad checksum not rejected");
    b[0] = 0;
    b[1] = 0xA1;  // kind A = temp/hum-only sensor
    b[31] = emax_checksum(b);
    CHECK(emax_decode(b, 32, r) == EmaxStatus::OK && r.layout == EmaxLayout::TEMP_HUM, "kind A not TEMP_HUM");
    // Temp/hum layout: temp nibbles from b4 low, b5 high, b6 low; humidity b7.
    // 0x3E8 = 1000 -> (1000 - 900) * 0.1 = 10.0 F; id 0x123 ch 2.
    uint8_t t[32] = {0};
    t[1] = 0xA2;
    t[2] = 0x12;
    t[3] = 0x30;
    t[4] = 0x03;
    t[5] = 0xE5;  // low nibble must be ignored
    t[6] = 0x78;  // high nibble must be ignored
    t[7] = 55;
    t[31] = emax_checksum(t);
    CHECK(emax_decode(t, 32, r) == EmaxStatus::OK, "temp/hum frame rejected");
    CHECK(r.id == 0x123 && r.channel == 2 && r.kind == 0xA, "temp/hum header wrong");
    CHECK(r.temperature_f > 9.99f && r.temperature_f < 10.01f, "temp/hum temp %.2f F, want 10.0", r.temperature_f);
    CHECK(r.humidity == 55, "temp/hum humidity %u", r.humidity);
    // Byte 0x00 in a "+1" field decodes as 255 (emax.c behaviour), 0x01 as 0.
    uint8_t c[32];
    for (auto &x : c) x = 0x01;
    c[1] = 0x04;
    c[29] = 0x16;
    c[31] = emax_checksum(c);
    CHECK(emax_decode(c, 32, r) == EmaxStatus::OK, "all-0x01 frame rejected");
    CHECK(r.wind_avg_km_h == 0 && r.rain_mm == 0 && r.wind_dir_deg == 0, "0x01 not decoded as 0");
    CHECK(r.layout == EmaxLayout::GUST, "layout 0x16 not GUST");
  }
  // Compass names.
  {
    const struct { float d; const char *n; } t[] = {{0, "N"},     {11.2f, "N"}, {11.3f, "NNE"}, {90, "E"},
                                                     {180, "S"},  {270, "W"},   {348.7f, "NNW"}, {348.8f, "N"},
                                                     {359.9f, "N"}, {360, "N"}, {-10, "N"},     {-12, "NNW"}};
    for (auto &c : t)
      CHECK(std::string(emax_cardinal(c.d)) == c.n, "cardinal(%.1f) = %s, want %s", c.d, emax_cardinal(c.d), c.n);
  }

  if (argc < 2) {
    std::printf("%s edge cases, no vector file given\n", fails ? "FAILED" : "passed");
    return fails ? 1 : 0;
  }
  std::ifstream in(argv[1]);
  std::string ln;
  int n = 0;
  while (std::getline(in, ln)) {
    if (ln.empty() || ln[0] == '#') continue;
    std::istringstream ss(ln);
    std::string hex;
    int id, ch, bat_ok, hum, dir;
    double tc, wind, rain, gust;
    ss >> hex >> id >> ch >> bat_ok >> tc >> hum >> wind >> dir >> rain >> gust;
    auto f = unhex(hex);
    EmaxReading r;
    n++;
    EmaxStatus st = emax_decode(f.data(), f.size(), r);
    CHECK(st == EmaxStatus::OK, "line %d: status %d", n, (int) st);
    if (st != EmaxStatus::OK) continue;
    CHECK(r.id == id, "line %d: id %u != %d", n, r.id, id);
    CHECK(r.channel == ch, "line %d: ch %u != %d", n, r.channel, ch);
    CHECK(r.battery_low == !bat_ok, "line %d: battery", n);
    CHECK(std::fabs(r.temperature_c - tc) < 0.01, "line %d: temp %.3f != %.3f", n, r.temperature_c, tc);
    CHECK(r.humidity == hum, "line %d: hum %u != %d", n, r.humidity, hum);
    CHECK(std::fabs(r.wind_avg_km_h - wind) < 0.01, "line %d: wind %.3f != %.3f", n, r.wind_avg_km_h, wind);
    CHECK(r.wind_dir_deg == dir, "line %d: dir %u != %d", n, r.wind_dir_deg, dir);
    CHECK(std::fabs(r.rain_mm - rain) < 0.01, "line %d: rain %.3f != %.3f", n, r.rain_mm, rain);
    if (gust >= 0)
      CHECK(std::fabs(r.wind_max_km_h - gust) < 0.01, "line %d: gust %.3f != %.3f", n, r.wind_max_km_h, gust);
  }
  std::printf("%s: %d vectors, %d failures\n", fails ? "FAILED" : "passed", n, fails);
  return fails ? 1 : 0;
}

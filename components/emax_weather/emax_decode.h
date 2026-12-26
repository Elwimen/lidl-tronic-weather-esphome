#pragma once
// Pure decoder for the Emax weather-station frame (no ESPHome dependencies,
// so it can be unit-tested on a PC). Mirrors rtl_433 src/devices/emax.c
// (release 25.12). `b` is the 32 bytes that follow the sync word CA CA 54.

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace esphome {
namespace emax_weather {

static const size_t EMAX_FRAME_LEN = 32;

enum class EmaxStatus : uint8_t {
  OK = 0,
  TOO_SHORT,
  BAD_CHECKSUM,
};

enum class EmaxLayout : uint8_t {
  UNKNOWN = 0,
  UV_LUX,  // b[29] == 0x17 : Emax-W6 / IMETEO-X6 (UV + lux, no gust)
  GUST,    // b[29] == 0x16 : Emax-EM3551H (gust, no UV/lux) - HG11911
  TEMP_HUM,  // kind != 0 : temperature/humidity-only sensor (rtl_433 "Altronics-X7064")
};

struct EmaxReading {
  uint8_t kind{0};
  uint8_t channel{0};
  uint16_t id{0};
  bool battery_low{false};
  bool pairing{false};
  float temperature_f{0};
  float temperature_c{0};
  uint8_t humidity{0};
  float wind_avg_km_h{0};
  uint16_t wind_dir_deg{0};
  uint16_t rain_raw{0};  // running counter, 0.2 mm per tick
  float rain_mm{0};
  EmaxLayout layout{EmaxLayout::UNKNOWN};
  float wind_max_km_h{0};  // valid for GUST layout
  uint8_t uv_index{0};     // valid for UV_LUX layout
  uint32_t light_lux{0};   // valid for UV_LUX layout
};

inline uint8_t emax_checksum(const uint8_t *b) {
  uint8_t sum = 0;
  for (size_t i = 0; i < EMAX_FRAME_LEN - 1; i++)
    sum += b[i];
  return sum;
}

inline EmaxStatus emax_decode(const uint8_t *b, size_t len, EmaxReading &r) {
  if (len < EMAX_FRAME_LEN)
    return EmaxStatus::TOO_SHORT;
  if (emax_checksum(b) != b[31])
    return EmaxStatus::BAD_CHECKSUM;

  r.channel = b[1] & 0x0F;
  r.kind = (b[1] & 0xF0) >> 4;
  r.id = (b[2] << 4) | (b[3] >> 4);
  r.battery_low = (b[3] & 0x08) != 0;
  r.pairing = (b[3] & 0x04) != 0;
  if (r.kind != 0) {
    // Temp/hum-only sensor: other byte layout (emax.c, "weird format").
    r.layout = EmaxLayout::TEMP_HUM;
    const int th_raw = ((b[4] & 0x0F) << 8) | (b[5] & 0xF0) | (b[6] & 0x0F);
    r.temperature_f = (th_raw - 900) * 0.1f;
    r.temperature_c = (r.temperature_f - 32.0f) / 1.8f;
    r.humidity = b[7];
    return EmaxStatus::OK;
  }

  const int temp_raw = ((b[4] & 0x0F) << 8) | b[5];
  r.temperature_f = (temp_raw - 900) * 0.1f;
  r.temperature_c = (r.temperature_f - 32.0f) / 1.8f;
  r.humidity = b[6];
  // Bytes of these fields are sent +1 (0x01 means 0).
  const int wind_raw = (((b[7] - 1) & 0xFF) << 8) | ((b[8] - 1) & 0xFF);
  r.wind_avg_km_h = wind_raw * 0.2f;
  r.wind_dir_deg = (((b[9] - 1) & 0x0F) << 8) | ((b[10] - 1) & 0xFF);
  r.rain_raw = (((b[11] - 1) & 0xFF) << 8) | ((b[12] - 1) & 0xFF);
  r.rain_mm = r.rain_raw * 0.2f;

  if (b[29] == 0x17) {
    r.layout = EmaxLayout::UV_LUX;
    r.uv_index = (b[13] - 1) & 0x1F;
    const int lux_14 = (b[14] - 1) & 0xFF;
    const int lux_15 = (b[15] - 1) & 0xFF;
    r.light_lux = ((lux_14 & 0x7F) << 8) | lux_15;
    if (lux_14 & 0x80)
      r.light_lux *= 10;
  } else if (b[29] == 0x16) {
    r.layout = EmaxLayout::GUST;
    r.wind_max_km_h = b[16] / 1.5f;  // as emax.c: no +1 offset on this byte
  } else {
    r.layout = EmaxLayout::UNKNOWN;
  }
  return EmaxStatus::OK;
}

// 16-point compass name for a direction in degrees (0 = N, clockwise).
// True if the frame carries wind/rain (weather station), false for temp/hum.
inline bool emax_is_weather_station(const EmaxReading &r) { return r.layout != EmaxLayout::TEMP_HUM; }

inline const char *emax_cardinal(float deg) {
  static const char *const NAMES[16] = {"N",  "NNE", "NE", "ENE", "E",  "ESE", "SE", "SSE",
                                        "S",  "SSW", "SW", "WSW", "W",  "WNW", "NW", "NNW"};
  float d = std::fmod(deg, 360.0f);
  if (d < 0)
    d += 360.0f;
  return NAMES[static_cast<int>((d + 11.25f) / 22.5f) % 16];
}

}  // namespace emax_weather
}  // namespace esphome

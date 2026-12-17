#pragma once
// BTHome v2 service data for one Emax reading (https://bthome.io/format/).
// Pure code, no Arduino dependencies, so it can be unit-tested on a PC
// (tests/test_bthome.cpp).
//
// The result is the payload of the "Service Data - 16-bit UUID" AD element
// (type 0x16): UUID 0xFCD2 little-endian, the device-info byte, then the
// objects in ascending object-id order. A legacy advertisement is 31 bytes:
// flags (3) + service data header (2) + UUID and info (3) leave 23 bytes for
// objects. The device name goes in the scan response.
//
// Objects per station layout (bytes):
//   GUST     (HG11911): packet id 2, temperature 3, battery low 2, humidity 2,
//                       wind speed 3, gust speed 3, direction 3, rain 3 = 21
//   UV_LUX   (W6):      temperature 3, illuminance 4, battery low 2, humidity 2,
//                       wind speed 3, UV 2, direction 3, rain 3 = 22
//                       (no room for the packet id)
//   UNKNOWN:            packet id, temperature, battery low, humidity, wind,
//                       direction, rain = 18
//   TEMP_HUM:           packet id, temperature, battery low, humidity = 9

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "emax_decode.h"

namespace bthome {

static const size_t MAX_OBJECTS = 23;
static const size_t MAX_SERVICE_DATA = 3 + MAX_OBJECTS;  // UUID, info, objects

static const uint8_t OBJ_PACKET_ID = 0x00;
static const uint8_t OBJ_TEMPERATURE = 0x02;    // sint16, 0.01 C
static const uint8_t OBJ_ILLUMINANCE = 0x05;    // uint24, 0.01 lx
static const uint8_t OBJ_BATTERY_LOW = 0x15;    // uint8, 1 = low
static const uint8_t OBJ_HUMIDITY_U8 = 0x2E;    // uint8, 1 %
static const uint8_t OBJ_SPEED = 0x44;          // uint16, 0.01 m/s
static const uint8_t OBJ_UV_INDEX = 0x46;       // uint8, 0.1
static const uint8_t OBJ_DIRECTION = 0x5E;      // uint16, 0.01 deg
static const uint8_t OBJ_PRECIPITATION = 0x5F;  // uint16, 0.1 mm

// Device info: bit 5-7 version 2, bit 0 no encryption, bit 2 regular interval.
static const uint8_t DEVICE_INFO = 0x40;

class Writer {
 public:
  explicit Writer(uint8_t *out) : out_(out) {}
  void u8(uint8_t v) { out_[n_++] = v; }
  void u16(uint16_t v) {
    u8(v & 0xFF);
    u8(v >> 8);
  }
  void u24(uint32_t v) {
    u16(v & 0xFFFF);
    u8((v >> 16) & 0xFF);
  }
  size_t size() const { return n_; }

 private:
  uint8_t *out_;
  size_t n_{0};
};

inline long clamp_round(float v, long lo, long hi) {
  if (!(v == v))  // NaN
    return 0;
  long r = std::lround(v);
  return r < lo ? lo : (r > hi ? hi : r);
}

// Writes the service data for `r` into `out` (at least MAX_SERVICE_DATA bytes)
// and returns its length.
inline size_t build_service_data(const esphome::emax_weather::EmaxReading &r, uint8_t packet_id,
                                 uint8_t *out) {
  using esphome::emax_weather::EmaxLayout;
  Writer w(out);
  w.u8(0xD2);  // UUID 0xFCD2, little-endian
  w.u8(0xFC);
  w.u8(DEVICE_INFO);

  const bool uv = r.layout == EmaxLayout::UV_LUX;
  const bool station = r.layout != EmaxLayout::TEMP_HUM;

  if (!uv) {
    w.u8(OBJ_PACKET_ID);
    w.u8(packet_id);
  }
  w.u8(OBJ_TEMPERATURE);
  w.u16(static_cast<uint16_t>(static_cast<int16_t>(clamp_round(r.temperature_c * 100.0f, -32768, 32767))));
  if (uv) {
    w.u8(OBJ_ILLUMINANCE);
    w.u24(static_cast<uint32_t>(clamp_round(r.light_lux * 100.0f, 0, 0xFFFFFF)));
  }
  w.u8(OBJ_BATTERY_LOW);
  w.u8(r.battery_low ? 1 : 0);
  w.u8(OBJ_HUMIDITY_U8);
  w.u8(r.humidity);
  if (station) {
    w.u8(OBJ_SPEED);
    w.u16(static_cast<uint16_t>(clamp_round(r.wind_avg_km_h / 3.6f * 100.0f, 0, 65535)));
    if (r.layout == EmaxLayout::GUST) {
      w.u8(OBJ_SPEED);
      w.u16(static_cast<uint16_t>(clamp_round(r.wind_max_km_h / 3.6f * 100.0f, 0, 65535)));
    }
    if (uv) {
      w.u8(OBJ_UV_INDEX);
      w.u8(static_cast<uint8_t>(clamp_round(r.uv_index * 10.0f, 0, 255)));
    }
    w.u8(OBJ_DIRECTION);
    w.u16(static_cast<uint16_t>(clamp_round(r.wind_dir_deg * 100.0f, 0, 65535)));
    w.u8(OBJ_PRECIPITATION);
    w.u16(static_cast<uint16_t>(clamp_round(r.rain_mm * 10.0f, 0, 65535)));
  }
  return w.size();
}

}  // namespace bthome

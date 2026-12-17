// Emax / Lidl TRONIC 433 MHz weather station -> BTHome v2 BLE advertisements.
// Seeed XIAO nRF52840 + SX1262 (Wio-SX1262 for XIAO). Receive only on 433 MHz.
//
// The SX1262 receives the 2-FSK frame (same settings as packages/radio_sx126x.yaml),
// emax_decode.h decodes it, and the latest reading of one station is broadcast
// as BTHome v2 non-connectable advertisements. Home Assistant's BTHome
// integration discovers it through any Bluetooth adapter or ESPHome Bluetooth proxy.
//
// USB serial (115200): log of every frame, and commands:
//   id <number>   report this station id (decimal, kept in flash)
//   id auto       forget the id; lock on to the next station heard twice >= 10 s apart
//   status        show the station id, the last reading and the stations heard
//   help

#include <Adafruit_LittleFS.h>
#include <Arduino.h>
#include <InternalFileSystem.h>
#include <RadioLib.h>
#include <SPI.h>
#include <bluefruit.h>

#include "bthome.h"
#include "config.h"
#include "emax_decode.h"

using namespace esphome::emax_weather;
using namespace Adafruit_LittleFS_Namespace;

static SX1262 radio = new Module(PIN_LORA_CS, PIN_LORA_DIO1, PIN_LORA_RESET, PIN_LORA_BUSY, SPI);
static volatile bool packet_flag = false;

static const char *const ID_FILE = "/station_id";
static uint16_t station_id = STATION_ID;  // 0 = not set

// Station currently reported.
static EmaxReading last_reading;
static bool have_reading = false;
static uint32_t last_reading_ms = 0;
static float last_rssi = 0;
static uint8_t last_frame[EMAX_FRAME_LEN];
static uint32_t last_frame_ms = 0;
static uint8_t packet_id = 0;
static bool advertising = false;

static uint32_t n_frames = 0, n_bad_checksum = 0;

// Stations heard, for picking the id and for auto lock-on.
struct Heard {
  uint16_t id;
  bool weather;
  float temp_c;
  uint8_t hum;
  float rssi;
  uint32_t first_ms;
  uint32_t last_ms;
};
static const size_t MAX_HEARD = 8;
static const uint32_t HEARD_TTL_MS = 30UL * 60UL * 1000UL;
static const uint32_t CONFIRM_GAP_MS = 10000;
static Heard heard[MAX_HEARD];
static size_t n_heard = 0;

static void on_packet() { packet_flag = true; }

// ---- flash -----------------------------------------------------------------

static void load_station_id() {
  File f(InternalFS);
  if (f.open(ID_FILE, FILE_O_READ)) {
    uint16_t v = 0;
    if (f.read(&v, sizeof(v)) == sizeof(v) && v <= 0xFFF)
      station_id = v;
    f.close();
  }
}

static void save_station_id(uint16_t id) {
  InternalFS.remove(ID_FILE);
  if (id == 0)
    return;
  File f(InternalFS);
  if (f.open(ID_FILE, FILE_O_WRITE)) {
    f.write(reinterpret_cast<const uint8_t *>(&id), sizeof(id));
    f.close();
  }
}

// ---- BLE -------------------------------------------------------------------

static void stop_advertising() {
  if (advertising) {
    Bluefruit.Advertising.stop();
    advertising = false;
    Serial.println("BLE: advertising stopped (no fresh reading)");
  }
}

static void advertise(const EmaxReading &r) {
  uint8_t svc[bthome::MAX_SERVICE_DATA];
  const size_t n = bthome::build_service_data(r, packet_id++, svc);

  char name[20];
  snprintf(name, sizeof(name), "Emax %u", r.id);
  Bluefruit.setName(name);

  Bluefruit.Advertising.stop();
  Bluefruit.Advertising.clearData();
  Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
  if (!Bluefruit.Advertising.addData(BLE_GAP_AD_TYPE_SERVICE_DATA, svc, n))
    Serial.println("BLE: service data does not fit the advertisement");
  Bluefruit.ScanResponse.clearData();
  Bluefruit.ScanResponse.addName();
  Bluefruit.Advertising.setType(BLE_GAP_ADV_TYPE_NONCONNECTABLE_SCANNABLE_UNDIRECTED);
  Bluefruit.Advertising.setIntervalMS(ADV_INTERVAL_MS, ADV_INTERVAL_MS);
  Bluefruit.Advertising.restartOnDisconnect(false);
  advertising = Bluefruit.Advertising.start(0);

  Serial.print("BLE: BTHome ");
  for (size_t i = 0; i < n; i++)
    Serial.printf("%02X", svc[i]);
  Serial.println();
}

// ---- stations heard ----------------------------------------------------------

static Heard *note_heard(const EmaxReading &r, float rssi, uint32_t now) {
  const bool weather = emax_is_weather_station(r);
  size_t slot = MAX_HEARD;
  for (size_t i = 0; i < n_heard; i++) {
    if (now - heard[i].last_ms > HEARD_TTL_MS) {  // expire
      heard[i] = heard[--n_heard];
      i--;
      continue;
    }
    if (heard[i].id == r.id && heard[i].weather == weather)
      slot = i;
  }
  if (slot == MAX_HEARD) {
    if (n_heard < MAX_HEARD) {
      slot = n_heard++;
    } else {  // replace the oldest
      slot = 0;
      for (size_t i = 1; i < n_heard; i++)
        if (heard[i].last_ms < heard[slot].last_ms)
          slot = i;
    }
    heard[slot] = Heard{r.id, weather, 0, 0, 0, now, now};
  }
  Heard &h = heard[slot];
  h.temp_c = r.temperature_c;
  h.hum = r.humidity;
  h.rssi = rssi;
  h.last_ms = now;
  return &h;
}

static void print_heard() {
  const uint32_t now = millis();
  Serial.println("Stations heard (last 30 min):");
  if (n_heard == 0)
    Serial.println("  none");
  for (size_t i = 0; i < n_heard; i++) {
    const Heard &h = heard[i];
    Serial.printf("  id %u%s  %.1f C  %u %%  %.0f dBm  %lu s ago\n", h.id, h.weather ? "" : " (T/H)", h.temp_c,
                  h.hum, h.rssi, (unsigned long) ((now - h.last_ms) / 1000));
  }
}

static void print_reading(const EmaxReading &r, float rssi) {
  Serial.printf("id %u ch %u: %.1f C %u %% ", r.id, r.channel, r.temperature_c, r.humidity);
  if (emax_is_weather_station(r)) {
    Serial.printf("wind %.1f km/h %u deg %s rain %.1f mm ", r.wind_avg_km_h, r.wind_dir_deg,
                  emax_cardinal(r.wind_dir_deg), r.rain_mm);
    if (r.layout == EmaxLayout::GUST)
      Serial.printf("gust %.1f km/h ", r.wind_max_km_h);
    if (r.layout == EmaxLayout::UV_LUX)
      Serial.printf("UV %u light %lu lx ", r.uv_index, (unsigned long) r.light_lux);
  } else {
    Serial.print("(temp/hum sensor) ");
  }
  Serial.printf("%s%s rssi %.1f dBm\n", r.battery_low ? "BATTERY LOW " : "", r.pairing ? "pairing " : "", rssi);
}

// ---- radio -----------------------------------------------------------------

static void fail(const char *what, int16_t state) {
  Serial.printf("%s failed, RadioLib code %d. Check the wiring in config.h.\n", what, state);
  pinMode(LED_RED, OUTPUT);
  while (true) {
    digitalWrite(LED_RED, LED_STATE_ON);
    delay(200);
    digitalWrite(LED_RED, !LED_STATE_ON);
    delay(800);
  }
}

static void radio_setup() {
  SPI.begin();
  // Frame (rtl_433 emax.c + RTL-SDR captures of a Lidl TRONIC HG11911):
  // 2-FSK NRZ, 11111 bit/s, deviation ~ +/-35 kHz, preamble FF FF AA AA AA AA AA,
  // sync CA CA 54, then 32 data bytes, no CRC, no whitening.
  int16_t st = radio.beginFSK(EMAX_FREQUENCY_MHZ, 11.111f, 35.0f, 117.3f, 0, 16, LORA_TCXO_VOLTAGE, false);
  if (st != RADIOLIB_ERR_NONE)
    fail("radio.beginFSK", st);
  radio.setRfSwitchPins(PIN_LORA_RXEN, RADIOLIB_NC);  // RXEN high while receiving
  radio.setDio2AsRfSwitch(true);                      // DIO2 drives the TX side
  uint8_t sync[] = {0xCA, 0xCA, 0x54};
  if ((st = radio.setSyncWord(sync, sizeof(sync))) != RADIOLIB_ERR_NONE)
    fail("setSyncWord", st);
  // After the sync word: the preamble detector is min(sync, preamble) = 16 bits,
  // as in the tested ESPHome config.
  if ((st = radio.setPreambleLength(16)) != RADIOLIB_ERR_NONE)
    fail("setPreambleLength", st);
  if ((st = radio.setDataShaping(RADIOLIB_SHAPING_NONE)) != RADIOLIB_ERR_NONE)
    fail("setDataShaping", st);
  if ((st = radio.setCRC(0)) != RADIOLIB_ERR_NONE)
    fail("setCRC", st);
  if ((st = radio.setWhitening(false)) != RADIOLIB_ERR_NONE)
    fail("setWhitening", st);
  if ((st = radio.fixedPacketLengthMode(EMAX_FRAME_LEN)) != RADIOLIB_ERR_NONE)
    fail("fixedPacketLengthMode", st);
  radio.setRxBoostedGainMode(true);
  radio.setPacketReceivedAction(on_packet);
  if ((st = radio.startReceive()) != RADIOLIB_ERR_NONE)
    fail("startReceive", st);
  Serial.printf("Radio: SX1262 FSK %.3f MHz, 11111 bit/s, listening\n", (double) EMAX_FREQUENCY_MHZ);
}

static void handle_frame(const uint8_t *b, float rssi) {
  n_frames++;
  EmaxReading r;
  const EmaxStatus st = emax_decode(b, EMAX_FRAME_LEN, r);
  if (st != EmaxStatus::OK) {
    n_bad_checksum++;
    return;  // noise that matched the sync word: common, not logged
  }
  const uint32_t now = millis();
  Heard *h = note_heard(r, rssi, now);

  if (station_id == 0) {
    if (now - h->first_ms < CONFIRM_GAP_MS) {
      Serial.printf("New station id %u heard; taken if heard again in >= 10 s\n", r.id);
      return;
    }
    station_id = r.id;
    save_station_id(station_id);
    Serial.printf("Locked on to station id %u (saved; change with \"id <number>\")\n", station_id);
  }
  if (r.id != station_id)
    return;

  // One transmission carries the frame several times: use it once.
  if (now - last_frame_ms < REPEAT_WINDOW_MS && memcmp(b, last_frame, EMAX_FRAME_LEN) == 0)
    return;
  memcpy(last_frame, b, EMAX_FRAME_LEN);
  last_frame_ms = now;

  last_reading = r;
  last_rssi = rssi;
  last_reading_ms = now;
  have_reading = true;
  print_reading(r, rssi);
  advertise(r);

  digitalWrite(LED_BLUE, LED_STATE_ON);
  delay(30);
  digitalWrite(LED_BLUE, !LED_STATE_ON);
}

// ---- serial commands ---------------------------------------------------------

static void handle_command(char *line) {
  while (*line == ' ')
    line++;
  if (strncmp(line, "id ", 3) == 0) {
    const char *arg = line + 3;
    if (strcmp(arg, "auto") == 0) {
      station_id = 0;
      save_station_id(0);
      have_reading = false;
      stop_advertising();
      Serial.println("Station id cleared: locking on to the next station heard twice >= 10 s apart");
      return;
    }
    char *end;
    const long v = strtol(arg, &end, 10);
    if (end == arg || *end != '\0' || v < 1 || v > 0xFFF) {
      Serial.println("id must be 1..4095 (decimal), or \"auto\"");
      return;
    }
    station_id = static_cast<uint16_t>(v);
    save_station_id(station_id);
    have_reading = false;
    stop_advertising();
    Serial.printf("Station id set to %u (saved)\n", station_id);
  } else if (strcmp(line, "status") == 0) {
    if (station_id)
      Serial.printf("Station id %u\n", station_id);
    else
      Serial.println("Station id not set (auto lock-on)");
    if (have_reading) {
      Serial.printf("Last reading %lu s ago: ", (unsigned long) ((millis() - last_reading_ms) / 1000));
      print_reading(last_reading, last_rssi);
    }
    Serial.printf("Frames: %lu, bad checksum: %lu; BLE advertising: %s\n", (unsigned long) n_frames,
                  (unsigned long) n_bad_checksum, advertising ? "on" : "off");
    print_heard();
  } else if (*line) {
    Serial.println("Commands: id <number> | id auto | status");
  }
}

static void poll_serial() {
  static char buf[32];
  static size_t len = 0;
  while (Serial.available()) {
    const char c = Serial.read();
    if (c == '\r' || c == '\n') {
      buf[len] = '\0';
      if (len)
        handle_command(buf);
      len = 0;
    } else if (len < sizeof(buf) - 1) {
      buf[len++] = c;
    }
  }
}

// ---- main ------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  const uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 2000)
    delay(10);
  pinMode(LED_BLUE, OUTPUT);
  digitalWrite(LED_BLUE, !LED_STATE_ON);
  Serial.println("\nEmax 433 MHz -> BTHome (XIAO nRF52840 + SX1262)");

  InternalFS.begin();
  load_station_id();
  if (station_id)
    Serial.printf("Station id %u\n", station_id);
  else
    Serial.println("Station id not set: locking on to the first station heard twice >= 10 s apart");

  Bluefruit.begin();  // advertising is non-connectable: broadcast only
  Bluefruit.autoConnLed(false);
  Bluefruit.setTxPower(BLE_TX_POWER);
  ble_gap_addr_t addr = Bluefruit.getAddr();
  Serial.printf("BLE address %02X:%02X:%02X:%02X:%02X:%02X\n", addr.addr[5], addr.addr[4], addr.addr[3],
                addr.addr[2], addr.addr[1], addr.addr[0]);

  radio_setup();
}

void loop() {
  if (packet_flag) {
    packet_flag = false;
    uint8_t b[EMAX_FRAME_LEN];
    const int16_t st = radio.readData(b, EMAX_FRAME_LEN);
    const float rssi = radio.getRSSI();
    radio.startReceive();
    if (st == RADIOLIB_ERR_NONE)
      handle_frame(b, rssi);
  }
  if (advertising && millis() - last_reading_ms > STALE_AFTER_MS)
    stop_advertising();
  poll_serial();
  delay(1);
}

# lidl-tronic-weather-esphome

ESPHome receiver for the **Lidl TRONIC / Auriol HG11911** weather station's outdoor
multisensor and other **Emax-protocol** 433 MHz sensors (rtl_433 decoder 215), on any
ESP32 LoRa board that Meshtastic supports. The board's SX126x or SX127x radio receives
the sensor's 2-FSK frames itself: no RTL-SDR, no rtl_433, no MQTT bridge. **Receive only.**

What you get:

- **Home Assistant** entities through the ESPHome API: temperature, humidity, dew point, wind speed,
  gust, direction (degrees and compass), rain (total, last hour, this month), sensor battery,
  433 MHz RSSI, time since the last frame.
- **Web UI** on the device (ESPHome web server v3, served locally, no internet needed), grouped
  into Weather / Outdoor sensor / Display / Receiver.
- **OLED pages** on boards with a 128x64 SSD1306/SH1106: overview, wind compass, neighbour stations,
  receiver status. The user button or the web UI switches pages; they also rotate every 10 s.
- **Neighbour slots**: other Emax-protocol stations in range (weather stations and the
  temperature/humidity-only sensors) each get their own set of entities, assigned automatically.

## Status

| Part | State |
|---|---|
| Decoder (`emax_decode.h`) | Mirrors rtl_433 `src/devices/emax.c` (25.12). Host test: 1480 vectors, edge cases. |
| SX1262 reception | Tested on a LilyGO T3-S3 (868 MHz version) receiving a Lidl TRONIC HG11911 at -85..-95 dBm, and on a XIAO ESP32-S3 + Wio-SX1262 kit (stock 868/915 MHz antenna) at -100..-104 dBm. |
| Temperature, humidity | Matched the station's base display once. |
| Wind direction, gust, rain | Decoded as rtl_433 does; **not yet checked** against the base display. |
| SX127x boards | Config validates and compiles; **not tested on hardware**. |
| Ready-made images (13) | Built by CI for esp-web-flasher; the T3-S3 and XIAO ESP32-S3 + Wio-SX1262 images use board files tested on hardware (the XIAO with a local build, not the CI image). |
| Other boards (124 files) | Generated from Meshtastic; all pass `esphome config`. Compiled: T3-S3, Heltec V2.1 (SX1276), Heltec V4 (FEM), Heltec HT62 (ESP32-C3). Only the T3-S3 ran. Plus one hand-written file, `esp32s3/seeed-xiao-s3-wio-sx1262.yaml` (the XIAO kit, no display), which ran. |
| Neighbour slots, temp/hum-only sensors | Tested in code only: no second Emax station was in range. |

## Hardware

Any board in [boards/INDEX.md](boards/INDEX.md): ESP32, ESP32-S3, -C3, -C6 boards with an
SX1261/62/68, LLCC68 or SX1276/77/78/79 (RFM95/96). Boards with SX1280, LR1110/1120/1121 or
LR2021 radios, and boards whose radio pins sit on an IO expander, are not supported
(ESPHome has no driver), see [boards/skipped.txt](boards/skipped.txt).

**Band:** most LoRa boards are sold in a 868/915 MHz and a 433 MHz version. The 433 MHz version
is the right one. An 868/915 MHz board does receive 433 MHz, but its antenna and matching
attenuate it: the T3-S3 868 MHz board with its stock antenna got the sensor at -85..-95 dBm,
which works at house distances, with little margin. A 433 MHz antenna helps most.

## XIAO nRF52840 + SX1262: BTHome instead of WiFi

[nrf52-bthome/](nrf52-bthome/README.md) is a separate PlatformIO firmware (not ESPHome) for a
Seeed XIAO nRF52840 with a Wio-SX1262. It uses the same decoder and radio settings and
broadcasts the station as [BTHome v2](https://bthome.io/) BLE advertisements. Home Assistant's
BTHome integration picks those up through any Bluetooth adapter or ESPHome Bluetooth proxy.
Tested on a XIAO nRF52840 Sense + Wio-SX1262 receiving a HG11911. `tools/bthome_scan.py`
reads BTHome devices from a PC's Bluetooth adapter, so no Home Assistant is needed.

## Flash from the browser

[**esp-web-flasher**](https://elwimen.github.io/esp-web-flasher/) has ready-made images for
13 popular boards (list: [firmware/images.json](firmware/images.json)): connect the board,
pick "Lidl TRONIC weather receiver (ESPHome)" for your board, flash. Desktop Chrome, Edge or Opera.

Then:

1. Join the WiFi access point **weather-station-xxxxxx** (no password); a page opens to pick
   your WiFi (or send WiFi over USB with Improv serial).
2. Open **http://weather-station-xxxxxx.local/** (or the IP from your router). Under *Outdoor
   sensor*, **Stations heard** lists the id of every Emax station in range; enter yours in **Station id**
   (more than one id: see [Finding your station id](#finding-your-station-id)). It's kept across reboots.
3. Home Assistant discovers the device (ESPHome integration).

The ready-made images have no API encryption and no OTA password (like other ready-made ESPHome
images): anyone on your network can talk to them. For a key and passwords, build your own config
as below. Images are built by GitHub Actions from this repository on every push to `main`.

## Build your own

```bash
git clone <this repository> && cd lidl-tronic-weather-esphome
cp secrets.yaml.example secrets.yaml      # fill in WiFi (2.4 GHz) and the keys
```

Edit `weather-station.yaml`:

```yaml
substitutions:
  name: weather-station
  station_id: "0"          # your outdoor unit's id if you know it; else set it in the web UI
packages:
  board: !include boards/esp32s3/tlora-t3s3-v1.yaml   # your board from boards/INDEX.md
```

```bash
esphome run weather-station.yaml          # first time over USB
```

Later updates go over WiFi (`esphome run weather-station.yaml --device <ip>`). Home Assistant
finds the device by itself (ESPHome integration) and asks for `weather_api_key`.

### Finding your station id

The id is a 12-bit number the sensor picks at power-up; it can change after a battery swap or
re-pairing. The **Stations heard** sensor (web UI, Home Assistant, diagnostic) lists the
ids heard in the last 30 minutes, e.g. `234, 416 (T/H)` (T/H = temperature/humidity-only sensor).
Set yours as **Station id** (web UI or Home Assistant). With more than one id, compare the
temperatures with your base display: the log in the web UI shows them for stations that no slot
holds, and the neighbour slots show them for the rest. The value is stored in flash; `station_id` in the YAML is only the default for a
fresh device. A neighbour slot that had already taken that id lets it go. rtl_433 (`-R 215`)
shows the same id.

## Rain

| Entity | Meaning |
|---|---|
| Rain total | The sensor's own running counter; restarts when its batteries are changed. |
| Rain last hour | Rolling 60 minutes. Starts at 0 after a reboot; unknown after an hour without frames. |
| Rain this month | Calendar month, kept in flash. The first month counts from when this firmware was installed. |

Rain that fell while the receiver was off is added to the month, not to the last hour. A new
counter value counts once the next frame agrees with it (about 30 s later), so a single corrupted
frame adds nothing. After a change of station id the month goes on from the new counter.

The month needs a clock: SNTP (internet) or Home Assistant. It changes at local midnight in the
time zone of Home Assistant (2026.3 or newer), or else of the computer that built the firmware
(UTC for the ready-made images).

## Neighbour slots

`packages/neighbour_slot.yaml` is one slot; `weather-station.yaml` includes three. A free slot
takes the first station that neither `station_id` nor another slot takes, after hearing it in two
transmissions at least 10 s apart (so a noise frame that passes the 8-bit checksum can't claim
it). The claim is stored in flash and survives reboots. "Neighbour N release" frees the slot.
Entities a station type doesn't send (wind for a temp/hum-only sensor, UV/light for a gust model)
stay unknown. Remove the `nbN:` lines for no slots; add more for more.

A neighbour's station is theirs: use its readings for what you'd use a weather report for.

## Radio settings

From rtl_433 `emax.c` and RTL-SDR captures of the HG11911: 2-FSK NRZ, 90 µs/bit (11111 bit/s),
deviation about ±35 kHz, preamble `FF FF AA AA AA AA AA`, sync word `CA CA 54`, then 32 bytes
(byte 31 = sum of bytes 0-30). Each transmission repeats the frame; the component publishes
it once. See `packages/radio_sx126x.yaml` and `packages/radio_sx127x.yaml`.

| Byte | Field |
|---|---|
| 1 | kind (high nibble: 0 = wind/rain station, else temp/hum-only sensor), channel (low nibble) |
| 2-3 | 12-bit id; byte 3 bit 3 = battery low, bit 2 = pairing |
| 4-5 | temperature, °F × 10 + 900 (12 bits) |
| 6 | humidity, % |
| 7-8, 9-10, 11-12 | wind avg (0.2 km/h), direction (°), rain total (0.2 mm); each byte sent +1 |
| 16 | gust × 1.5 km/h when byte 29 = `0x16`; UV/lux in 13-15 when byte 29 = `0x17` |
| 31 | checksum |

## Board files

`boards/` is generated from Meshtastic's board definitions by `tools/gen_boards.py`: each
`variant.h` runs through the C preprocessor with that board's build flags, so its `#ifdef`s
resolve as in the Meshtastic build, and Arduino pin names come from the board's
`pins_arduino.h`. A board file sets the ESP32 variant, flash size, the radio pins, the OLED,
status LED, user button, battery ADC, and pins that must be held for receiving (RF switch,
Vext, external LNA/PA front-ends on e.g. Heltec V4 and Station G3). Regenerate:

```bash
git clone --depth 1 --filter=blob:none --sparse https://github.com/meshtastic/firmware.git fw
(cd fw && git sparse-checkout set variants boards)
git clone --depth 1 --filter=blob:none --sparse https://github.com/espressif/arduino-esp32.git ard
(cd ard && git sparse-checkout set variants)
git clone --depth 1 --filter=blob:none --sparse https://github.com/platformio/platform-espressif32.git pio
(cd pio && git sparse-checkout set boards)
python3 tools/gen_boards.py --meshtastic fw --arduino ard --pio pio
```

Don't edit board files by hand; to adjust one, copy it next to your config or override in
`weather-station.yaml` (`display: [{id: !extend oled, ...}]`, `substitutions`).

## Layout

```
components/emax_weather/   ESPHome external component (C++ + Python)
  emax_decode.h            pure decoder, no ESPHome dependency
  rain_stats.h             rain last hour / this month, no ESPHome dependency
packages/core.yaml         web UI, station entities, Station id, Stations heard
packages/network_secrets.yaml  WiFi/API key/OTA password from secrets.yaml (own builds)
packages/network_open.yaml     captive portal + Improv, no secrets (ready-made images)
packages/radio_sx126x.yaml / radio_sx127x.yaml
packages/oled.yaml         fonts and display pages
packages/neighbour_slot.yaml
boards/                    generated board files, INDEX.md, skipped.txt
tools/gen_boards.py        board generator
tools/build_images.py      ready-made images and flasher.json (CI: .github/workflows/images.yml)
tools/bthome_scan.py       BTHome BLE reader for a PC (uv run tools/bthome_scan.py)
firmware/images.json       boards that get ready-made images
tests/                     host tests of the decoder, the rain statistics and the BTHome encoder
nrf52-bthome/              XIAO nRF52840 + SX1262 firmware, BTHome over BLE (PlatformIO)
weather-station.yaml       example configuration
```

## Tests

```bash
g++ -std=c++17 -Wall -Wextra -Icomponents/emax_weather -o tests/test_decode tests/test_decode.cpp
tests/test_decode tests/vectors_synth.txt
g++ -std=c++17 -Wall -Wextra -Icomponents/emax_weather -o tests/test_rain tests/test_rain.cpp
tests/test_rain
g++ -std=c++17 -Wall -Wextra -Icomponents/emax_weather -Inrf52-bthome/src -o tests/test_bthome tests/test_bthome.cpp
tests/test_bthome tests/vectors_synth.txt
```

`vectors_synth.txt` comes from decoder-215 readings re-encoded by `tests/make_vectors.py`; it checks
the C++ arithmetic against that encoder, not against an independent source. `make_vectors.py real`
builds vectors from raw rtl_433 flex-decoder bits instead.

## License

MIT, see [LICENSE](LICENSE).

## Credits

- Frame format and scaling: [rtl_433](https://github.com/merbanan/rtl_433) `src/devices/emax.c`.
- Board pins: [Meshtastic firmware](https://github.com/meshtastic/firmware) `variants/`,
  [arduino-esp32](https://github.com/espressif/arduino-esp32) `variants/`.
- Radio drivers: ESPHome `sx126x` and `sx127x` components; [RadioLib](https://github.com/jgromes/RadioLib) in `nrf52-bthome/`.
- BLE format: [BTHome](https://bthome.io/).

# nrf52-bthome: Emax weather station → BTHome on a XIAO nRF52840

A small PlatformIO firmware (not ESPHome) for a **Seeed XIAO nRF52840 with an SX1262**
(Wio-SX1262 for XIAO, or the XIAO nRF52840 + Wio-SX1262 kit). The SX1262 receives the
Emax / Lidl TRONIC 433 MHz frames, `components/emax_weather/emax_decode.h` decodes them
(the same decoder the ESPHome build uses), and the XIAO broadcasts the latest reading of
one station as [BTHome v2](https://bthome.io/) BLE advertisements.

Home Assistant's **BTHome** integration finds it on its own through any Bluetooth adapter
or ESPHome Bluetooth proxy in range. You don't need WiFi, a hub or pairing. **Receive only**
on 433 MHz.

## Status

| Part | State |
|---|---|
| Build | All three pin sets compile (PlatformIO `nordicnrf52` 10.12.0, Adafruit nRF52 core 1.7.0, RadioLib 7.8.1). |
| BTHome packets | Host test (`tests/test_bthome.cpp`), plus decoding by `bthome-ble` 3.27.1 (the parser Home Assistant uses): every field reads back right. |
| On hardware | Tested 2026-12-17 on a XIAO nRF52840 Sense (bootloader 0.6.1, S140 7.3.0) + Wio-SX1262 with its stock antenna: Lidl TRONIC HG11911 heard at about -90 dBm, every frame good. `tools/bthome_scan.py` on a Linux PC decoded the advertisements. Not yet tried with Home Assistant itself. |

## What Home Assistant gets

| BTHome object | Entity | From |
|---|---|---|
| 0x02 temperature | Temperature (°C) | all |
| 0x2E humidity | Humidity (%) | all |
| 0x15 battery (binary) | Battery low | all |
| 0x44 speed (1st) | Speed 1: wind average (m/s) | weather stations |
| 0x44 speed (2nd) | Speed 2: gust (m/s) | gust models (HG11911) |
| 0x5E direction | Direction (°) | weather stations |
| 0x5F precipitation | Precipitation: **rain total** since the sensor powered up (mm) | weather stations |
| 0x46 UV index, 0x05 illuminance | UV, Illuminance (lx) | UV/lux models (W6) |
| 0x00 packet id | (drops duplicates) | all but UV/lux |

The device shows up as **Emax &lt;id&gt;** with the XIAO's BLE address. Wind is in m/s, which is
what BTHome sends; set the entity's display unit to km/h in Home Assistant if you prefer.
Dew point isn't sent: a legacy advertisement holds 31 bytes and the gust layout already uses
29. A template sensor in Home Assistant can compute it.

The UV/lux layout has no room for the packet id. The precipitation object tops out at
6553.5 mm.

## Hardware

- Seeed XIAO nRF52840 (or Sense), with its stock Adafruit UF2 bootloader and SoftDevice S140 7.3.0.
- SX1262 on one of these pin sets (from Meshtastic's `seeed_xiao_nrf52840_kit` variant):

| PlatformIO env | Module | CS | DIO1 | RESET | BUSY | RXEN |
|---|---|---|---|---|---|---|
| `xiao_wio_sx1262` (default) | Wio-SX1262 for XIAO / XIAO nRF52840 kit | D4 | D1 | D2 | D3 | D5 |
| `xiao_wio_sx1262_btb` | Wio-SX1262 with the 30-pin board-to-board connector | D3 | D0 | D2 | D1 | D4 |
| `xiao_diy_legacy` | DIY wiring, e.g. EBYTE E22 | D0 | D1 | D3 | D2 | D7 |

  SPI is SCK D8, MISO D9, MOSI D10 for all three. DIO2 drives the TX side of the RF switch,
  and DIO3 powers a 1.8 V TCXO. For a module with a plain crystal, add `-DLORA_TCXO_VOLTAGE=0`.
  Other wiring: change `src/config.h`.

**Band:** the Wio-SX1262 is made for 868/915 MHz. The SX1262 chip itself tunes 433 MHz, but the
module's matching and antenna will cost signal there. The same thing on the T3-S3 868 MHz board
left -85..-95 dBm at house distances. A 433 MHz antenna helps most.

## Build and flash

```bash
cd nrf52-bthome
pio run                      # default env; -e xiao_wio_sx1262_btb / -e xiao_diy_legacy for other wiring
pio run -t upload            # over USB (nrfutil DFU)
pio device monitor           # 115200
```

Or drag and drop: double-tap the XIAO's reset button. A USB drive (XIAO-SENSE or similar)
appears. Copy `.pio/build/<env>/firmware.uf2` onto it.

## Reading it without Home Assistant

`tools/bthome_scan.py` (repository root) listens with the PC's Bluetooth adapter and decodes
any BTHome device with `bthome-ble`, the parser Home Assistant uses. It needs
[uv](https://docs.astral.sh/uv/), which installs the dependencies itself:

```bash
uv run tools/bthome_scan.py                 # one line per new reading
uv run tools/bthome_scan.py --table         # live table, one row per device
uv run tools/bthome_scan.py --json --name Emax >> weather.jsonl   # log as JSON lines
uv run tools/bthome_scan.py --raw           # also show the service data bytes
```

```
14:51:04 Emax 234  CC:F1:4F:5A:18:04  -65 dBm  battery=off  direction=4 °  humidity=69 %  precipitation=2.2 mm  speed_1=0 m/s  speed_2=0 m/s  temperature=12.06 °C
```

`speed_1` is the wind average and `speed_2` the gust. `battery=on` means the battery is low.
On Linux it scans passively through BlueZ and falls back to active scanning if passive isn't
available. `--bindkey ADDRESS=KEY` decodes encrypted BTHome devices (other sensors; this
firmware doesn't encrypt).

## Picking the station

The serial console logs every frame it hears. Set the id once over USB serial:

```
status        station id, last reading, stations heard (last 30 min)
id 234        report station 234 (decimal, as rtl_433 and the ESPHome build show it; kept in flash)
id auto       forget the id
```

With no id set, the firmware locks on to the first station it hears in two transmissions
at least 10 s apart, and saves that id. In a neighbourhood with other Emax stations, check
`status` and compare temperatures with your base display. You can also set `STATION_ID` at
build time (`build_flags = ... -DSTATION_ID=234`). An id saved over serial takes precedence.

The BLE address stays the same when the id changes, so Home Assistant keeps the same
device and its entities.

## Behaviour

- Repeats of a frame within one transmission (5 s) are used once. Each new reading gets a
  new packet id and is advertised every second (`ADV_INTERVAL_MS`) until the next one comes.
- If the station isn't heard for 10 minutes (`STALE_AFTER_MS`), advertising stops. Home
  Assistant then marks the entities unavailable once its Bluetooth stack times the device
  out, instead of showing old values indefinitely. [Unverified: how long that timeout is.]
- The blue LED flashes for each new reading. A blinking red LED means the radio didn't start:
  check the wiring. The serial log gives the RadioLib error code.
- Advertisements aren't encrypted (BTHome supports AES-CCM with a bind key; not implemented).
  Anyone nearby with a BLE scanner can read the weather.

## Power

The SX1262 is in continuous receive, about 5 mA on its own by its datasheet, with BLE
advertising on top. Run it from USB. On a single LiPo cell it lasts days, not months
[Inference: from datasheet figures, not measured].

## Files

```
platformio.ini                 envs for the three pin sets
boards/seeed_xiao_nrf52840.json  board: nRF52840, S140 7.3.0 headers
linker/nrf52840_s140_v7.ld     app at 0x27000 (S140 7.x), up to 0xED000 (InternalFS)
variants/seeed_xiao_nrf52840/  XIAO pin map for the Adafruit nRF52 core
src/config.h                   pins, frequency, timings
src/bthome.h                   BTHome v2 encoder (host-tested)
src/main.cpp                   radio, station selection, BLE advertising, serial commands
tools/uf2.py                   writes firmware.uf2 after the build
```

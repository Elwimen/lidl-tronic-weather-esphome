#pragma once
// Pins and radio settings. Override any of these with -D in platformio.ini.
//
// Pin sets, from Meshtastic variants/nrf52840/seeed_xiao_nrf52840_kit/variant.h:
//   default : Wio-SX1262 for XIAO (standalone SKU 113010003, or the
//             XIAO nRF52840 + Wio-SX1262 kit SKU 102010710)
//   WIRING_BTB    : Wio-SX1262 with the 30-pin board-to-board connector
//   WIRING_LEGACY : DIY xiao_ble wiring for third-party modules (e.g. EBYTE E22)
// SPI is SCK D8, MISO D9, MOSI D10 on all of them.

#if defined(WIRING_LEGACY)
#define PIN_LORA_CS D0
#define PIN_LORA_DIO1 D1
#define PIN_LORA_BUSY D2
#define PIN_LORA_RESET D3
#define PIN_LORA_RXEN D7
#elif defined(WIRING_BTB)
#define PIN_LORA_CS D3
#define PIN_LORA_DIO1 D0
#define PIN_LORA_BUSY D1
#define PIN_LORA_RESET D2
#define PIN_LORA_RXEN D4
#else
#define PIN_LORA_CS D4
#define PIN_LORA_DIO1 D1
#define PIN_LORA_BUSY D3
#define PIN_LORA_RESET D2
#define PIN_LORA_RXEN D5
#endif

// TCXO on DIO3 (V); 0 for a module with a plain crystal.
#ifndef LORA_TCXO_VOLTAGE
#define LORA_TCXO_VOLTAGE 1.8f
#endif

// Receive frequency in MHz.
#ifndef EMAX_FREQUENCY_MHZ
#define EMAX_FREQUENCY_MHZ 433.92f
#endif

// Station id to report: the 12-bit id in decimal, as rtl_433 and the ESPHome
// build show it.
// 0 = take it from flash; if flash has none, lock on to the first station
// heard in two transmissions at least 10 s apart. Change it later over USB
// serial with "id <number>".
#ifndef STATION_ID
#define STATION_ID 0
#endif

// BLE advertising interval (ms) and TX power (dBm: -40 -20 -16 -12 -8 -4 0 2 3 4 5 6 7 8).
#ifndef ADV_INTERVAL_MS
#define ADV_INTERVAL_MS 1000
#endif
#ifndef BLE_TX_POWER
#define BLE_TX_POWER 4
#endif

// Stop advertising when the station has not been heard for this long, so
// Home Assistant shows the sensors as unavailable instead of stale values.
#ifndef STALE_AFTER_MS
#define STALE_AFTER_MS (10UL * 60UL * 1000UL)
#endif

// Frames identical to the previous one within this window are repeats of the
// same transmission and are dropped.
#ifndef REPEAT_WINDOW_MS
#define REPEAT_WINDOW_MS 5000UL
#endif

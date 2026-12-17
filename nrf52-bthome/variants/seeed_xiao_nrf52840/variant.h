// Seeed XIAO nRF52840 pin map for the Adafruit nRF52 Arduino core.
// Pin numbers from the XIAO nRF52840 pinout, as used in Meshtastic's
// variants/nrf52840/seeed_xiao_nrf52840_kit/variant.cpp.
#ifndef _VARIANT_SEEED_XIAO_NRF52840_
#define _VARIANT_SEEED_XIAO_NRF52840_

#define VARIANT_MCK (64000000ul)
#define USE_LFXO  // 32.768 kHz crystal

#include "WVariant.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PINS_COUNT (17)
#define NUM_DIGITAL_PINS (17)
#define NUM_ANALOG_INPUTS (6)
#define NUM_ANALOG_OUTPUTS (0)

#define D0 (0ul)
#define D1 (1ul)
#define D2 (2ul)
#define D3 (3ul)
#define D4 (4ul)
#define D5 (5ul)
#define D6 (6ul)
#define D7 (7ul)
#define D8 (8ul)
#define D9 (9ul)
#define D10 (10ul)

// RGB LED, common anode (on = LOW)
#define LED_RED (11)
#define LED_BLUE (12)
#define LED_GREEN (13)
#define PIN_LED1 LED_GREEN
#define PIN_LED2 LED_BLUE
#define LED_BUILTIN PIN_LED1
#define LED_CONN PIN_LED2
#define LED_STATE_ON 0

#define PIN_A0 (0)
#define PIN_A1 (1)
#define PIN_A2 (2)
#define PIN_A3 (3)
#define PIN_A4 (4)
#define PIN_A5 (5)
static const uint8_t A0 = PIN_A0;
static const uint8_t A1 = PIN_A1;
static const uint8_t A2 = PIN_A2;
static const uint8_t A3 = PIN_A3;
static const uint8_t A4 = PIN_A4;
static const uint8_t A5 = PIN_A5;
#define ADC_RESOLUTION 12

#define PIN_VBAT_READ (14)   // P0.14: pull low to enable the battery divider
#define PIN_CHG_HICHG (15)   // P0.13: BQ25101 charge current select
#define PIN_VBAT (16)        // P0.31 (AIN7): battery voltage / 2 (approx.)

#define PIN_SERIAL1_RX (7)
#define PIN_SERIAL1_TX (6)

#define SPI_INTERFACES_COUNT 1
#define PIN_SPI_MISO (9)
#define PIN_SPI_MOSI (10)
#define PIN_SPI_SCK (8)
static const uint8_t SS = (4);
static const uint8_t MOSI = PIN_SPI_MOSI;
static const uint8_t MISO = PIN_SPI_MISO;
static const uint8_t SCK = PIN_SPI_SCK;

#define WIRE_INTERFACES_COUNT 1
#define PIN_WIRE_SDA (4)
#define PIN_WIRE_SCL (5)

#ifdef __cplusplus
}
#endif

#endif

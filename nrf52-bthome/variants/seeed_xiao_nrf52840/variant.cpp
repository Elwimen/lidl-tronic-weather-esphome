#include "variant.h"

#include "nrf.h"
#include "wiring_constants.h"
#include "wiring_digital.h"

const uint32_t g_ADigitalPinMap[] = {
    2,   // D0  P0.02 (A0)
    3,   // D1  P0.03 (A1)
    28,  // D2  P0.28 (A2)
    29,  // D3  P0.29 (A3)
    4,   // D4  P0.04 (A4, SDA)
    5,   // D5  P0.05 (A5, SCL)
    43,  // D6  P1.11 (TX)
    44,  // D7  P1.12 (RX)
    45,  // D8  P1.13 (SCK)
    46,  // D9  P1.14 (MISO)
    47,  // D10 P1.15 (MOSI)
    26,  // D11 P0.26 LED red
    6,   // D12 P0.06 LED blue
    30,  // D13 P0.30 LED green
    14,  // D14 P0.14 VBAT read enable
    13,  // D15 P0.13 BQ25101 HICHG
    31,  // D16 P0.31 VBAT (AIN7)
};

void initVariant() {
  pinMode(LED_RED, OUTPUT);
  digitalWrite(LED_RED, !LED_STATE_ON);
  pinMode(LED_GREEN, OUTPUT);
  digitalWrite(LED_GREEN, !LED_STATE_ON);
  pinMode(LED_BLUE, OUTPUT);
  digitalWrite(LED_BLUE, !LED_STATE_ON);
}

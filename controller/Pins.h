#ifndef PINS_H
#define PINS_H

// Every controller pin in one place (Arduino Nano ESP32, "By Arduino pin" numbering).
// To rewire, change it here only. D0/D1 are the UART link to the gateway: don't use them.

#include <Arduino.h>

// Stirring
const uint8_t STIR_HALL_PIN   = D2;   // Hall sensor signal
const uint8_t STIR_MOTOR_PIN  = D10;  // motor MOSFET gate, 20 kHz PWM (5 V motor)

// Heating
const uint8_t THERMISTOR_PIN  = A5;   // divider fed from 3V3, NOT 5V
const uint8_t HEATER_PIN      = D9;   // heater MOSFET gate, 20 kHz PWM (12 V heater)

// pH
const uint8_t PH_PROBE_PIN    = A0;   // pH board Po
const uint8_t ALKALI_PUMP_PIN = D5;   // pump with the pH 10 solution (6 V)
const uint8_t ACID_PUMP_PIN   = D4;   // pump with the pH 4 solution (6 V)
const uint8_t UNUSED_OLD_PUMP_PIN = D6;  // used to be a pump: held LOW in case it is still wired

#endif

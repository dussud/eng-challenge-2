// Heating subsystem: bang-bang control with hysteresis
// Board: Arduino Nano ESP32 (3.3 V logic)
// Wiring: thermistor divider -> A5: 10k fixed resistor from 3V3 to A5, 10k NTC from A5 to GND
//         (3V3, not 5V: the ESP32's pins are not 5 V tolerant)
//         Heater MOSFET gate -> D9 (heater on the 12 V supply)

#include <Arduino.h>
#include "Heating.h"

// Pins
static const uint8_t THERMISTOR_PIN = A5, HEATER_PIN = D9;

// Thermistor
static const float R = 10000, Ro = 10000;  // fixed resistor, NTC resistance at To
static const float To = 25, beta = 4220;
static const float VSUPPLY_MV = 3300;      // CHECK: measure the 3V3 pin with a multimeter

// The ESP32 ADC can't read close to 0 V or above ~3.1 V, so readings outside this
// window mean the thermistor is shorted or disconnected.
static const uint32_t FAULT_LOW_MV = 100, FAULT_HIGH_MV = 3000;

// Control
static const float deltaT = 0.5;           // on below setpoint - 0.5, off above setpoint + 0.5
static const float SET_MIN = 25, SET_MAX = 35;
static const float CUTOFF = 40;            // heater forced off above this (safety)

// Heater PWM: 10-bit at 1 kHz. 60 % = 614 keeps the 3 ohm element under its 30 W rating
// on 12 V (12 V across 3 ohm is 48 W at full duty).
static const uint32_t HEATER_FREQ_HZ = 1000;
static const uint8_t HEATER_BITS = 10;
static const uint32_t HEATER_ON_DUTY = 614;
static const uint8_t HEATER_CHANNEL = 2;   // older board package only; Stirring uses channel 0

static const unsigned long SAMPLE_INTERVAL = 100;  // ms

static float T = NAN;
static bool heater = false;
static unsigned long T1 = 0;

static void writeHeater(uint32_t duty) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(HEATER_PIN, duty);
#else
  ledcWrite(HEATER_CHANNEL, duty);
#endif
}

void heatingSetup() {
  pinMode(THERMISTOR_PIN, INPUT);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(HEATER_PIN, HEATER_FREQ_HZ, HEATER_BITS);
#else
  ledcSetup(HEATER_CHANNEL, HEATER_FREQ_HZ, HEATER_BITS);  // own timer (channels pair up per timer)
  ledcAttachPin(HEATER_PIN, HEATER_CHANNEL);
#endif
  writeHeater(0);
}

// Returns the latest temperature; reads and controls every 100 ms.
// No setpoint yet (NAN) -> heater stays off.
float heatingUpdate(float setpoint) {
  if (millis() - T1 < SAMPLE_INTERVAL) return T;
  T1 = millis();

  // Average 8 readings, in millivolts (the ESP32 core applies its factory ADC calibration)
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 8; i++) sum += analogReadMilliVolts(THERMISTOR_PIN);
  uint32_t mV = sum / 8;

  if (mV < FAULT_LOW_MV || mV > FAULT_HIGH_MV) {
    T = NAN;
    heater = false;
  } else {
    // Divider: 3V3 - R - A5 - Rth - GND, so Rth = R * V / (Vsupply - V)
    float Rth = R * mV / (VSUPPLY_MV - mV);
    T = (To + 273.15) * beta / (beta + (To + 273.15) * log(Rth / Ro)) - 273.15;

    if (isnan(setpoint) || T > CUTOFF) {
      heater = false;
    } else {
      float Tset = constrain(setpoint, SET_MIN, SET_MAX);
      if (T < Tset - deltaT) heater = true;
      if (T > Tset + deltaT) heater = false;
    }
  }

  writeHeater(heater ? HEATER_ON_DUTY : 0);
  return T;
}

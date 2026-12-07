// Heating subsystem: bang-bang control with hysteresis
// Board: Arduino Nano ESP32 (3.3 V logic)
// Wiring (same divider as the heating team's test board):
//   3V3 -- 10k NTC thermistor -- A5 -- 10k fixed resistor -- GND
//   (3V3, not 5V: the ESP32's pins are not 5 V tolerant)
//   Heater MOSFET gate -> D9 (heater on the 12 V supply). The test board uses D6, but on the
//   full controller D6 is pH pump 2.
// If a board has the thermistor and resistor swapped, set NTC_ON_TOP to false.

#include <Arduino.h>
#include "Heating.h"

// Pins
static const uint8_t THERMISTOR_PIN = A5, HEATER_PIN = D9;

// Thermistor
static const bool NTC_ON_TOP = true;       // true: NTC between 3V3 and A5 (warmer = higher voltage)
static const float R = 10000, Ro = 10000;  // fixed resistor, NTC resistance at To
static const float To = 25, beta = 4220;   // replace with the values from fit_thermistor.py
static const float VSUPPLY_MV = 3300;      // CHECK: measure the 3V3 pin with a multimeter

// The ESP32 ADC can't read close to 0 V or above ~3.1 V, so readings outside this
// window mean the thermistor is shorted or disconnected.
static const uint32_t FAULT_LOW_MV = 100, FAULT_HIGH_MV = 3000;

// Control
static const float deltaT = 0.5;           // on below setpoint - 0.5, off above setpoint + 0.5
static const float SET_MIN = 25, SET_MAX = 35;
static const float CUTOFF = 40;            // heater forced off above this (safety)

// Runaway check: if the heater stays on for RUNAWAY_MS and the reading hasn't risen by
// RUNAWAY_MIN_RISE, the reading can't be trusted (thermistor out of the water, divider
// wired the other way round, heater not connected), so the heater is locked off until
// the setpoint changes. CHECK both numbers against a real heat-up from the step-response run.
static const unsigned long RUNAWAY_MS = 600000;  // 10 min
static const float RUNAWAY_MIN_RISE = 0.5;       // °C

// Heater PWM: 10-bit at 20 kHz, as on the test board. 639 / 1023 = 62.5 % of 48 W
// (12 V across 3 ohm) = 30 W, the heater's limit.
static const uint32_t HEATER_FREQ_HZ = 20000;
static const uint8_t HEATER_BITS = 10;
static const uint32_t HEATER_ON_DUTY = 639;
static const uint8_t HEATER_CHANNEL = 2;   // older board package only; Stirring uses channel 0

static const unsigned long SAMPLE_INTERVAL = 100;  // ms

static float T = NAN;
static bool heater = false;
static unsigned long T1 = 0;

static bool runaway = false;
static unsigned long heaterOnSinceMs = 0;
static float tempAtHeaterOn = NAN;
static float lastSetpoint = NAN;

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

// Locks the heater off if it has been on for RUNAWAY_MS without the temperature rising.
static void checkRunaway() {
  if (!heater) {
    heaterOnSinceMs = 0;
    return;
  }
  if (heaterOnSinceMs == 0) {             // heater just switched on: start the window
    heaterOnSinceMs = millis();
    tempAtHeaterOn = T;
    return;
  }
  if (millis() - heaterOnSinceMs < RUNAWAY_MS) return;
  if (T - tempAtHeaterOn < RUNAWAY_MIN_RISE) {
    runaway = true;
    heater = false;
    Serial.println("HEATING FAULT: heater on for 10 min but the temperature didn't rise. "
                   "Heater locked off; check the thermistor, then send a new setpoint.");
  } else {                                // rising as expected: start a new window
    heaterOnSinceMs = millis();
    tempAtHeaterOn = T;
  }
}

// Returns the latest temperature; reads and controls every 100 ms.
// No setpoint yet (NAN) -> heater stays off.
float heatingUpdate(float setpoint) {
  if (millis() - T1 < SAMPLE_INTERVAL) return T;
  T1 = millis();

  // A new setpoint (or clearing it) releases a runaway lock
  bool changed = isnan(setpoint) ? !isnan(lastSetpoint) : (isnan(lastSetpoint) || setpoint != lastSetpoint);
  if (changed) runaway = false;
  lastSetpoint = setpoint;

  // Average 8 readings, in millivolts (the ESP32 core applies its factory ADC calibration)
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 8; i++) sum += analogReadMilliVolts(THERMISTOR_PIN);
  float mV = sum / 8.0;

  if (mV < FAULT_LOW_MV || mV > FAULT_HIGH_MV) {
    T = NAN;
    heater = false;
  } else {
    float Rth = NTC_ON_TOP ? R * (VSUPPLY_MV - mV) / mV    // 3V3 - Rth - A5 - R - GND
                           : R * mV / (VSUPPLY_MV - mV);   // 3V3 - R - A5 - Rth - GND
    T = (To + 273.15) * beta / (beta + (To + 273.15) * log(Rth / Ro)) - 273.15;

    if (isnan(setpoint) || T > CUTOFF || runaway) {
      heater = false;
    } else {
      float Tset = constrain(setpoint, SET_MIN, SET_MAX);
      if (T < Tset - deltaT) heater = true;
      if (T > Tset + deltaT) heater = false;
    }
    checkRunaway();
  }
  if (!heater) heaterOnSinceMs = 0;

  writeHeater(heater ? HEATER_ON_DUTY : 0);
  return T;
}

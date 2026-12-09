// Heating subsystem: on/off control with hysteresis and two power levels
// Board: Arduino Nano ESP32 (3.3 V logic)
// Calibration and control are the heating team's tested test-board code, unchanged in behaviour:
//   - every 100 ms, average 64 ADC readings taken 200 us apart, then smooth with an EMA (alpha 0.1)
//   - temperature = slope * volts + intercept (linear fit to their thermometer readings)
//   - heater on at or below setpoint - 0.5 C, off at or above the setpoint
//   - full power (639/1023 = 30 W) more than 1 C below the setpoint, low power (300) closer in
// Differences from the test-board sketch, needed on the shared controller:
//   - the 64 readings are taken without delay(), so stirring and pH keep running meanwhile
//   - the setpoint comes from the dashboard/console; no setpoint = heater off
//   - safety: heater off above 40 C, off on a disconnected/shorted thermistor, and locked off if
//     it runs at full power for 10 min without the temperature rising
// Wiring: 3V3 -- 10k NTC -- THERMISTOR_PIN -- 10k -- GND; heater MOSFET gate -> HEATER_PIN.
// Pins are in Pins.h.

#define HEATING_DEBUG 0  // 1 = print volts, temperature and heater power every second (for recalibrating)

#include <Arduino.h>
#include "Heating.h"
#include "Pins.h"

// Calibration (heating team, from their MATLAB fit). Only valid for their thermistor, divider
// and 3V3 supply: refit if any of those change.
static const float KADC = 3.25 / 4095.0;         // volts per ADC count (their measured 3V3)
static const float SLOPE = 26.306662636298313;   // C per volt
static const float INTERCEPT = -16.272928896688782;  // C

// Offset correction (heating team, fitted against the thermometer): a quadratic in
// x = Tlinear - 30, fitted for Tlinear 25-35 C. Their sketch clamps Tlinear to 25-35, which would
// freeze the reading at 26.1 C below that range and at 38.7 C above it, so the 40 C cutoff could
// never trip. Here the curve is used inside 25-35 C and continued in a straight line (same slope as
// the curve's end) outside it, so the reading keeps moving.
static const float CORR_A = 0.020473, CORR_B = 1.258587, CORR_C = 31.896852;
static const float CORR_MIN = 25.0, CORR_MAX = 35.0;

static float correctTemperature(float tl) {
  float x = constrain(tl, CORR_MIN, CORR_MAX) - 30.0;
  float t = CORR_A * x * x + CORR_B * x + CORR_C;
  float slope = 2 * CORR_A * x + CORR_B;          // the curve's slope at the clamped point
  return t + slope * (tl - constrain(tl, CORR_MIN, CORR_MAX));  // 0 inside 25-35 C
}

// Filtering
static const int NUM_SAMPLES = 64;
static const unsigned long SAMPLE_GAP_US = 200;
static const float ALPHA = 0.1;                  // EMA: smaller = smoother but slower

// A reading outside this window means the thermistor is disconnected (pin pulled to 0 V)
// or shorted (pin at 3V3), not a temperature.
static const float FAULT_LOW_V = 0.3, FAULT_HIGH_V = 3.0;

// Control
static const float DELTA_T = 0.5;                // on at setpoint - 0.5 C, off at the setpoint
static const float RAMP_BAND = 1.0;              // full power further than this below the setpoint
static const uint32_t POWER_HIGH = 639;          // 62.5 % of 48 W = 30 W, the heater's limit
static const uint32_t POWER_LOW = 300;
static const float SET_MIN = 25, SET_MAX = 35;
static const float CUTOFF = 40;                  // heater forced off above this

// Runaway check: full power for RUNAWAY_MS without the reading rising RUNAWAY_MIN_RISE means the
// reading can't be trusted (thermistor out of the water, heater not connected), so the heater is
// locked off until the setpoint changes. Only full power counts: at low power the temperature may
// level off just below the setpoint, which is normal.
static const unsigned long RUNAWAY_MS = 600000;  // 10 min
static const float RUNAWAY_MIN_RISE = 0.5;       // C

// Heater PWM: 10-bit at 20 kHz, as on the test board
static const uint32_t HEATER_FREQ_HZ = 20000;
static const uint8_t HEATER_BITS = 10;
static const uint8_t HEATER_CHANNEL = 2;   // older board package only; Stirring uses channel 0

static const unsigned long CONTROL_INTERVAL_MS = 100;

static float T = NAN;          // latest temperature (after the offset correction), NAN on a fault
static float tLinear = NAN;    // before the correction, for HEATING_DEBUG
static float vFiltered = NAN;  // smoothed volts, NAN until the first good reading
static bool heater = false;
static uint32_t duty = 0;
static unsigned long lastControlMs = 0;

// Sampling burst state
static bool sampling = false;
static int sampleCount = 0;
static uint32_t sampleSum = 0;
static unsigned long lastSampleUs = 0;

static bool runaway = false;
static unsigned long fullPowerSinceMs = 0;
static float tempAtFullPower = NAN;
static float lastSetpoint = NAN;

static void writeHeater(uint32_t d) {
  duty = d;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(HEATER_PIN, d);
#else
  ledcWrite(HEATER_CHANNEL, d);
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
  lastControlMs = millis();
}

float heatingHeaterDuty() { return duty / 1023.0; }

// Takes one ADC reading per call, at most one every 200 us, until 64 are in.
// Returns true once the burst is complete.
static bool sampleBurst() {
  if (!sampling) {
    sampling = true;
    sampleCount = 0;
    sampleSum = 0;
    lastSampleUs = micros() - SAMPLE_GAP_US;
  }
  if (micros() - lastSampleUs < SAMPLE_GAP_US) return false;
  lastSampleUs = micros();
  sampleSum += analogRead(THERMISTOR_PIN);
  sampleCount++;
  if (sampleCount < NUM_SAMPLES) return false;
  sampling = false;
  return true;
}

// Locks the heater off after RUNAWAY_MS at full power without the temperature rising.
static void checkRunaway(bool fullPower) {
  if (!fullPower) {
    fullPowerSinceMs = 0;
    return;
  }
  if (fullPowerSinceMs == 0) {            // full power just started: open a window
    fullPowerSinceMs = millis();
    tempAtFullPower = T;
    return;
  }
  if (millis() - fullPowerSinceMs < RUNAWAY_MS) return;
  if (T - tempAtFullPower < RUNAWAY_MIN_RISE) {
    runaway = true;
    heater = false;
    fullPowerSinceMs = 0;                 // a new setpoint starts a fresh window
    Serial.println("HEATING FAULT: heater at full power for 10 min but the temperature didn't rise. "
                   "Heater locked off; check the thermistor is in the water, then send a new setpoint.");
  } else {                                // rising as expected: open a new window
    fullPowerSinceMs = millis();
    tempAtFullPower = T;
  }
}

// Call every loop(). Starts a 64-reading burst every 100 ms and, once it is complete, updates
// the temperature and the heater. Returns the latest temperature (NAN on a sensor fault).
float heatingUpdate(float setpoint) {
  // A new setpoint (or clearing it) releases a runaway lock
  bool changed = isnan(setpoint) ? !isnan(lastSetpoint) : (isnan(lastSetpoint) || setpoint != lastSetpoint);
  if (changed) runaway = false;
  lastSetpoint = setpoint;

  if (!sampling) {                        // start a burst every 100 ms
    if (millis() - lastControlMs < CONTROL_INTERVAL_MS) return T;
    lastControlMs = millis();
  }
  if (!sampleBurst()) return T;

  float v = KADC * (sampleSum / (float)NUM_SAMPLES);

  if (v < FAULT_LOW_V || v > FAULT_HIGH_V) {
    T = NAN;
    vFiltered = NAN;          // restart the filter when the thermistor comes back
    heater = false;
  } else {
    vFiltered = isnan(vFiltered) ? v : ALPHA * v + (1.0 - ALPHA) * vFiltered;
    tLinear = SLOPE * vFiltered + INTERCEPT;
    T = correctTemperature(tLinear);

    if (isnan(setpoint) || T > CUTOFF || runaway) {
      heater = false;
    } else {
      float Tset = constrain(setpoint, SET_MIN, SET_MAX);
      if (T >= Tset) heater = false;
      else if (T <= Tset - DELTA_T) heater = true;
      // in between: keep the previous state
    }
  }

  bool fullPower = heater && T < constrain(setpoint, SET_MIN, SET_MAX) - RAMP_BAND;
  checkRunaway(fullPower);
  if (!heater) fullPower = false;

  writeHeater(!heater ? 0 : fullPower ? POWER_HIGH : POWER_LOW);

#if HEATING_DEBUG
  static unsigned long lastPrint = 0;
  if (millis() - lastPrint >= 1000) {
    lastPrint = millis();
    Serial.print("[heating] V raw "); Serial.print(v, 4);
    Serial.print("  V smoothed "); Serial.print(vFiltered, 4);
    Serial.print("  T linear "); Serial.print(tLinear, 2);
    Serial.print("  T corrected "); Serial.print(T, 2);
    Serial.print("  duty "); Serial.println(duty);
  }
#endif
  return T;
}

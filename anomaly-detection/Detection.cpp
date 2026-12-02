// Per-subsystem z-score anomaly detection
//
// Each feature is compared with its normal behaviour, learned offline from 30
// minutes of the nofaults stream (mean and standard deviation, see BASELINE):
//
//   z = (x - mean) / std     "how many standard deviations above normal"
//
// Each subsystem gets a score from its own features, and its own alarm.
//
// Temperature is one-sided. The controller hides a sensor fault: when the
// sensor reads low, the heater works harder until the reading is back at the
// setpoint. So we flag "heater above normal" or "reading below setpoint". After
// the fault clears, the reactor is overheated: the reading sits above the
// setpoint and the heater backs off while it cools, for several minutes. That
// is recovery, not a new fault, so those directions are ignored.
//
// pH and stirring are two-sided (any direction counts).
//
// Hysteresis stops the alarm flickering: it turns on when the score reaches
// the high threshold and only turns off once it drops below the low one.
//
// The nofaults stream is very steady (temperature within ~0.015 °C), so std is
// tiny and real faults reach z of 100+. The thresholds were tuned by replaying
// recorded streams (analyse.py), not chosen by the usual "3 sigma" rule.

#include <Arduino.h>
#include "Detection.h"

struct Stat { float mean, std; };

// BASELINE: from analyse.py on 30 min of nofaults (setpoints 30 °C, pH 5, 1000 rpm)
static const Stat TempErr   = {0.000258112, 0.0149586};   // temperature - setpoint (°C)
static const Stat HeaterPwm = {0.463053, 0.00322793};
static const Stat PhErr     = {0.017682, 0.123992};       // pH - setpoint
static const Stat AcidPwm   = {0.00198628, 0.00386566};
static const Stat BasePwm   = {0.00130197, 0.00270424};
static const Stat RpmErr    = {-0.0145273, 5.34002};      // rpm - setpoint
static const Stat MotorPwm  = {0.849702, 0.00253126};

// Alarm thresholds per subsystem: raise at HIGH, clear below LOW
static const float TEMP_HIGH = 100, TEMP_LOW = 60;
static const float PH_HIGH   = 10,  PH_LOW   = 6;
static const float STIR_HIGH = 8,   STIR_LOW  = 5;

// Signed z-score: positive = above normal, negative = below
static float z(float x, Stat s) {
  return (x - s.mean) / s.std;
}

// Hysteresis: update one alarm from its score
static bool alarm(bool on, float score, float high, float low) {
  if (score >= high) return true;
  if (score <= low) return false;
  return on;   // in between: keep the current state
}

Detection detectAnomaly(const Sample &s) {
  static Detection d = {};   // keeps the alarm states between samples

  // Temperature: heater working harder than normal, or reading below setpoint
  d.tempScore = max(z(s.heaterPwm, HeaterPwm),
                    -z(s.temperature - s.setTemperature, TempErr));

  // pH and stirring: largest deviation in either direction
  d.phScore   = max(fabsf(z(s.ph - s.setPh, PhErr)),
                    max(fabsf(z(s.acidPwm, AcidPwm)), fabsf(z(s.basePwm, BasePwm))));
  d.stirScore = max(fabsf(z(s.rpm - s.setRpm, RpmErr)),
                    fabsf(z(s.motorPwm, MotorPwm)));

  d.temperature = alarm(d.temperature, d.tempScore, TEMP_HIGH, TEMP_LOW);
  d.ph          = alarm(d.ph, d.phScore, PH_HIGH, PH_LOW);
  d.stirring    = alarm(d.stirring, d.stirScore, STIR_HIGH, STIR_LOW);
  return d;
}

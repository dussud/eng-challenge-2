// pH control - bang-bang with hysteresis and pulsed dosing
// Prints Voltage, pH, Setpoint and Pump (1 acid, -1 alkali, 0 off) every second when DEBUG is 1
// For calibration, set PUMPS_ENABLED to 0: the pumps never switch on, it only reads pH.
// A STUCK alarm is cleared by sending a new setpoint from the dashboard.

#define DEBUG 0          // 1 = print readings to the Serial Monitor every second
#define PUMPS_ENABLED 1  // 0 = only read and print pH (use this for calibration)

#include <Arduino.h>
#include "PH.h"
#include "Pins.h"

// Pins 
static const uint8_t PH_PIN = PH_PROBE_PIN, ACID_PIN = ACID_PUMP_PIN, ALKALI_PIN = ALKALI_PUMP_PIN;  // see Pins.h

// Calibration
static const float PH_SLOPE = 14.899, PH_OFFSET = -23.663;

// Setpoint limits (spec: pH 3-7)
static const float SET_MIN = 3.0, SET_MAX = 7.0;

// Control 
static const float START_BAND = 0.2;          // start dosing when further than this from the setpoint
static const float STOP_BAND = 0.1;           // stop dosing when this close to the setpoint
static const unsigned long PULSE_MS = 300;    // pump on-time per dose (1 s moved the pH 1-2.5 units: far too much)
static const unsigned long WAIT_MS = 30000;   // pause after each dose: a dose takes 10-25 s to show on the probe
static const unsigned long PUMP_TEST_MS = 3000; // manual circuit test (console keys 1 / 2)
static const int MAX_PULSES = 10;             // doses in a row that must make progress...
static const float MIN_PROGRESS = 0.05;       

// Sensor
static const unsigned long SAMPLE_MS = 100;   // 10 readings per second
static const int NSAMPLES = 20;               // average over the last 2 s
static const int MV_MIN = 50, MV_MAX = 3200;  // outside this = sensor unplugged or shorted
static const float PH_MIN_VALID = 1.0, PH_MAX_VALID = 13.0;  // outside this = probe fault

// State
static int samples[NSAMPLES], sampleIndex = 0, sampleCount = 0;
static float volts = 0, pH = NAN;
static bool fault = true, stuck = false;
static int dosingDir = 0;           // +1 = adding acid, -1 = adding alkali, 0 = not dosing
static bool pumpOn = false, dosedBefore = false;
static unsigned long lastSample = 0, doseStart = 0, lastPrint = 0;
static int pulseCount = 0;
static float checkDist = 0, lastSetpoint = NAN;
static unsigned long pulseMs = PULSE_MS;     // length of the current pump run
static int testDir = 0;                     // +1 / -1 while a manual pump test runs
static bool setupDone = false;
static int faultShown = -1;                 // last fault / stuck state printed
static bool stuckShown = false;
static bool haveReading = false;          // first 2 s average done

static void pumpsOff() {
  digitalWrite(ACID_PIN, LOW);
  digitalWrite(ALKALI_PIN, LOW);
  pumpOn = false;
  testDir = 0;
}

int phPumpState() { return pumpOn ? (testDir ? testDir : dosingDir) : 0; }

bool phTestPump(int pumpNumber) {
  if (!setupDone || (pumpNumber != 1 && pumpNumber != 2)) return false;
  testDir = (pumpNumber == 2) ? +1 : -1;      // 2 = acid (pH 4, D4), 1 = alkali (pH 10, D5)
  digitalWrite(ACID_PIN, testDir > 0 ? HIGH : LOW);
  digitalWrite(ALKALI_PIN, testDir < 0 ? HIGH : LOW);
  pumpOn = true;
  dosedBefore = true;                         // normal dosing waits PULSE_MS + WAIT_MS after this
  doseStart = millis();
  pulseMs = PUMP_TEST_MS;
  return true;
}

static void startDose() {
  digitalWrite(ACID_PIN, dosingDir > 0 ? HIGH : LOW);   // never both at once
  digitalWrite(ALKALI_PIN, dosingDir < 0 ? HIGH : LOW);
  pumpOn = true;
  dosedBefore = true;
  doseStart = millis();
  pulseMs = PULSE_MS;
  pulseCount++;
}

// Average of the stored samples with the highest and lowest dropped 
static float averageMilliVolts() {
  long sum = 0;
  int lo = samples[0], hi = samples[0];
  for (int i = 0; i < NSAMPLES; i++) {
    sum += samples[i];
    lo = min(lo, samples[i]);
    hi = max(hi, samples[i]);
  }
  return float(sum - lo - hi) / (NSAMPLES - 2);
}

static void readSensor() {
  samples[sampleIndex] = analogReadMilliVolts(PH_PIN);   // calibrated millivolts
  sampleIndex = (sampleIndex + 1) % NSAMPLES;
  if (sampleCount < NSAMPLES) { sampleCount++; return; }  // wait for 2 s of readings

  float mv = averageMilliVolts();
  volts = mv / 1000.0;
  pH = PH_SLOPE * volts + PH_OFFSET;
  fault = (mv < MV_MIN || mv > MV_MAX || pH < PH_MIN_VALID || pH > PH_MAX_VALID);
  haveReading = true;
}

// Decides whether to give another dose. Called once the pump is off and the wait is over.
static void control(float setpoint) {
  float err = pH - setpoint;   // positive = too alkaline (needs acid), negative = too acidic (needs alkali)
  float dist = fabsf(err);

  if (dosingDir == 0) {        // not dosing: start only when outside the START band
    if (dist <= START_BAND) return;
    dosingDir = (err > 0) ? +1 : -1;
    pulseCount = 0;
    checkDist = dist;
  } else if ((dosingDir > 0 && err <= STOP_BAND) || (dosingDir < 0 && err >= -STOP_BAND)) {
    dosingDir = 0;             // close enough (or overshot): stop
    return;
  }

  if (pulseCount >= MAX_PULSES) {           // check progress every MAX_PULSES doses
    if (dist > checkDist - MIN_PROGRESS) {  // pH hasn't moved towards the setpoint
      stuck = true;                         // empty reagent, broken pump, probe out of liquid
      dosingDir = 0;
      return;
    }
    pulseCount = 0;
    checkDist = dist;
  }
  startDose();
}

void phSetup() {
  pinMode(ACID_PIN, OUTPUT);
  pinMode(ALKALI_PIN, OUTPUT);
  pumpsOff();
  setupDone = true;
}

// Call on every loop(). Returns the latest pH, or NAN if the sensor reading is bad.
float phUpdate(float setpoint) {
  unsigned long now = millis();

  // End the dose on time (checked on every call so the pulse length is accurate)
  if (pumpOn && now - doseStart >= pulseMs) pumpsOff();

  if (now - lastSample >= SAMPLE_MS) {
    lastSample = now;
    readSensor();

    // A new setpoint from the dashboard clears the stuck alarm
    if (!isnan(setpoint) && setpoint != lastSetpoint) { stuck = false; lastSetpoint = setpoint; }

    // Say when dosing stops for a reason the operator can't otherwise see (printed whatever DEBUG is)
    if (haveReading && (int)fault != faultShown) {
      faultShown = fault;
      Serial.println(fault ? "pH: probe reading out of range (unplugged? not 0-3.2 V?), pumps off"
                           : "pH: probe reading OK");
    }
    if (stuck != stuckShown) {
      stuckShown = stuck;
      if (stuck) Serial.println("pH STUCK: 10 doses without the pH moving towards the setpoint, pumps off. "
                                "Check the pump, tubing and reagent, then send a new setpoint.");
    }

    if (testDir) {
      // manual pump test running: leave the pumps alone until it ends
    } else if (!PUMPS_ENABLED || isnan(setpoint) || fault || stuck) {
      pumpsOff();
      dosingDir = 0;
    } else if (!pumpOn && (!dosedBefore || now - doseStart >= PULSE_MS + WAIT_MS)) {  // pump off, wait over
      control(constrain(setpoint, SET_MIN, SET_MAX));
    }
  }

#if DEBUG
  if (now - lastPrint >= 1000) {
    lastPrint = now;
    Serial.print("Voltage:"); Serial.print(volts, 3);
    Serial.print(",pH:");     Serial.print(pH, 2);
    Serial.print(",Set:");    Serial.print(setpoint, 1);
    Serial.print(",Pump:");   Serial.println(pumpOn ? dosingDir : 0);  // 1 acid, -1 alkali, 0 off
    if (fault) Serial.println("pH sensor fault: pumps OFF");
    if (stuck) Serial.println("STUCK: pH not moving towards the setpoint, pumps OFF (send a new setpoint to clear)");
  }
#endif

  return fault ? NAN : pH;
}

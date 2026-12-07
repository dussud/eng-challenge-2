/*
  Thermistor logger - ENGF0001 Challenge 2, Group 13 (heating subsystem)
  Board: Arduino Nano ESP32. Tools > Pin numbering: "By Arduino pin" (the default).

  Logs the thermistor as CSV so we can compare it with a reference thermometer and build a
  filter or a calibration model. Wiring and heater PWM match the heating team's test board;
  the divider maths and limits match controller/Heating.cpp, so temp_c is exactly what the
  controller would see before any filtering.

  WIRING (heating team's test board)
    3V3 -- 10k NTC thermistor -- A5 -- 10k fixed resistor -- GND     (3V3, NOT 5V)
    D6  -> heater MOSFET gate. Heater on the 12 V supply, GND shared with the board.
  Different board? Change HEATER_PIN, and set NTC_ON_TOP to false if the thermistor is the
  part between A5 and GND. Quick check: hold the thermistor in your fingers. With NTC_ON_TOP
  true, mv should go UP and temp_c should go up. If temp_c goes down, flip NTC_ON_TOP.

  SERIAL MONITOR: 115200 baud. Type a command and press Enter.
    r 31.2     the reference thermometer reads 31.2 C (type this every time you read it)
    h 30       heater at a fixed 30 % power (0-62.5), no feedback. For step responses.
    s 30       heater on/off around 30 C (+-0.5 C), the same as the controller (25-35 C)
    off        heater off
    p 500      one row every 500 ms (50-10000)
    quiet on   pause the heater while the ADC samples (quiet off to undo)
    hdr        print the CSV header again
    ?          help
  The heater switches off by itself above 40 C and whenever the sensor reading is out of range.

  OUTPUT: one CSV row per period. Lines starting with # are messages, not data.
    time_s       seconds since the board started
    raw          mean raw ADC count (0-4095) over a burst of 32 samples taken within ~2 ms
    mv           mean calibrated millivolts (analogReadMilliVolts) over the same burst
    mv_sd        standard deviation of the burst: the fast noise
    mv_min/max   smallest and largest sample in the burst
    r_ohm        thermistor resistance worked out from mv
    temp_c       temperature from the beta equation, unfiltered
    heater_pct   heater power at the time of the row
    mode         off / fixed / setpoint
    set_c        setpoint in setpoint mode, blank otherwise
    quiet        1 if the heater was paused during the burst
    ref_c        last reference temperature typed with r, blank until the first one
    ref_new      1 on the first row after an r command, otherwise 0

  To save the output to a file, close the Serial Monitor and run log_thermistor.py (same folder),
  or copy everything out of the Serial Monitor into a .csv file.
*/

#include <Arduino.h>

// Pins
const uint8_t THERMISTOR_PIN = A5, HEATER_PIN = D6;  // test board; D9 on the full controller

// Thermistor model (same values as the controller)
const bool NTC_ON_TOP = true;             // true: NTC between 3V3 and A5 (warmer = higher voltage)
const float R_FIXED = 10000;              // fixed resistor
const float R0 = 10000, T0_C = 25;        // NTC resistance at T0
const float BETA = 4220;
const float VSUPPLY_MV = 3300;            // CHECK: measure the 3V3 pin with a multimeter
const float FAULT_LOW_MV = 100, FAULT_HIGH_MV = 3000;  // outside this = shorted or unplugged

// Heater
const float CUTOFF_C = 40;
const float HYSTERESIS_C = 0.5;
const float SET_MIN_C = 25, SET_MAX_C = 35;
const float MAX_PCT = 62.5;               // 12 V on 3 ohm is 48 W; 62.5 % (duty 639) = 30 W
const uint32_t HEATER_FREQ_HZ = 20000;    // as on the test board
const uint8_t HEATER_BITS = 10;
const uint8_t HEATER_CHANNEL = 2;         // older board package only

const uint8_t BURST = 32;                 // ADC samples per row
const unsigned long CONTROL_MS = 100;     // heater control period, as in the controller

enum Mode { MODE_OFF, MODE_FIXED, MODE_SETPOINT };
Mode mode = MODE_OFF;
float fixedPct = 0;
float setpointC = NAN;
bool setpointHeaterOn = false;
float heaterPct = 0;                      // power actually applied now
bool quiet = false;
bool faultReported = false;

float refC = NAN;
bool refNew = false;

unsigned long periodMs = 500;
unsigned long lastRowMs = 0, lastControlMs = 0;

// ---------------------------------------------------------------------------------------

void writeHeaterPct(float pct) {
  uint32_t duty = (uint32_t)(pct / 100.0f * ((1 << HEATER_BITS) - 1) + 0.5f);  // 62.5 % = 639
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(HEATER_PIN, duty);
#else
  ledcWrite(HEATER_CHANNEL, duty);
#endif
}

bool mvInRange(float mv) { return mv >= FAULT_LOW_MV && mv <= FAULT_HIGH_MV; }

float resistanceFromMv(float mv) {
  if (!mvInRange(mv)) return NAN;
  return NTC_ON_TOP ? R_FIXED * (VSUPPLY_MV - mv) / mv    // 3V3 - NTC - A5 - R_FIXED - GND
                    : R_FIXED * mv / (VSUPPLY_MV - mv);   // 3V3 - R_FIXED - A5 - NTC - GND
}

float tempFromMv(float mv) {
  float r = resistanceFromMv(mv);
  if (isnan(r)) return NAN;
  float t0K = T0_C + 273.15f;
  return t0K * BETA / (BETA + t0K * logf(r / R0)) - 273.15f;
}

const char *modeName() {
  switch (mode) {
    case MODE_FIXED:    return "fixed";
    case MODE_SETPOINT: return "setpoint";
    default:            return "off";
  }
}

// Prints a value then a comma; NAN prints as an empty field
void field(float v, uint8_t decimals) {
  if (!isnan(v)) Serial.print(v, decimals);
  Serial.print(',');
}

void printHeader() {
  Serial.println("time_s,raw,mv,mv_sd,mv_min,mv_max,r_ohm,temp_c,heater_pct,mode,set_c,quiet,ref_c,ref_new");
}

void printHelp() {
  Serial.println("# THERMISTOR LOGGER  (A5 thermistor, D6 heater)");
  Serial.println("# r 31.2  reference thermometer reading  | h 30  fixed heater % (0-62.5)");
  Serial.println("# s 30    on/off around 30 C (25-35)       | off   heater off");
  Serial.println("# p 500   row period in ms (50-10000)      | quiet on/off  pause heater while sampling");
  Serial.println("# hdr     print the CSV header             | ?     this help");
  Serial.print("# settings: VSUPPLY_MV="); Serial.print(VSUPPLY_MV, 0);
  Serial.print(" R_FIXED="); Serial.print(R_FIXED, 0);
  Serial.print(" R0="); Serial.print(R0, 0);
  Serial.print(" NTC_ON_TOP="); Serial.print(NTC_ON_TOP ? 1 : 0);
  Serial.print(" BETA="); Serial.print(BETA, 0);
  Serial.print(" BURST="); Serial.print(BURST);
  Serial.print(" period_ms="); Serial.println(periodMs);
}

// ---------------------------------------------------------------------------------------
// Heater control every 100 ms, with an 8-sample average like the controller

void controlTick() {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 8; i++) sum += analogReadMilliVolts(THERMISTOR_PIN);
  float t = tempFromMv(sum / 8.0f);

  float pct = 0;
  if (isnan(t)) {
    if (!faultReported) Serial.println("# sensor fault (reading out of range): heater off");
    faultReported = true;
  } else {
    faultReported = false;
    if (t > CUTOFF_C && mode != MODE_OFF) {
      mode = MODE_OFF;
      Serial.println("# CUTOFF: above 40 C, heater off. Send h or s to start again.");
    }
    if (mode == MODE_FIXED) {
      pct = fixedPct;
    } else if (mode == MODE_SETPOINT) {
      if (t < setpointC - HYSTERESIS_C) setpointHeaterOn = true;
      if (t > setpointC + HYSTERESIS_C) setpointHeaterOn = false;
      pct = setpointHeaterOn ? MAX_PCT : 0;
    }
  }
  heaterPct = pct;
  writeHeaterPct(pct);
}

// ---------------------------------------------------------------------------------------
// One CSV row: a burst of BURST samples, summarised

void logRow() {
  bool paused = quiet && heaterPct > 0;
  if (paused) {
    writeHeaterPct(0);
    delayMicroseconds(1000);  // let the MOSFET switch off and the line settle
  }

  uint32_t rawSum = 0;
  float mvSum = 0, mvSqSum = 0, mvMin = 1e9, mvMax = -1e9;
  for (uint8_t i = 0; i < BURST; i++) {
    rawSum += analogRead(THERMISTOR_PIN);
    float mv = analogReadMilliVolts(THERMISTOR_PIN);
    mvSum += mv;
    mvSqSum += mv * mv;
    if (mv < mvMin) mvMin = mv;
    if (mv > mvMax) mvMax = mv;
  }

  if (paused) writeHeaterPct(heaterPct);

  float mvMean = mvSum / BURST;
  float variance = mvSqSum / BURST - mvMean * mvMean;
  float mvSd = variance > 0 ? sqrtf(variance) : 0;

  Serial.print(millis() / 1000.0, 3); Serial.print(',');
  field((float)rawSum / BURST, 1);
  field(mvMean, 1);
  field(mvSd, 2);
  field(mvMin, 0);
  field(mvMax, 0);
  field(resistanceFromMv(mvMean), 0);
  field(tempFromMv(mvMean), 3);
  field(heaterPct, 1);
  Serial.print(modeName()); Serial.print(',');
  field(mode == MODE_SETPOINT ? setpointC : NAN, 1);
  Serial.print(paused ? 1 : 0); Serial.print(',');
  field(refC, 2);
  Serial.println(refNew ? 1 : 0);
  refNew = false;
}

// ---------------------------------------------------------------------------------------
// Commands from the Serial Monitor, one per line

void command(char *line) {
  char *word = strtok(line, " ");
  char *arg = strtok(NULL, " ");
  if (!word) return;

  char *end = NULL;
  float value = arg ? strtof(arg, &end) : NAN;
  bool hasNumber = arg && end != arg;

  if (strcasecmp(word, "r") == 0 && hasNumber) {
    refC = value;
    refNew = true;
    Serial.print("# reference "); Serial.print(refC, 2);
    Serial.print(" C at t="); Serial.println(millis() / 1000.0, 1);
  } else if (strcasecmp(word, "h") == 0 && hasNumber) {
    fixedPct = constrain(value, 0, MAX_PCT);
    mode = fixedPct > 0 ? MODE_FIXED : MODE_OFF;
    Serial.print("# heater fixed at "); Serial.print(fixedPct, 1); Serial.println(" %");
  } else if (strcasecmp(word, "s") == 0 && hasNumber) {
    setpointC = constrain(value, SET_MIN_C, SET_MAX_C);
    setpointHeaterOn = false;
    mode = MODE_SETPOINT;
    Serial.print("# setpoint "); Serial.print(setpointC, 1); Serial.println(" C (on/off +-0.5 C)");
  } else if (strcasecmp(word, "off") == 0 || strcasecmp(word, "x") == 0) {
    mode = MODE_OFF;
    Serial.println("# heater off");
  } else if (strcasecmp(word, "p") == 0 && hasNumber) {
    periodMs = constrain((unsigned long)value, 50UL, 10000UL);
    Serial.print("# period "); Serial.print(periodMs); Serial.println(" ms");
  } else if (strcasecmp(word, "quiet") == 0 && arg) {
    quiet = strcasecmp(arg, "on") == 0;
    Serial.println(quiet ? "# quiet on: heater paused while sampling" : "# quiet off");
  } else if (strcasecmp(word, "hdr") == 0) {
    printHeader();
  } else if (strcmp(word, "?") == 0) {
    printHelp();
  } else {
    Serial.println("# not understood, type ? for help");
  }
  controlTick();  // apply heater changes straight away
}

void readCommands() {
  static char buffer[32];
  static uint8_t len = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      buffer[len] = '\0';
      if (len > 0) command(buffer);
      len = 0;
    } else if (len < sizeof(buffer) - 1) {
      buffer[len++] = c;
    }
  }
}

// ---------------------------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  while (!Serial && millis() < 3000) {}  // wait briefly for the Serial Monitor (USB)

  pinMode(THERMISTOR_PIN, INPUT);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(HEATER_PIN, HEATER_FREQ_HZ, HEATER_BITS);
#else
  ledcSetup(HEATER_CHANNEL, HEATER_FREQ_HZ, HEATER_BITS);
  ledcAttachPin(HEATER_PIN, HEATER_CHANNEL);
#endif
  writeHeaterPct(0);

  printHelp();
  printHeader();
}

void loop() {
  readCommands();

  if (millis() - lastControlMs >= CONTROL_MS) {
    lastControlMs = millis();
    controlTick();
  }

  if (millis() - lastRowMs >= periodMs) {
    lastRowMs = millis();
    logRow();
  }
}

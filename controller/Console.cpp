// USB Serial Monitor console: change setpoints with single keys, status line every second.
// See Console.h for the keys.

#include <Arduino.h>
#include "Console.h"
#include "UARTLink.h"
#include "PH.h"

static const unsigned long STATUS_INTERVAL_MS = 1000;

struct Knob {
  const char *name;   // link name: TEMP / PH / STIR
  const char *word;   // what you type for an exact value: "temp 32"
  char up, down;      // hotkeys
  float step, min, max;
  float start;        // first value when nudging from "no setpoint"
};

// Ranges match the clamps inside each subsystem (stirring treats 0 as stop)
static const Knob knobs[] = {
  {"TEMP", "temp", 'q', 'a', 0.5, 25,  35,   30},
  {"PH",   "ph",   'w', 's', 0.1, 3,   7,    5},
  {"STIR", "rpm",  'e', 'd', 50,  0,   1000, 500},  // 0 = stop; 1-299 runs at 300
};
static const uint8_t KNOB_COUNT = sizeof(knobs) / sizeof(knobs[0]);

static float lastTemp = NAN, lastPH = NAN, lastRpm = NAN;
static unsigned long lastStatusMs = 0;

static void printValue(float v, uint8_t decimals) {
  if (isnan(v)) Serial.print("--");
  else Serial.print(v, decimals);
}

// e.g. TEMP set 30.0 now 24.3 C | PH set 5.00 now 6.85 | RPM set -- now 0
static void printStatus() {
  Serial.print("TEMP set "); printValue(getSetpoint("TEMP"), 1);
  Serial.print(" now ");     printValue(lastTemp, 1);
  Serial.print(" C | PH set "); printValue(getSetpoint("PH"), 2);
  Serial.print(" now ");      printValue(lastPH, 2);
  Serial.print(" | RPM set "); printValue(getSetpoint("STIR"), 0);
  Serial.print(" now ");       printValue(lastRpm, 0);
  Serial.println();
  lastStatusMs = millis();
}

static void printHelp() {
  Serial.println("keys: q/a temp +-0.5 C | w/s pH +-0.1 | e/d rpm +-50 | x stop all | ? help");
  Serial.println("pump test: 1 = run pump 1 (alkali, D5) for 3 s, 2 = run pump 2 (acid, D6) for 3 s");
  Serial.println("exact value: type  temp 32  /  ph 5.5  /  rpm 800  then Enter");
  Serial.println("'--' = no setpoint yet (that subsystem stays off) or no reading");
}

static void apply(const Knob &k, float value) {
  setSetpoint(k.name, constrain(value, k.min, k.max));
  printStatus();
}

// Returns true if c was a hotkey
static bool hotkey(char c) {
  for (uint8_t i = 0; i < KNOB_COUNT; i++) {
    const Knob &k = knobs[i];
    if (c != k.up && c != k.down) continue;
    float current = getSetpoint(k.name);
    float step = (c == k.up) ? k.step : -k.step;
    apply(k, isnan(current) ? k.start : current + step);
    return true;
  }
  if (c == 'x') {
    for (uint8_t i = 0; i < KNOB_COUNT; i++) setSetpoint(knobs[i].name, NAN);
    Serial.println("STOP: all setpoints cleared");
    printStatus();
    return true;
  }
  if (c == '1' || c == '2') {
    int n = c - '0';
    if (phTestPump(n)) {
      Serial.print("PUMP TEST: pump "); Serial.print(n);
      Serial.println(n == 1 ? " (alkali, D5) on for 3 s" : " (acid, D6) on for 3 s");
    } else {
      Serial.println("PUMP TEST: pH is switched off (PH_ENABLED)");
    }
    return true;
  }
  if (c == '?') {
    printHelp();
    return true;
  }
  return false;
}

// "<word> <value>", e.g. "temp 32"
static void command(char *line) {
  char *name = strtok(line, " ");
  char *valueStr = strtok(NULL, " ");
  if (!name || !valueStr) {
    Serial.println("? not understood. Example: temp 32");
    return;
  }
  char *end;
  float value = strtod(valueStr, &end);
  if (end == valueStr) {
    Serial.println("? bad number");
    return;
  }
  for (uint8_t i = 0; i < KNOB_COUNT; i++) {
    if (strcasecmp(name, knobs[i].word) == 0) {
      apply(knobs[i], value);
      return;
    }
  }
  Serial.println("? unknown name (temp / ph / rpm)");
}

void consoleUpdate(float temp, float pH, float rpm) {
  static char buffer[32];
  static uint8_t len = 0;

  lastTemp = temp;
  lastPH = pH;
  lastRpm = rpm;

  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r' || (c == ' ' && len == 0)) continue;

    if (c == '\n') {
      buffer[len] = '\0';
      if (len > 0) command(buffer);
      len = 0;
    } else if (len == 0 && hotkey(c)) {
      // handled; hotkeys only count at the start of a line, so "temp 32" can be typed
    } else if (len < sizeof(buffer) - 1) {
      buffer[len++] = c;
    }
  }

  if (millis() - lastStatusMs >= STATUS_INTERVAL_MS) printStatus();
}

void consoleSetup() {
  printHelp();
}

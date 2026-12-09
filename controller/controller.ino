#include "UARTLink.h"
#include "Console.h"
#include "Stirring.h"
#include "Heating.h"
#include "PH.h"
#include "Pins.h"

// Pins: see Pins.h. D0 / D1 are the UART link to the gateway.

// Which subsystems run. A subsystem that is switched off never starts: its output pins are
// held LOW and it sends no readings. Turn one off when it isn't wired to this board.
const bool STIRRING_ENABLED = true;
const bool HEATING_ENABLED  = true;
const bool PH_ENABLED       = true;

const unsigned long REPORT_INTERVAL_MS = 2000;
unsigned long lastReportMs = 0;

float stirReading = NAN;
float tempReading = NAN;
float phReading = NAN;

// Actuator outputs, averaged over each report period and sent with the readings (for the
// anomaly-detection recordings). Each is a sum of (output x seconds); divided by the period.
float heatSum = 0, motorSum = 0, acidSum = 0, baseSum = 0, periodSum = 0;
unsigned long lastAverageUs = 0;

void averageActuators() {
  unsigned long now = micros();
  float dt = (now - lastAverageUs) * 1e-6;
  lastAverageUs = now;
  periodSum += dt;
  if (HEATING_ENABLED)  heatSum  += heatingHeaterDuty() * dt;
  if (STIRRING_ENABLED) motorSum += stirringMotorDuty() * dt;
  if (PH_ENABLED) {
    int pump = phPumpState();
    if (pump > 0) acidSum += dt;
    if (pump < 0) baseSum += dt;
  }
}

void sendActuators() {
  if (periodSum <= 0) return;
  if (HEATING_ENABLED)  sendReading("HEAT",  100 * heatSum / periodSum);
  if (STIRRING_ENABLED) sendReading("MOTOR", 100 * motorSum / periodSum);
  if (PH_ENABLED) {
    sendReading("ACID", 100 * acidSum / periodSum);
    sendReading("BASE", 100 * baseSum / periodSum);
  }
  heatSum = motorSum = acidSum = baseSum = periodSum = 0;
}

// Which part of loop() is running, kept in memory that survives a crash reset, so after a
// CRASH the board can say where it was. (A crash inside an interrupt shows whichever step
// the interrupt happened to land in.)
RTC_NOINIT_ATTR uint32_t loopStep;
const char *const STEP_NAMES[] = {"?", "link", "stirring", "heating", "pH", "console", "reporting"};

// Keeps the outputs of a switched-off subsystem off
void holdLow(uint8_t pin) {
  pinMode(pin, OUTPUT);
  digitalWrite(pin, LOW);
}

// Why the board last restarted. A brownout means the supply voltage dipped, usually because a
// motor or pump on the same supply started; a crash or watchdog means a bug in the code.
void printResetReason() {
  Serial.print("Reset reason: ");
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  Serial.println("power on (plugged in)"); break;
    case ESP_RST_SW:       Serial.println("software restart (e.g. after an upload)"); break;
    case ESP_RST_EXT:      Serial.println("reset button"); break;
    case ESP_RST_BROWNOUT: Serial.println("BROWNOUT: the supply voltage dipped. Is the motor or a pump "
                                          "powered from the board's USB 5 V?"); break;
    case ESP_RST_PANIC:
      Serial.print("CRASH (panic) in the code, during: ");
      Serial.println(loopStep < 7 ? STEP_NAMES[loopStep] : "?");
      break;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      Serial.println("WATCHDOG: the code got stuck"); break;
    default:               Serial.print("other (code "); Serial.print((int)esp_reset_reason()); Serial.println(")"); break;
  }
}

void setup() {
  // Outputs off first, so nothing twitches while we wait for the laptop
  holdLow(STIR_MOTOR_PIN); holdLow(HEATER_PIN); holdLow(ALKALI_PUMP_PIN); holdLow(ACID_PUMP_PIN);
  holdLow(UNUSED_OLD_PUMP_PIN);

  Serial.begin(115200);  // USB, for the Serial Monitor / tools/console.ps1
  unsigned long t0 = millis();
  while (!Serial && millis() - t0 < 3000) {}  // give the laptop 3 s to (re)open the port
  printResetReason();
  loopStep = 0;

  UARTLinkBegin();

  // Subsystem setup calls go here
  if (STIRRING_ENABLED) stirringSetup(); else holdLow(STIR_MOTOR_PIN);
  if (HEATING_ENABLED)  heatingSetup();  else holdLow(HEATER_PIN);
  if (PH_ENABLED)       phSetup();       else { holdLow(ALKALI_PUMP_PIN); holdLow(ACID_PUMP_PIN); }

  Serial.print("Controller ready. Running:");
  if (STIRRING_ENABLED) Serial.print(" stirring");
  if (HEATING_ENABLED)  Serial.print(" heating");
  if (PH_ENABLED)       Serial.print(" pH");
  Serial.println();

  consoleSetup();        // keyboard setpoints over USB (see Console.h)
  lastAverageUs = micros();  // start the first actuator-average period now
}

void loop() {
  loopStep = 1; UARTLinkCheckIncoming();

  loopStep = 2; if (STIRRING_ENABLED) stirReading = stirringUpdate(getSetpoint("STIR"));
  loopStep = 3; if (HEATING_ENABLED)  tempReading = heatingUpdate(getSetpoint("TEMP"));
  loopStep = 4; if (PH_ENABLED)       phReading   = phUpdate(getSetpoint("PH"));

  averageActuators();
  loopStep = 5; consoleUpdate(tempReading, phReading, stirReading);

  loopStep = 6;
  if (millis() - lastReportMs >= REPORT_INTERVAL_MS) {
    lastReportMs = millis();
    if (!isnan(stirReading)) sendReading("STIR", (int)round(stirReading));
    if (!isnan(tempReading)) sendReading("TEMP", tempReading);
    if (!isnan(phReading)) sendReading("PH", phReading);
    sendActuators();
  }
}

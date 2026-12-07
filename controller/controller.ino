#include "UARTLink.h"
#include "Console.h"
#include "Stirring.h"
#include "Heating.h"
#include "PH.h"

// Pins (Arduino Nano ESP32, "By Arduino pin" numbering)
//   D0 / D1  UART link to the gateway
//   D2       stirring Hall sensor        D10  stirring motor MOSFET (20 kHz PWM)
//   A5       thermistor                  D9   heater MOSFET (12 V heater)
//   A0       pH probe Po                 D5   pump 1 (acid)   D6  pump 2 (alkali)

// Which subsystems run. A subsystem that is switched off never starts: its output pins are
// held LOW and it sends no readings. Turn one off when it isn't wired to this board.
const bool STIRRING_ENABLED = true;
const bool HEATING_ENABLED  = false;  // heating is still on its own test board
const bool PH_ENABLED       = true;

const unsigned long REPORT_INTERVAL_MS = 2000;
unsigned long lastReportMs = 0;

float stirReading = NAN;
float tempReading = NAN;
float phReading = NAN;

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
  holdLow(D10); holdLow(D9); holdLow(D5); holdLow(D6);

  Serial.begin(115200);  // USB, for the Serial Monitor / tools/console.ps1
  unsigned long t0 = millis();
  while (!Serial && millis() - t0 < 3000) {}  // give the laptop 3 s to (re)open the port
  printResetReason();
  loopStep = 0;

  UARTLinkBegin();

  // Subsystem setup calls go here
  if (STIRRING_ENABLED) stirringSetup(); else holdLow(D10);
  if (HEATING_ENABLED)  heatingSetup();  else holdLow(D9);
  if (PH_ENABLED)       phSetup();       else { holdLow(D5); holdLow(D6); }

  Serial.print("Controller ready. Running:");
  if (STIRRING_ENABLED) Serial.print(" stirring");
  if (HEATING_ENABLED)  Serial.print(" heating");
  if (PH_ENABLED)       Serial.print(" pH");
  Serial.println();

  consoleSetup();        // keyboard setpoints over USB (see Console.h)
}

void loop() {
  loopStep = 1; UARTLinkCheckIncoming();

  loopStep = 2; if (STIRRING_ENABLED) stirReading = stirringUpdate(getSetpoint("STIR"));
  loopStep = 3; if (HEATING_ENABLED)  tempReading = heatingUpdate(getSetpoint("TEMP"));
  loopStep = 4; if (PH_ENABLED)       phReading   = phUpdate(getSetpoint("PH"));

  loopStep = 5; consoleUpdate(tempReading, phReading, stirReading);

  loopStep = 6;
  if (millis() - lastReportMs >= REPORT_INTERVAL_MS) {
    lastReportMs = millis();
    if (!isnan(stirReading)) sendReading("STIR", (int)round(stirReading));
    if (!isnan(tempReading)) sendReading("TEMP", tempReading);
    if (!isnan(phReading)) sendReading("PH", phReading);
  }
}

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

// Keeps the outputs of a switched-off subsystem off
void holdLow(uint8_t pin) {
  pinMode(pin, OUTPUT);
  digitalWrite(pin, LOW);
}

void setup() {
  Serial.begin(115200);  // USB, for the Serial Monitor / tools/console.ps1
  unsigned long t0 = millis();
  while (!Serial && millis() - t0 < 2000) {}  // give the laptop 2 s to open the port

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
  UARTLinkCheckIncoming();

  if (STIRRING_ENABLED) stirReading = stirringUpdate(getSetpoint("STIR"));
  if (HEATING_ENABLED)  tempReading = heatingUpdate(getSetpoint("TEMP"));
  if (PH_ENABLED)       phReading   = phUpdate(getSetpoint("PH"));

  consoleUpdate(tempReading, phReading, stirReading);

  if (millis() - lastReportMs >= REPORT_INTERVAL_MS) {
    lastReportMs = millis();
    if (!isnan(stirReading)) sendReading("STIR", (int)round(stirReading));
    if (!isnan(tempReading)) sendReading("TEMP", tempReading);
    if (!isnan(phReading)) sendReading("PH", phReading);
  }
}

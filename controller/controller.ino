#include "UARTLink.h"
#include "Console.h"
#include "Stirring.h"
#include "Heating.h"
#include "PH.h"

// Pins (Arduino Nano ESP32, "By Arduino pin" numbering)
//   D0 / D1  UART link to the gateway
//   D2       stirring Hall sensor        D10  stirring motor MOSFET (20 kHz PWM)
//   A5       thermistor divider (3V3)    D9   heater MOSFET (12 V heater)
//   A0       pH probe Po                 D5   pump 1 (acid)   D6  pump 2 (alkali)

const unsigned long REPORT_INTERVAL_MS = 2000;
unsigned long lastReportMs = 0;

float stirReading = NAN;
float tempReading = NAN;
float phReading = NAN;

void setup() {
  Serial.begin(115200);  // USB, for the Serial Monitor
  UARTLinkBegin();

  // Subsystem setup calls go here
  stirringSetup();
  heatingSetup();
  phSetup();

  consoleSetup();        // keyboard setpoints over USB (see Console.h)
}

void loop() {
  UARTLinkCheckIncoming();

  stirReading = stirringUpdate(getSetpoint("STIR"));
  tempReading = heatingUpdate(getSetpoint("TEMP"));
  phReading = phUpdate(getSetpoint("PH"));

  consoleUpdate(tempReading, phReading, stirReading);

  if (millis() - lastReportMs >= REPORT_INTERVAL_MS) {
    lastReportMs = millis();
    if (!isnan(stirReading)) sendReading("STIR", (int)round(stirReading));
    if (!isnan(tempReading)) sendReading("TEMP", tempReading);
    if (!isnan(phReading)) sendReading("PH", phReading);
  }
}

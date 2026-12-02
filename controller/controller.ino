#include "UARTLink.h"
#include "Stirring.h"
#include "PH.h"

const unsigned long REPORT_INTERVAL_MS = 2000;
unsigned long lastReportMs = 0;

float stirReading = NAN;
float phReading = NAN;

void setup() {
  Serial.begin(115200);  // USB, for the Serial Monitor
  UARTLinkBegin();

  // Subsystem setup calls go here
  stirringSetup();
  phSetup();
}

void loop() {
  UARTLinkCheckIncoming();

  stirReading = stirringUpdate(getSetpoint("STIR"));
  phReading = phUpdate(getSetpoint("PH"));

  if (millis() - lastReportMs >= REPORT_INTERVAL_MS) {
    lastReportMs = millis();
    if (!isnan(stirReading)) sendReading("STIR", (int)round(stirReading));
    if (!isnan(phReading)) sendReading("PH", phReading);
  }
}

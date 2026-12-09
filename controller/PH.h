#ifndef PH_H
#define PH_H

void phSetup();
float phUpdate(float setpoint);
int phPumpState();   // pump running right now: +1 acid, -1 alkali, 0 none (for logging)

// Circuit test: runs pump 1 (alkali, D5) or pump 2 (acid, D6) for PUMP_TEST_MS, whatever the
// pH reading. Returns false if pH is switched off. Normal dosing resumes after the usual wait.
bool phTestPump(int pumpNumber);

#endif

#ifndef PH_H
#define PH_H

void phSetup();
float phUpdate(float setpoint);
int phPumpState();   // pump running right now: +1 acid, -1 alkali, 0 none (for logging)

// Circuit test: runs 1 = alkali pump (pH 10, D5) or 2 = acid pump (pH 4, D4) for PUMP_TEST_MS, whatever the
// pH reading. Returns false if pH is switched off. Normal dosing resumes after the usual wait.
bool phTestPump(int pumpNumber);

#endif

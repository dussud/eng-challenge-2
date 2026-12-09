#ifndef PH_H
#define PH_H

void phSetup();
float phUpdate(float setpoint);
int phPumpState();   // pump running right now: +1 acid, -1 alkali, 0 none (for logging)

#endif

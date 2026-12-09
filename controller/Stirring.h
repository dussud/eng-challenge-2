#ifndef STIRRING_H
#define STIRRING_H

void stirringSetup();
float stirringUpdate(float setpoint);
float stirringMotorDuty();   // motor PWM right now, 0-1 (for logging)

#endif

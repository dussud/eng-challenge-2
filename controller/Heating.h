#ifndef HEATING_H
#define HEATING_H

void heatingSetup();
float heatingUpdate(float setpoint);  // returns temperature in °C, NAN if the thermistor is faulty
float heatingHeaterDuty();             // heater PWM right now, 0-1 (for logging)

#endif

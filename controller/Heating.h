#ifndef HEATING_H
#define HEATING_H

void heatingSetup();
float heatingUpdate(float setpoint);  // returns temperature in °C, NAN if the thermistor is faulty

#endif

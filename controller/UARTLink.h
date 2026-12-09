#ifndef UART_LINK_H
#define UART_LINK_H

#include <Arduino.h>

// ---------------------------------------------------------------------------
// Controller <-> gateway link protocol (one message per line, 9600 baud)
//
//   controller -> gateway   NAME:value          reading, e.g. "TEMP:23.50"
//   controller -> gateway   READY               sent at boot, asks for all setpoints
//   controller -> gateway   ACK:NAME:value      confirms a setpoint was applied
//   gateway -> controller   SET:NAME:value      new setpoint, e.g. "SET:TEMP:30.00"
//
// Readings: TEMP / PH / STIR, plus the actuator outputs averaged over the last report period,
// in % of full power: HEAT (heater), MOTOR (stirrer), ACID and BASE (pumps, % of time on).
// Setpoints: TEMP / PH / STIR.
// ---------------------------------------------------------------------------

// Call once in setup(), after Serial.begin().
void UARTLinkBegin();

// Call every loop(): reads setpoints sent by the gateway.
void UARTLinkCheckIncoming();

// Send one reading to the gateway as "NAME:value\n".
void sendReading(const char *name, int value);
void sendReading(const char *name, long value);
void sendReading(const char *name, unsigned long value);
void sendReading(const char *name, float value);

// Latest setpoint received for NAME ("TEMP", "PH" or "STIR").
// Returns NAN until the first setpoint arrives; check with isnan().
float getSetpoint(const char *name);

// Overrides a setpoint locally (used by the USB console for testing). NAN clears it.
// The dashboard's next SET for that name replaces it again.
void setSetpoint(const char *name, float value);

#endif

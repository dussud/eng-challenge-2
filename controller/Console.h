#ifndef CONSOLE_H
#define CONSOLE_H

// USB Serial Monitor console for testing without the dashboard (115200 baud).
// Single keys act straight away in arduino-cli monitor; in the Arduino IDE
// Serial Monitor type the key and press Enter.
//
//   q / a   temperature setpoint +0.5 / -0.5 °C
//   w / s   pH setpoint          +0.1 / -0.1
//   e / d   stirring setpoint    +50  / -50 RPM
//   x       stop everything (clears all setpoints: heater off, pumps off, motor off)
//   1 / 2   circuit test: run the alkali pump (pH 10, D5) / acid pump (pH 4, D4) for 3 s
//   ?       help
//
// Or type an exact value and press Enter:  temp 32   ph 5.5   rpm 800
//
// A status line with every setpoint and reading is printed every second.
// Setpoints changed here only live on the controller; the dashboard's next change overrides them.

void consoleSetup();
void consoleUpdate(float temp, float pH, float rpm);  // call every loop() with the latest readings

#endif

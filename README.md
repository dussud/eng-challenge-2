# ENGF0001 Challenge 2: Bioreactor (Team 13)

All the code for the bioreactor lives here:

```
eng-challenge-2/
├── controller/         Arduino Nano ESP32 #1: runs the subsystems (stirring, heating, pH)
├── gateway/            Gateway board (LilyGO ESP32 for now, later Nano ESP32 #2): bridges the controller to MQTT over Wi-Fi
├── nodered/            Node-RED dashboard flow (setpoints + live readings)
└── tests/              Standalone test sketches (e.g. stirring PI controller on its own)
```

```
 subsystems ──► controller ──UART──► gateway ──Wi-Fi/MQTT──► broker ──► Node-RED dashboard
                    ▲                   │                                     │
                    └──── setpoints ────┴────────────── setpoints ◄───────────┘
```

The controller is an Arduino Nano ESP32. The gateway is a LilyGO ESP32 board for now, because the second Nano is on the temperature test rig; `GATEWAY_IS_LILYGO` at the top of `gateway/gateway.ino` switches it back to a Nano. The controller does all the control and has no Wi-Fi code; the gateway only translates between the UART link and MQTT.

## Getting started

Each sketch folder must keep the same name as its `.ino` (Arduino IDE).

| Sketch | Board (Arduino IDE) | Libraries |
|---|---|---|
| `controller/controller.ino` | Arduino Nano ESP32 | none |
| `gateway/gateway.ino` | your LilyGO model (needs the Espressif "esp32" board package), or Arduino Nano ESP32 | PicoMQTT |

The controller uses the Arduino Nano ESP32 board package with the default **"Pin numbering: By Arduino pin"** setting, so always write its pins as `D2`, `A0`, etc. The LilyGO uses plain GPIO numbers (`12`, `13`).

### Flashing and changing setpoints from PowerShell

Needs the Arduino IDE 2 with "Arduino ESP32 Boards" installed; the scripts use the arduino-cli that comes with it. From the repo folder, with the Serial Monitor closed:

```powershell
.\tools\flash.ps1 -Console
```

This compiles `controller/`, uploads it to the Nano ESP32 it finds over USB, and opens the setpoint console. Keys act straight away, with no Enter:

| Key | Action |
|---|---|
| Up / Down | pH setpoint +0.1 / −0.1 |
| Right / Left | stirring setpoint +50 / −50 RPM |
| `q` / `a` | temperature setpoint +0.5 / −0.5 °C |
| `p` / `r` / `t` | type an exact pH / RPM / temperature (`0` RPM stops the motor) |
| `x` | stop everything |
| Esc | quit the console (the board keeps its setpoints) |

The bottom line shows the setpoints and readings, updated every second. If the board restarts (or the cable is pulled), the console waits and reconnects by itself, and the board prints why it restarted, e.g. `Reset reason: BROWNOUT`. A restart clears every setpoint. To reconnect later without flashing, run `.\tools\console.ps1`. Both scripts take `-Port COM5` when more than one board is plugged in, and `flash.ps1 -Sketch gateway` flashes another sketch folder.

All controller pins are in `controller/Pins.h`. Switch subsystems on or off with `STIRRING_ENABLED`, `HEATING_ENABLED` and `PH_ENABLED` at the top of `controller/controller.ino`. A switched-off subsystem keeps its output pins low.

### Secrets (gateway only)

Wi-Fi and MQTT credentials go in `gateway/arduino_secrets.h`. Copy the `gateway/arduino_secrets.example.h` file, fill in your credentials and rename it. (don't commit it pls)

### Gateway on the LilyGO T-Display v1.1

The T-Display v1.1 is a plain ESP32 (not an S3), so it needs Espressif's board package, installed once: in the Arduino IDE, add `https://espressif.github.io/arduino-esp32/package_esp32_index.json` under File → Preferences → Additional boards manager URLs, then install **esp32 by Espressif Systems** from the Boards Manager. Then, with `gateway/arduino_secrets.h` filled in:

```powershell
.\tools\flash.ps1 -Sketch gateway -Monitor
```

`flash.ps1` builds it as "ESP32 Dev Module" and picks the serial port that isn't the Nano. `-Monitor` shows the gateway's USB output afterwards (Esc to quit).

- **Use a data USB-C cable.** If no new COM port appears when you plug the LilyGO in, the cable is charge-only. If Device Manager shows it with a warning sign, install the WCH CH9102 driver.
- **GPIO 12 is a boot pin on this chip.** If it is high when the LilyGO starts or is reset, the ESP32 sets its flash to the wrong voltage and doesn't boot. The controller's TX (D1) sits high whenever the Nano is on, so with the link wired to GPIO 12 the LilyGO can fail to start or to accept an upload. If that happens, move that wire to GPIO 27 and set `LINK_RX_PIN = 27` in `gateway/gateway.ino`, or unplug it while the LilyGO starts.
### Node-RED

Import `nodered/bioreactor-flow.json` (Menu → Import), set the MQTT broker node to `mqtt.dussud.org`, and deploy. It needs `@flowfuse/node-red-dashboard` (Dashboard 2.0). The topics are under `bioreactor/team13/` and must match `TOPIC_BASE` in `gateway/gateway.ino`.

## Wiring: controller ↔ gateway

Both boards run at 3.3 V, so the wires go straight across (no voltage divider).

| Controller (Nano ESP32) | Gateway: LilyGO (now) | Gateway: Nano ESP32 (later) |
|---|---|---|
| D1 (TX) | GPIO 12 (RX) | D0 (RX) |
| D0 (RX) | GPIO 13 (TX) | D1 (TX) |
| GND | GND | GND |

On the controller, D0/D1 are the hardware UART (`Serial0`). The LilyGO uses UART1 (`Serial1`) on GPIO 12/13, because its UART0 is the USB/boot port. USB is separate on both, so the Serial Monitor still works while the link is connected.

## UART protocol

- **Physical:** controller `Serial0` (RX D0, TX D1) ↔ gateway UART (LilyGO `Serial1` on RX 12 / TX 13, or Nano `Serial0` on RX D0 / TX D1), crossed, 9600 baud, 8N1.
- **Framing:** plain ASCII, one message per line, ending in `\n` (`\r` is ignored). Lines longer than 63 characters are truncated.
- **Values:** decimal numbers, sent with 2 decimal places (`23.50`). Integers are also accepted (`STIR:500`).

### Messages

| Direction | Format | Example | Meaning |
|---|---|---|---|
| controller → gateway | `NAME:value` | `TEMP:23.50` | A reading from a subsystem |
| controller → gateway | `READY` | `READY` | Controller has (re)booted; the gateway resends every setpoint it knows |
| gateway → controller | `SET:NAME:value` | `SET:TEMP:30.00` | New setpoint from the dashboard |
| controller → gateway | `ACK:NAME:value` | `ACK:TEMP:30.00` | Controller stored the setpoint (echoes the value) |

### Names

| Link name | MQTT name | Units |
|---|---|---|
| `TEMP` | `temperature` | °C |
| `PH` | `ph` | pH |
| `STIR` | `rpm` | RPM |

### Behaviour

- **Setpoint delivery:** the gateway resends a setpoint every 3 s until it receives an `ACK` with the same value (within 0.005). 
- **Controller reboot:** the controller sends `READY` from `UARTLinkBegin()`. The gateway replies with `SET` for every known setpoint, so the controller gets its targets back.
- **Gateway reboot:** setpoints are retained on the broker, so the gateway gets them again when it subscribes and forwards them to the controller.
- **Readings:** the controller can send readings as often as it likes. The gateway keeps the latest value per name and publishes it every 2 s. Readings older than 10 s are not published, so a dead subsystem disappears from the dashboard instead of showing a stale value.
- **Unknown names** are ignored by both sides (and logged on the gateway's USB serial).

### MQTT topics (gateway ↔ broker)

| Topic | Direction | Payload |
|---|---|---|
| `bioreactor/team13/telemetry/<param>` | gateway → dashboard | `{"value":23.50}` |
| `bioreactor/team13/setpoint/<param>` | dashboard → gateway | `30.0` (retained) |
| `bioreactor/team13/status` | gateway → dashboard | `online` / `offline` (retained, `offline` set as last will) |

`<param>` is the MQTT name from the table above.

## Writing controller subsystem code

### The subsystem interface

Every subsystem is a pair of files in `controller/` (e.g. `Heating.h` / `Heating.cpp`) exposing exactly two functions:

```cpp
void heatingSetup();                   // called once from setup(): pins, timers, interrupts
float heatingUpdate(float setpoint);   // called on every loop(): controls, returns latest reading
```

- `xxxSetup()` takes no arguments and runs once.
- `xxxUpdate(setpoint)` receives the current setpoint each time and returns the latest reading (°C, pH or RPM). `setpoint` is `NAN` until the dashboard has sent one, so the subsystem must handle that (e.g. stay off).
- Subsystems **don't talk to the link**. They never call `sendReading()` or `getSetpoint()` and don't include `UARTLink.h`. The main sketch (`controller.ino`) handles communication.

### Timing: call fast, report slowly

There are two separate rates: 

| What | Rate | Who handles it |
|---|---|---|
| Control (reading sensors, PI/PID, driving outputs) | As fast as the subsystem needs, e.g. every 10 ms for stirring | Inside `xxxUpdate()`, with its own `millis()`/`micros()` timer |
| Reporting readings to the gateway | Every 2 s | The main loop, with one `millis()` timer |

So `xxxUpdate()` is called on **every** `loop()` pass. Inside `xxxUpdate()`, check whether your control period has elapsed; if it hasn't, just return the last reading.

The main loop keeps the value each update returns and sends the latest one every 2 s. Readings are therefore never sent from inside a subsystem.

### Rules

1. Use the subsystem names `TEMP` / `PH` / `STIR` in the main loop.
2. Pins **D0 and D1** are the link. The pins in the Subsystems table below are taken; use a free one for anything new.
3. Don't use `Serial0` yourself; it is the link.
4. **Everything is 3.3 V.** Never put more than 3.3 V on any pin: a sensor with a 5 V output needs a voltage divider. MOSFETs must be logic-level (fully on at 3.3 V gate drive).
5. `analogRead()` returns **0–4095** (12-bit) for **0–3.3 V**, not 0–1023 for 0–5 V like the Uno. Convert with `analogRead(pin) * (3.3 / 4095)`. The ESP32 ADC is non-linear near 0 V and 3.3 V; `analogReadMilliVolts(pin)` gives a calibrated reading.
6. PWM: use `ledcAttach(pin, freq, bits)` / `ledcWrite(pin, duty)` (see `Stirring.cpp`), not Uno timer registers (`TCCR1A` etc. don't exist).
7. `xxxUpdate()` must return quickly: no `delay()` and no waiting loops, since they hold up every other subsystem. Use `millis()` timing.
8. Use `Serial.print()` for your own debugging; it only goes to the laptop. Keep it light (e.g. every 100 ms or more), since printing is slow.

### Example subsystem

```cpp
// Example.h
#ifndef EXAMPLE_H
#define EXAMPLE_H
void exampleSetup();
float exampleUpdate(float setpoint);
#endif
```

```cpp
// Example.cpp
#include <Arduino.h>
#include "Example.h"

static const uint8_t SENSOR_PIN = A0;
static const uint8_t OUTPUT_PIN = D5;
static const unsigned long CONTROL_PERIOD_MS = 100;

static unsigned long lastControlMs = 0;
static float reading = NAN;

void exampleSetup() {
  pinMode(SENSOR_PIN, INPUT);
  pinMode(OUTPUT_PIN, OUTPUT);
}

float exampleUpdate(float setpoint) {
  if (millis() - lastControlMs < CONTROL_PERIOD_MS) return reading;  // not time yet
  lastControlMs = millis();

  reading = analogRead(SENSOR_PIN) * (3.3 / 4095);   // convert to real units

  if (isnan(setpoint)) {
    digitalWrite(OUTPUT_PIN, LOW);                   // no setpoint yet: stay off
  } else {
    digitalWrite(OUTPUT_PIN, reading < setpoint);    // simple on/off control
  }
  return reading;
}
```

### Main sketch (`controller.ino`)

```cpp
#include "UARTLink.h"
#include "Stirring.h"
#include "Example.h"

const unsigned long REPORT_INTERVAL_MS = 2000;
unsigned long lastReportMs = 0;

float stirReading = NAN;
float exampleReading = NAN;

void setup() {
  Serial.begin(115200);
  UARTLinkBegin();

  stirringSetup();
  exampleSetup();
}

void loop() {
  UARTLinkCheckIncoming();   // receive setpoints from the gateway

  // Control: every pass
  stirReading    = stirringUpdate(getSetpoint("STIR"));
  exampleReading = exampleUpdate(getSetpoint("TEMP"));

  // Reporting: every 2 s
  if (millis() - lastReportMs >= REPORT_INTERVAL_MS) {
    lastReportMs = millis();
    if (!isnan(stirReading))    sendReading("STIR", stirReading);
    if (!isnan(exampleReading)) sendReading("TEMP", exampleReading);
  }
}
```

### Link functions (`controller.ino` only)

- `sendReading("TEMP", value)` sends `TEMP:23.50` to the gateway and echoes `[sent] TEMP:23.50` on the Serial Monitor. It accepts `int`, `long`, `unsigned long` and `float`.
- `getSetpoint("TEMP")` returns the latest setpoint from the dashboard, or `NAN` until one has arrived. `UARTLinkCheckIncoming()` fills these in, so call it at the top of every `loop()`.

## Subsystems

| Subsystem | Files | Pins | Status |
|---|---|---|---|
| Stirring (PI speed control) | `controller/Stirring.*` | Hall sensor D2, motor MOSFET gate D10 (20 kHz PWM, 5 V motor) | Integrated; PI runs every 10 ms, setpoint clamped to 300–1000 RPM (0 = stop) |
| Heating (on/off, two power levels) | `controller/Heating.*` | Thermistor A5 (3V3 – NTC – A5 – 10k – GND), heater MOSFET gate D9 (20 kHz PWM, 12 V heater) | Integrated with the heating team's calibration (linear fit, 64-reading average + smoothing every 100 ms). On at setpoint − 0.5 °C, off at the setpoint; 30 W more than 1 °C below, ~14 W closer in. Setpoint clamped to 25–35 °C; heater off above 40 °C or on a sensor fault, and locked off if it runs at full power for 10 min without the temperature rising |
| pH (acid/alkali dosing) | `controller/PH.*` | Probe Po A0 (board on 5 V), pump 1 (alkali) D5, pump 2 (acid) D6 (6 V pumps) | Integrated, being tested; setpoint clamped to pH 3–7, pumps off on a sensor fault or when dosing stops working |
| Keyboard console | `controller/Console.*` | USB only | Bench testing without the dashboard, see below |

### Voltage warnings

- **D2 (Hall sensor):** the sensor can be powered from 5 V only if its output is open-collector and pulled up to **3.3 V**. `Stirring.cpp` turns on the ESP32's internal pull-up, so don't add an external pull-up to 5 V.
- **A0 (pH probe):** the probe board runs on 5 V, but its Po output must stay below 3.3 V. Check it with a multimeter before connecting it (around 2 V is normal in the pH 4–7 range).
- **A5 (thermistor):** the divider must be fed from **3V3**, not 5V.

### Keyboard console (USB Serial Monitor)

With the controller plugged in over USB, open the Serial Monitor at **115200** baud. A status line prints every second:

```
TEMP set 30.0 now 24.3 C | PH set 5.00 now 6.85 | RPM set -- now 0
```

| Key | Action |
|---|---|
| `q` / `a` | temperature setpoint +0.5 / −0.5 °C |
| `w` / `s` | pH setpoint +0.1 / −0.1 |
| `e` / `d` | stirring setpoint +50 / −50 RPM |
| `x` | clear every setpoint (heater, pumps and motor off) |
| `?` | help |

You can also type an exact value: `temp 32`, `ph 5.5`, `rpm 800`. In the Arduino IDE Serial Monitor press Enter after each key. `--` means no setpoint yet, so that subsystem stays off. A setpoint set here is overwritten by the next one from the dashboard.

The sketches in `tests/` run a subsystem on its own without the link.
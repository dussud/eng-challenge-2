# ENGF0001 Challenge 2: Bioreactor (Team 13)

All the code for the bioreactor lives here:

```
eng-challenge-2/
├── controller/         Arduino Nano ESP32 #1: runs the subsystems (stirring, heating, pH)
├── gateway/            Arduino Nano ESP32 #2: bridges the controller to the MQTT broker over Wi-Fi
├── nodered/            Node-RED user directory: dashboard flow (setpoints + live readings) and settings
└── tests/              Standalone test sketches (e.g. stirring PI controller on its own)
```

```
 subsystems ──► controller ──UART──► gateway ──Wi-Fi/MQTT──► broker ──► Node-RED dashboard
                    ▲                   │                                     │
                    └──── setpoints ────┴────────────── setpoints ◄───────────┘
```

Both boards are Arduino Nano ESP32s. The controller does all the control and has no Wi-Fi code; the gateway only translates between the UART link and MQTT.

## Getting started

Each sketch folder must keep the same name as its `.ino` (Arduino IDE).

| Sketch | Board (Arduino IDE) | Libraries |
|---|---|---|
| `controller/controller.ino` | Arduino Nano ESP32 | none |
| `gateway/gateway.ino` | Arduino Nano ESP32 | PicoMQTT |

Both use the Arduino Nano ESP32 board package with the default **"Pin numbering: By Arduino pin"** setting, so always write pins as `D2`, `A0`, etc.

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
| `1` / `2` | circuit test: run the alkali pump (pH 10, D5) / acid pump (pH 4, D4) for 3 s, whatever the pH reading |
| Esc | quit the console (the board keeps its setpoints) |

The bottom line shows the setpoints and readings, updated every second. If the board restarts (or the cable is pulled), the console waits and reconnects by itself, and the board prints why it restarted, e.g. `Reset reason: BROWNOUT`. A restart clears every setpoint. To reconnect later without flashing, run `.\tools\console.ps1`. Both scripts take `-Port COM5` when more than one board is plugged in, and `flash.ps1 -Sketch gateway` flashes another sketch folder.

All controller pins are in `controller/Pins.h`. Switch subsystems on or off with `STIRRING_ENABLED`, `HEATING_ENABLED` and `PH_ENABLED` at the top of `controller/controller.ino`. A switched-off subsystem keeps its output pins low.

### Secrets (gateway only)

Wi-Fi and MQTT credentials go in `gateway/arduino_secrets.h`. Copy the `gateway/arduino_secrets.example.h` file, fill in your credentials and rename it. (don't commit it pls)

For the demo the gateway joins a **phone hotspot**:

- Put the hotspot's name in `SECRET_WIFI_SSID` exactly as the phone shows it (capitals, spaces and apostrophes included), its password in `SECRET_WIFI_PASSWORD`, and leave `SECRET_WIFI_USERNAME` as `""` (the username is only for eduroam).
- The ESP32 only sees **2.4 GHz** networks. On an iPhone turn on *Maximise Compatibility*; on Android set the hotspot band to 2.4 GHz.
- Keep the phone's hotspot screen open until the gateway LED goes blue: some phones switch the hotspot off when nothing has joined for a while.
- The broker is on the internet, so the laptop running the dashboard can be on any network (the hotspot, eduroam, anything).
- Using someone else's phone means changing those two lines and reflashing the gateway: `.\tools\flash.ps1 -Sketch gateway`.

### Node-RED dashboard

`nodered/` is the Node-RED user directory, so the flow runs straight from the repo. Once per laptop:

```powershell
npm install -g node-red
```

Then, from the repo folder:

```powershell
.\tools\dashboard.ps1
```

It installs the Dashboard 2.0 plugin into `nodered/` if it is missing, copies the MQTT login from `gateway/arduino_secrets.h` (so the dashboard and the gateway always use the same broker and login), starts Node-RED and opens http://localhost:1880/dashboard. The editor is at http://localhost:1880. Deploying from the editor saves to `nodered/bioreactor-flow.json`, so commit that file after changing the flow.

The flow's simulator nodes are disabled. Enable them only to try the dashboard without the boards; they publish fake readings to the same topics. The sliders are limited to what the controller accepts: 25–35 °C, pH 3–7, 0–1000 RPM.

The broker keeps the last setpoint for each value (retained messages), so the boards pick up the dashboard's setpoints as soon as they connect, including after a power cycle.
### Recording data for anomaly detection

The dashboard's **Data recording** panel writes one JSON object per line to `data/<name>.jsonl` on the laptop, every 2 s while the **Record** switch is on. Each line has the same layout as the course simulator's summary messages, so `anomaly-detection/tools/analyse.py` reads it without changes:

```json
{"ts":"2026-12-09T15:09:12.914Z","temperature_C":{"mean":29.5},"pH":{"mean":5.2},"rpm":{"mean":640},
 "setpoints":{"temperature_C":30,"pH":5,"rpm":650},
 "actuators_avg":{"heater_pwm":62.5,"motor_pwm":41.3,"acid_pwm":0,"base_pwm":0},
 "faults":{"last_active":[]},"label":"normal","gateway":"online"}
```

- **Actuators** are the controller's outputs averaged over each 2 s report, in % of full power: heater and motor PWM, and the % of time each pump was on. The controller sends them over the link as `HEAT`, `MOTOR`, `ACID` and `BASE`, and the gateway publishes them as `telemetry/heater_pwm`, `motor_pwm`, `acid_pwm` and `base_pwm`.
- **Recording name:** the file name without `.jsonl`. Use `nofaults` for a normal run, since `analyse.py` learns its baseline from `nofaults.jsonl`. Left blank, it is `run-<date>-<time>`. Recording again with the same name appends to the file.
- **Fault label:** type a name while you cause a fault (e.g. `thermistor_out`) and clear it when the fault is removed. It goes into `faults.last_active`, which `analyse.py` uses to score the detector.
- A reading more than 5 s old is written as `null`, and nothing is written while no readings arrive.
- `data/` is git-ignored.
## Wiring: controller ↔ gateway

Both boards run at 3.3 V, so the wires go straight across (no voltage divider).

| Controller | Gateway | Notes |
|---|---|---|
| D1 (TX) | D0 (RX) | Direct |
| D0 (RX) | D1 (TX) | Direct |
| GND | GND | Required |

D0/D1 are the hardware UART (`Serial0`). USB is separate on the ESP32 (`Serial`), so the Serial Monitor still works on both boards while the link is connected.

## Demo day: running from VIN without USB

Flash both boards once over USB. After that they need no laptop connection: turn on the phone hotspot, power the boards and the gateway joins the hotspot, connects to the broker and starts passing readings and setpoints. The laptop only runs the dashboard.

**1. Flash** (plug in one board at a time, or add `-Port COMx` to choose):

```powershell
.\tools\flash.ps1
```

```powershell
.\tools\flash.ps1 -Sketch gateway
```

**2. Power.** The Nano ESP32 takes **6–21 V on VIN** (its own regulator makes the 3.3 V). With no USB cable, the board's **VBUS/5V pin is dead**: it only carries 5 V from USB. So anything on the 5 V rail (stirring motor, Hall sensor, pH board) needs its own 5 V regulator fed from the battery. Join every ground: battery, both Nanos, the 5 V, 6 V and 12 V supplies.

**3. Start.** Run `.\tools\dashboard.ps1` on the laptop, then switch on the battery. The gateway's RGB LED shows where it has got to:

| Gateway LED | Meaning |
|---|---|
| Red, blinking | Connecting to Wi-Fi: is the hotspot on, 2.4 GHz, and the name and password exactly right? |
| Blue | Wi-Fi OK, connecting to the MQTT broker |
| Green, blinking | Broker OK, but nothing from the controller for 5 s: check D0/D1/GND and that the controller has power |
| Green | Everything working; the dashboard shows "online" and live readings |

As soon as the gateway reaches the broker, the controller gets the last setpoints saved there, so the heater, pumps and motor may start straight away. Set the sliders to safe values before switching on.

To see what a board is doing, plug in its USB cable and run `.\tools\console.ps1 -Port COMx -ShowLink`.

## UART protocol

- **Physical:** controller `Serial0` (RX D0, TX D1) ↔ gateway `Serial0` (RX D0, TX D1), crossed, 9600 baud, 8N1.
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
| `HEAT` | `heater_pwm` | % of full power, averaged over 2 s (reading only) |
| `MOTOR` | `motor_pwm` | % of full power, averaged over 2 s (reading only) |
| `ACID` | `acid_pwm` | % of time the acid pump was on (reading only) |
| `BASE` | `base_pwm` | % of time the alkali pump was on (reading only) |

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
| pH (acid/alkali dosing) | `controller/PH.*` | Probe Po A0 (board on 5 V), alkali pump (pH 10 solution) D5, acid pump (pH 4 solution) D4 (6 V pumps) | Integrated, being tested; setpoint clamped to pH 3–7, pumps off on a sensor fault or when dosing stops working |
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
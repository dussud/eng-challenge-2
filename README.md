# ENGF0001 Challenge 2: Bioreactor (Team 13)

Code structure:

```
eng-challenge-2/
├── controller/         Arduino Nano ESP32 #1: runs the subsystems (stirring, heating, pH)
├── gateway/            Arduino Nano ESP32 #2: bridges the controller to the MQTT broker over Wi-Fi
├── anomaly-detection/  Nano ESP32 sketch: anomaly detection on the UCL bioreactor simulator
├── nodered/            Node-RED dashboard flow (setpoints + live readings)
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
| `anomaly-detection/anomaly-detection.ino` | Arduino Nano ESP32 | PicoMQTT, ArduinoJson |

All three use the Arduino Nano ESP32 board package with the default **"Pin numbering: By Arduino pin"** setting, so always write pins as `D2`, `A0`, etc.

### Secrets (ESP32 sketches)

Wi-Fi and MQTT credentials go in `gateway/arduino_secrets.h` (and Wi-Fi only in `anomaly-detection/arduino_secrets.h`). Copy the `arduino_secrets.example.h` file next to it, fill in your credentials and rename it. (don't commit it pls)

### Node-RED

Import `nodered/bioreactor-flow.json` (Menu → Import), set the MQTT broker node to `mqtt.dussud.org`, and deploy. It needs `@flowfuse/node-red-dashboard` (Dashboard 2.0). The topics are under `bioreactor/team13/` and must match `TOPIC_BASE` in `gateway/gateway.ino`.

## Wiring: controller ↔ gateway

Both boards run at 3.3 V, so the wires go straight across (no voltage divider).

| Controller | Gateway | Notes |
|---|---|---|
| D1 (TX) | D0 (RX) | Direct |
| D0 (RX) | D1 (TX) | Direct |
| GND | GND | Required |

D0/D1 are the hardware UART (`Serial0`). USB is separate on the ESP32 (`Serial`), so the Serial Monitor still works on both boards while the link is connected.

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
2. Pins **D0 and D1** are the link. **D2** (Hall sensor) and **D10** (motor PWM) are used by stirring.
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
| Stirring (PI speed control) | `controller/Stirring.*` | Hall sensor D2, MOSFET gate D10 (20 kHz PWM) | Integrated; PI runs every 10 ms, setpoint clamped to 300–1000 RPM (0 = stop) |
| Heating | | | To do |
| pH | | | To do |

The sketches in `tests/` run a subsystem on its own without the link.

## Anomaly detection

`anomaly-detection/` is a standalone Nano ESP32 sketch that runs against the course's bioreactor simulator rather than our own hardware.

- **Source:** the simulator publishes a 1 Hz JSON summary to `bioreactor_sim/<stream>/telemetry/summary` on `engf0001.cs.ucl.ac.uk:1883`.
- **Streams:** set `TOPIC` in `anomaly-detection.ino`.
  - `nofaults`: clean baseline.
  - `single_fault`: temperature sensor bias. This is the stream the exercise requires.
  - `three_faults`: temperature sensor bias, pH offset and heater faults.
  - `variable_setpoints`: the setpoints change over time.
- **Output:** the Serial Monitor (115200) prints one line per second with the readings, setpoints, each subsystem's score and alarm, and whether the simulator says a fault is active (`unknown` on unlabelled streams). On labelled streams it also prints running TP/FP/FN/TN counts.
- **Labels:** `faultActive` is the simulator's label. It is only used for scoring, never for detecting.

### Detection: per-subsystem z-scores

`detectAnomaly()` in `Detection.cpp` compares each feature with its normal behaviour that we calibrated ourselves from 30 min of `nofaults` data (mean and standard deviation): `z = (x - mean) / std`.

| Subsystem | Features | Score | Alarm on / off |
|---|---|---|---|
| Temperature | heater duty, temperature − setpoint | one-sided: max(z heater, −z error) | 100 / 60 |
| pH | pH − setpoint, acid duty, base duty | largest \|z\| | 10 / 6 |
| Stirring | rpm − setpoint, motor duty | largest \|z\| | 8 / 5 |

- **Temperature is one-sided.** A biased sensor reads low, so the heater works harder to compensate. After the fault clears, the reactor is overheated and the heater backs off for minutes while it cools; that is recovery, not a fault, so only "heater above normal" and "reading below setpoint" count.
- **Hysteresis:** an alarm turns on at the first threshold and only clears below the second, so it doesn't flicker.
- **Thresholds are far above 3σ** because `nofaults` is very steady (temperature σ ≈ 0.015 °C). They were tuned by replaying recorded streams.

Replayed on ~30 min of recordings, scored per second:

| Stream | TP | FP | FN | TN | F1 |
|---|---|---|---|---|---|
| `nofaults` | 0 | 0 | 0 | 1860 | – |
| `single_fault` | 361 | 48 | 1 | 1445 | 0.94 |
| `three_faults` | 437 | 193 | 268 | 1029 | 0.65 |

The baseline assumes the default setpoints (30 °C, pH 5, 1000 rpm), so it isn't valid on `variable_setpoints` yet.

### Tools (laptop, UCL network or VPN)

- `tools/record.py` records all four streams to `tools/recordings/<stream>.jsonl` (needs `mosquitto_sub`; Ctrl-C to stop). Recordings are gitignored because they grow by ~45 MB per stream per day.
- `tools/analyse.py` learns the baseline from `nofaults`, prints it as C++ constants for `Detection.cpp`, and replays the other streams through the same detector to give TP/FP/FN/TN. Run it after changing a threshold.

```bash
cd anomaly-detection/tools
python3 record.py
python3 analyse.py recordings
```

To peek at the raw stream from a laptop on the UCL network or VPN:

```bash
mosquitto_sub -h engf0001.cs.ucl.ac.uk -i team13-laptop -t 'bioreactor_sim/single_fault/telemetry/summary'
```

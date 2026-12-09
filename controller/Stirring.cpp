// PI motor speed controller - stirring subsystem
// Based on the lecture appendix code (Nano ESP32 version)
// Board: Arduino Nano ESP32
// Wiring: Hall sensor signal -> STIR_HALL_PIN, MOSFET gate -> STIR_MOTOR_PIN (see Pins.h; logic-level MOSFET, 3.3 V gate)
// Motor and sensor powered from VBUS (5V)
// Needs a 470 uF capacitor across VBUS/GND and a 1N4001 diode across the motor

#define DEBUG 0

#include <Arduino.h>
#include "Stirring.h"
#include "Pins.h"

// Motor (plant) and sensor constants
static const float Kv = 250;      // motor speed constant in RPM per Volt
static const float T = 0.15;      // motor and load time constant (s)
static const float Npulses = 70;  // pulses per revolution
static const int RPMmax = 1500;   // ignore pulses faster than this (noise)
static const int Tmin = 6e7 / RPMmax / Npulses;

// Desired control parameters ('fast' design)
static const float wn = 1 / T;
static const float zeta = 1;

// PI coefficients, calculated from the above
static const float wo = 1 / T;
static const float Kp = (2 * zeta * wn / wo - 1) / Kv;
static const float KI = wn * wn / Kv / wo;
static const float freqtoRPM = 60 / Npulses;

// Setpoint limits
static const float SET_MIN = 300, SET_MAX = 1000;

// Pins
static const byte encoderpin = STIR_HALL_PIN, motorpin = STIR_MOTOR_PIN;

// How often to print to the Serial Plotter
static const long PRINT_INTERVAL = 100000;  // 100 ms

// Variables
static float measspeed, meanmeasspeed, error, KIinterror, deltaT, setspeed;
static long currtime, prevtime, T1, Tprint;
static int Vmotor;

// Shared with the interrupt, so volatile
static volatile long pulseT, pulsetimes[8], Tsens = 1e6;
static volatile int trig;
static bool ledstate;

// The LED toggles every half revolution, i.e. blinks once per revolution. An int, because the
// interrupt must not touch floats: on the ESP32 that crashes the board (it did, via Npulses).
static const int PULSES_PER_BLINK = 35;  // Npulses / 2

static void IRAM_ATTR freqcount();

void stirringSetup() {
  pinMode(encoderpin, INPUT_PULLUP);
  pinMode(LED_BUILTIN, OUTPUT);  // on-board LED, blinks once per revolution
  attachInterrupt(digitalPinToInterrupt(encoderpin), freqcount, RISING);

  // 10-bit PWM on the motor pin, 20 kHz (ESP32 has no Uno timer registers, so use LEDC)
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(motorpin, 20000, 10);
#else
  ledcSetup(0, 20000, 10);  // older board package: channel 0
  ledcAttachPin(motorpin, 0);
#endif
}

float stirringMotorDuty() { return Vmotor / 1023.0; }

// Runs the PI controller every 10 ms and returns the measured (smoothed) speed in RPM.
// Call on every loop(); between control periods it just returns the last value.
float stirringUpdate(float setpoint) {
  if (isnan(setpoint) || setpoint == 0) { setspeed = 0; }  // no setpoint yet, or 0 = stop
  else { setspeed = constrain(setpoint, SET_MIN, SET_MAX); }

  currtime = micros();
  deltaT = (currtime - prevtime) * 1e-6;  // time since last update, for integration

  if (currtime - T1 > 0) {
    prevtime = currtime;
    T1 = T1 + 10000;  // 10 ms update period

    // Copy interrupt values safely
    noInterrupts();
    long period = Tsens;
    long lastpulse = pulseT;
    bool blink = trig >= PULSES_PER_BLINK;
    if (blink) trig -= PULSES_PER_BLINK;
    interrupts();

    // Blink the on-board LED once per revolution (here, not in the interrupt)
    if (blink) { ledstate = !ledstate; digitalWrite(LED_BUILTIN, ledstate); }

    measspeed = 7 * freqtoRPM * 1e6 / float(period);       // speed from the time of the last 7 pulses
    if (currtime - lastpulse > 100000) { measspeed = 0; }  // no pulses for 0.1 s -> stopped
    error = setspeed - measspeed;

    // PI controller
    KIinterror = KIinterror + KI * error * deltaT;
    KIinterror = constrain(KIinterror, 0, 5);          // stop integral runaway
    Vmotor = round(204 * (Kp * error + KIinterror));   // volts -> 0-1023 PWM (5 V supply)
    Vmotor = constrain(Vmotor, 0, 1023);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(motorpin, Vmotor);
#else
    ledcWrite(0, Vmotor);
#endif

    // Smoothed speed for display
    meanmeasspeed = 0.1 * measspeed + 0.9 * meanmeasspeed;
  }

  #if DEBUG
  if (currtime - Tprint > 0) {
    Tprint = Tprint + PRINT_INTERVAL;
    Serial.print("Min:0,Max:1100,Set:");
    Serial.print(setspeed, 0);
    Serial.print(",Speed:");
    Serial.println(meanmeasspeed, 0);
  }
  #endif

  return meanmeasspeed;
}

// Interrupt: measures the time taken by the last 7 sensor pulses
// Integers only, and no Arduino calls except micros(): floats in an ESP32 interrupt crash
// the board ("CRASH (panic)"), and digitalWrite isn't safe to call from here.
static void IRAM_ATTR freqcount() {
  pulseT = micros();
  if (abs(pulseT - pulsetimes[0]) > Tmin) {  // ignore pulses that are too fast (noise)
    for (int i = 7; i > 0; i--) { pulsetimes[i] = pulsetimes[i - 1]; }  // shift previous pulse times
    pulsetimes[0] = pulseT;
    Tsens = pulsetimes[0] - pulsetimes[7];
    if (trig < 1000) trig++;                  // counted down in stirringUpdate() for the LED
  }
}

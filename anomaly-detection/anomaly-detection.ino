#include <WiFi.h>
#include <PicoMQTT.h>
#include <ArduinoJson.h>
#include "arduino_secrets.h"
#include "Detection.h"

// Streams: nofaults, single_fault, three_faults, variable_setpoints
const char *TOPIC = "bioreactor_sim/single_fault/telemetry/summary";

PicoMQTT::Client mqtt("engf0001.cs.ucl.ac.uk", 1883, "team13-anomaly-esp32");

// Score against the simulator's labels, second by second
unsigned long tp = 0, fp = 0, fn = 0, tn = 0;

void score(const Sample &s, bool flagged) {
  if (!s.labelled) return;   // unlabelled stream: nothing to compare with
  if (s.faultActive) flagged ? tp++ : fn++;
  else               flagged ? fp++ : tn++;
}

// Called once per second with the simulator's summary
void onSummary(const char *topic, const char *payload) {
  JsonDocument doc;
  if (deserializeJson(doc, payload)) return;   // ignore bad JSON

  Sample s;
  s.temperature    = doc["temperature_C"]["mean"];
  s.ph             = doc["pH"]["mean"];
  s.rpm            = doc["rpm"]["mean"];
  s.setTemperature = doc["setpoints"]["temperature_C"];
  s.setPh          = doc["setpoints"]["pH"];
  s.setRpm         = doc["setpoints"]["rpm"];
  s.heaterPwm      = doc["actuators_avg"]["heater_pwm"];
  s.acidPwm        = doc["actuators_avg"]["acid_pwm"];
  s.basePwm        = doc["actuators_avg"]["base_pwm"];
  s.motorPwm       = doc["actuators_avg"]["motor_pwm"];
  s.labelled       = doc["faults"].is<JsonObject>();
  s.faultActive    = doc["faults"]["last_active"].size() > 0;

  Detection d = detectAnomaly(s);
  score(s, d.any());

  Serial.printf("T %.2f (set %.1f)  pH %.2f (set %.1f)  rpm %.0f (set %.0f)  "
                "z: T %.1f pH %.1f rpm %.1f  alarm:%s%s%s%s  fault: %s\n",
                s.temperature, s.setTemperature, s.ph, s.setPh, s.rpm, s.setRpm,
                d.tempScore, d.phScore, d.stirScore,
                d.temperature ? " TEMP" : "", d.ph ? " PH" : "", d.stirring ? " STIR" : "",
                d.any() ? "" : " -",
                !s.labelled ? "unknown" : s.faultActive ? "yes" : "no");
  if (s.labelled) Serial.printf("  TP %lu  FP %lu  FN %lu  TN %lu\n", tp, fp, fn, tn);
}

void setup() {
  Serial.begin(115200);

  // eduroam (WPA2-Enterprise) if a username is set, normal Wi-Fi otherwise
  if (strlen(SECRET_WIFI_USERNAME) > 0) {
    WiFi.begin(SECRET_WIFI_SSID, WPA2_AUTH_PEAP, SECRET_WIFI_USERNAME,
               SECRET_WIFI_USERNAME, SECRET_WIFI_PASSWORD);
  } else {
    WiFi.begin(SECRET_WIFI_SSID, SECRET_WIFI_PASSWORD);
  }
  while (WiFi.status() != WL_CONNECTED) {
    Serial.println("Connecting to Wi-Fi...");
    delay(1000);
  }
  Serial.println("Wi-Fi connected");

  mqtt.subscribe(TOPIC, onSummary);
  mqtt.begin();
}

void loop() {
  mqtt.loop();   // connects/reconnects to the broker and calls onSummary()
}

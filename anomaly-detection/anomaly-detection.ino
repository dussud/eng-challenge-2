// Prints the ENGF0001 bioreactor simulator stream and runs detectAnomaly() on it.
// Board: Arduino Nano ESP32. Libraries: PicoMQTT, ArduinoJson.
// The broker is only reachable from the UCL network (eduroam on campus).
// Subscribe only: never publish to it.

#include <WiFi.h>
#include <PicoMQTT.h>
#include <ArduinoJson.h>
#include "arduino_secrets.h"
#include "Detection.h"

// Streams: nofaults, single_fault, three_faults, variable_setpoints
const char *TOPIC = "bioreactor_sim/single_fault/telemetry/summary";

PicoMQTT::Client mqtt("engf0001.cs.ucl.ac.uk", 1883, "team13-anomaly-esp32");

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
  s.faultActive    = doc["faults"]["last_active"].size() > 0;

  Serial.printf("T %.2f (set %.1f)  pH %.2f (set %.1f)  rpm %.0f (set %.0f)  fault: %s  detected: %s\n",
                s.temperature, s.setTemperature, s.ph, s.setPh, s.rpm, s.setRpm,
                s.faultActive ? "yes" : "no",
                detectAnomaly(s) ? "yes" : "no");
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

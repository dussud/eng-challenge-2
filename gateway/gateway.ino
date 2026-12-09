#include <WiFi.h>
#include <PicoMQTT.h>
#include "arduino_secrets.h"

// ---------------------------------------------------------------------------
// MQTT topic schema (must match the Node-RED flow)
//
//   bioreactor/team13/telemetry/<temperature|ph|rpm>   ESP32 -> dashboard   {"value": 30.1}
//   bioreactor/team13/setpoint/<temperature|ph|rpm>    dashboard -> ESP32   30.0   (retained)
//   bioreactor/team13/status                           ESP32 -> dashboard   online/offline (retained)
// ---------------------------------------------------------------------------
#define TOPIC_BASE "bioreactor/team13"

const char *TOPIC_STATUS         = TOPIC_BASE "/status";
const char *TOPIC_SETPOINT_ALL   = TOPIC_BASE "/setpoint/#";
const char *TOPIC_TELEMETRY_BASE = TOPIC_BASE "/telemetry/";

const unsigned long TELEMETRY_INTERVAL_MS = 2000;

PicoMQTT::Client mqtt(
  SECRET_MQTT_HOST,
  SECRET_MQTT_PORT,
  "team13-gateway",   // client id: must be unique on the broker
  SECRET_MQTT_USER,
  SECRET_MQTT_PASSWORD
);

// ---------------------------------------------------------------------------
// UART link to the controller (Nano ESP32), 9600 baud, wired crossed with GND shared:
//   LilyGO gateway:  GPIO 12 (RX) <- controller D1 (TX),  GPIO 13 (TX) -> controller D0 (RX)
//   Nano gateway:    D0 (RX) <- controller D1 (TX),       D1 (TX) -> controller D0 (RX)
// One message per line:
//
//   controller -> gateway   NAME:value          reading, e.g. "TEMP:23.50"
//   controller -> gateway   READY               controller booted, resend all setpoints
//   controller -> gateway   ACK:NAME:value      controller applied a setpoint
//   gateway -> controller   SET:NAME:value      new setpoint from the dashboard
//
// The link uses short names (TEMP/PH/STIR), MQTT uses temperature/ph/rpm.
// ---------------------------------------------------------------------------
const long LINK_BAUD = 9600;
// Which board runs the gateway: 0 = Arduino Nano ESP32 (wired to the controller's D0/D1),
// 1 = LilyGO T-Display (link on GPIO 12/13). Pick the matching board in the IDE too.
#define GATEWAY_IS_LILYGO 0
#if GATEWAY_IS_LILYGO
const int LINK_RX_PIN = 12, LINK_TX_PIN = 13;   // LilyGO GPIO numbers
HardwareSerial &linkSerial = Serial1;           // UART1 on the pins above (UART0 is USB/boot log)
#else
HardwareSerial &linkSerial = Serial0;           // Nano ESP32 hardware UART on D0 (RX) / D1 (TX)
#endif
const unsigned long READING_MAX_AGE_MS = 10000;   // don't publish older readings
const unsigned long LINK_QUIET_MS = 5000;         // nothing from the controller for this long = link problem
unsigned long lastFromControllerMs = 0;

// ---------------------------------------------------------------------------
// Status light (the RGB LED on the Nano ESP32), so the gateway can be checked without USB:
//   red, blinking      connecting to Wi-Fi
//   blue               Wi-Fi OK, connecting to the MQTT broker
//   green, blinking    MQTT OK, but nothing from the controller for 5 s (check D0/D1/GND)
//   green, steady      everything working
// ---------------------------------------------------------------------------
const uint8_t LED_OFF = 0, LED_R = 1, LED_G = 2, LED_B = 3;   // colours for setLed()
const unsigned long SETPOINT_RETRY_MS  = 3000;    // resend un-ACKed setpoints

struct Param {
  const char *mqttName;   // telemetry/setpoint topic suffix
  const char *linkName;   // name used on the UART link
  float target;           // NAN until the first setpoint arrives (the broker
                          // sends the retained ones right after we subscribe)
  bool targetAcked;       // controller confirmed it has `target`
  float reading;          // latest reading from the controller
  unsigned long readingMs;
};

Param params[] = {
  {"temperature", "TEMP", NAN, true, NAN, 0},
  {"ph",          "PH",   NAN, true, NAN, 0},
  {"rpm",         "STIR", NAN, true, NAN, 0},
  // Actuator outputs (readings only, % of full power), for the anomaly-detection recordings
  {"heater_pwm",  "HEAT",  NAN, true, NAN, 0},
  {"motor_pwm",   "MOTOR", NAN, true, NAN, 0},
  {"acid_pwm",    "ACID",  NAN, true, NAN, 0},
  {"base_pwm",    "BASE",  NAN, true, NAN, 0},
};
const size_t PARAM_COUNT = sizeof(params) / sizeof(params[0]);

Param *findByMqtt(const char *name) {
  for (size_t i = 0; i < PARAM_COUNT; i++)
    if (strcmp(params[i].mqttName, name) == 0) return &params[i];
  return nullptr;
}

Param *findByLink(const char *name) {
  for (size_t i = 0; i < PARAM_COUNT; i++)
    if (strcmp(params[i].linkName, name) == 0) return &params[i];
  return nullptr;
}

void sendSetpointToController(Param &p) {
  if (isnan(p.target)) return;
  linkSerial.printf("SET:%s:%.2f\n", p.linkName, p.target);
  Serial.printf("[to controller] SET:%s:%.2f\n", p.linkName, p.target);
}

// Handles one complete line from the controller.
void handleLinkLine(char *line) {
  Serial.printf("[from controller] %s\n", line);
  lastFromControllerMs = millis();

  if (strcmp(line, "READY") == 0) {
    for (size_t i = 0; i < PARAM_COUNT; i++) {
      params[i].targetAcked = isnan(params[i].target);
      sendSetpointToController(params[i]);
    }
    return;
  }

  bool isAck = strncmp(line, "ACK:", 4) == 0;
  char *name = isAck ? line + 4 : line;
  char *sep = strchr(name, ':');
  if (!sep) return;
  *sep = '\0';
  char *valueStr = sep + 1;

  char *end;
  float value = strtof(valueStr, &end);
  if (end == valueStr) return;

  Param *p = findByLink(name);
  if (!p) {
    Serial.printf("  unknown name '%s'\n", name);
    return;
  }

  if (isAck) {
    // Only counts if it matches the latest target (2 decimals on the wire)
    if (fabsf(value - p->target) < 0.005f) p->targetAcked = true;
  } else {
    p->reading = value;
    p->readingMs = millis();
  }
}

// Non-blocking line reader for the link
void checkLink() {
  static char buffer[64];
  static size_t len = 0;

  while (linkSerial.available()) {
    char c = linkSerial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      buffer[len] = '\0';
      if (len > 0) handleLinkLine(buffer);
      len = 0;
    } else if (len < sizeof(buffer) - 1) {
      buffer[len++] = c;
    }
  }
}

// Resend any setpoint the controller hasn't confirmed yet
void retrySetpoints() {
  static unsigned long lastRetry = 0;
  if (millis() - lastRetry < SETPOINT_RETRY_MS) return;
  lastRetry = millis();
  for (size_t i = 0; i < PARAM_COUNT; i++)
    if (!params[i].targetAcked) sendSetpointToController(params[i]);
}


void beginWiFi() {
  if (strlen(SECRET_WIFI_USERNAME) > 0) {
    Serial.printf("Connecting to '%s' (WPA2-Enterprise, PEAP)", SECRET_WIFI_SSID);
    WiFi.begin(
      SECRET_WIFI_SSID,
      WPA2_AUTH_PEAP,
      SECRET_WIFI_USERNAME,   // outer identity (sent unencrypted)
      SECRET_WIFI_USERNAME,   // inner username (sent inside the TLS tunnel)
      SECRET_WIFI_PASSWORD
    );
  } else {
    Serial.printf("Connecting to '%s' (WPA2-Personal)", SECRET_WIFI_SSID);
    WiFi.begin(SECRET_WIFI_SSID, SECRET_WIFI_PASSWORD);
  }
}

void setLed(uint8_t c) {
#if !GATEWAY_IS_LILYGO
  digitalWrite(LED_RED,   c == LED_R ? LOW : HIGH);   // the RGB LED is on when LOW
  digitalWrite(LED_GREEN, c == LED_G ? LOW : HIGH);
  digitalWrite(LED_BLUE,  c == LED_B ? LOW : HIGH);
#endif
}

bool blinkPhase() { return (millis() / 400) % 2; }

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  beginWiFi();

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    setLed(blinkPhase() ? LED_R : LED_OFF);
    delay(500);
    Serial.print('.');
    if (millis() - start > 30000) {
      Serial.printf("\nStill not connected (status %d), retrying...\n", WiFi.status());
      WiFi.disconnect();
      delay(1000);
      beginWiFi();
      start = millis();
    }
  }
  Serial.printf("\nWi-Fi connected, IP: %s\n", WiFi.localIP().toString().c_str());
}

// ---------------------------------------------------------------------------
// MQTT
// ---------------------------------------------------------------------------
void onSetpoint(const char *topic, const char *payload) {
  // topic: bioreactor/team13/setpoint/<param>
  const char *param = strrchr(topic, '/');
  if (!param) return;
  param++;

  char *end;
  float value = strtof(payload, &end);
  if (end == payload) {
    // Empty payload = retained message was cleared; anything else is garbage
    Serial.printf("Ignoring setpoint [%s] '%s'\n", topic, payload);
    return;
  }

  Param *p = findByMqtt(param);
  if (!p) {
    Serial.printf("Unknown setpoint '%s'\n", param);
    return;
  }
  Serial.printf("Setpoint %s = %.2f\n", param, value);

  // Forward to the controller; retrySetpoints() resends until it ACKs
  p->target = value;
  p->targetAcked = false;
  sendSetpointToController(*p);
}

void publishTelemetry(const char *param, float value) {
  if (isnan(value)) return;
  char topic[64];
  char payload[32];
  snprintf(topic, sizeof(topic), "%s%s", TOPIC_TELEMETRY_BASE, param);
  snprintf(payload, sizeof(payload), "{\"value\":%.2f}", value);
  mqtt.publish(topic, payload);   // QoS 0, not retained
}

void setupMqtt() {
  // Last Will: if we drop off without saying goodbye, the broker
  // publishes "offline" to the status topic for us.
  mqtt.will.topic = TOPIC_STATUS;
  mqtt.will.payload = "offline";
  mqtt.will.qos = 1;
  mqtt.will.retain = true;

  mqtt.connected_callback = [] {
    Serial.println("MQTT connected");
    mqtt.publish(TOPIC_STATUS, "online", 1, true);   // QoS 1, retained
  };
  mqtt.disconnected_callback = [] {
    Serial.println("MQTT disconnected");
  };
  mqtt.connection_failure_callback = [] {
    Serial.println("MQTT connection failed, will retry");
  };

  mqtt.subscribe(TOPIC_SETPOINT_ALL, onSetpoint);
  mqtt.begin();
}

// ---------------------------------------------------------------------------

void updateLed() {
  bool controllerHeard = lastFromControllerMs != 0 && millis() - lastFromControllerMs < LINK_QUIET_MS;
  if (WiFi.status() != WL_CONNECTED) setLed(blinkPhase() ? LED_R : LED_OFF);
  else if (!mqtt.connected())        setLed(LED_B);
  else if (!controllerHeard)         setLed(blinkPhase() ? LED_G : LED_OFF);
  else                               setLed(LED_G);
}

void setup() {
#if !GATEWAY_IS_LILYGO
  pinMode(LED_RED, OUTPUT); pinMode(LED_GREEN, OUTPUT); pinMode(LED_BLUE, OUTPUT);
#endif
  setLed(LED_R);
  Serial.begin(115200);       // USB, for the Serial Monitor (not needed: runs the same without USB)
#if GATEWAY_IS_LILYGO
  linkSerial.begin(LINK_BAUD, SERIAL_8N1, LINK_RX_PIN, LINK_TX_PIN);  // UART to the controller
#else
  linkSerial.begin(LINK_BAUD);
#endif
  delay(1000);

  connectWiFi();
  setupMqtt();
}

void loop() {
  mqtt.loop();  // handles connect/reconnect automatically
  checkLink();
  retrySetpoints();
  updateLed();

  static unsigned long lastPublish = 0;
  if (mqtt.connected() && millis() - lastPublish >= TELEMETRY_INTERVAL_MS) {
    lastPublish = millis();
    for (size_t i = 0; i < PARAM_COUNT; i++) {
      Param &p = params[i];
      // Skip parameters the controller hasn't sent recently
      if (p.readingMs == 0 || millis() - p.readingMs > READING_MAX_AGE_MS) continue;
      publishTelemetry(p.mqttName, p.reading);
    }
  }
}

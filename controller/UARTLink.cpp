#include "UARTLink.h"

// Hardware UART on D0 (RX) / D1 (TX), wired crossed to the gateway's D1 / D0.
// Serial (USB) stays free for the Serial Monitor.
static const long LINK_BAUD = 9600;

static HardwareSerial &uart = Serial0;

struct Setpoint {
  const char *name;
  float value;
};

static Setpoint setpoints[] = {
  {"TEMP", NAN},
  {"PH",   NAN},
  {"STIR", NAN},
};
static const uint8_t SETPOINT_COUNT = sizeof(setpoints) / sizeof(setpoints[0]);

static Setpoint *findSetpoint(const char *name) {
  for (uint8_t i = 0; i < SETPOINT_COUNT; i++) {
    if (strcmp(setpoints[i].name, name) == 0) return &setpoints[i];
  }
  return NULL;
}

void UARTLinkBegin() {
  uart.begin(LINK_BAUD);
  // Ask the gateway for the current setpoints (in case it booted first)
  uart.println("READY");
  Serial.println("[sent] READY");
}

float getSetpoint(const char *name) {
  Setpoint *sp = findSetpoint(name);
  return sp ? sp->value : NAN;
}

void setSetpoint(const char *name, float value) {
  Setpoint *sp = findSetpoint(name);
  if (sp) sp->value = value;
}

static void printName(const char *name) {
  uart.print(name);
  uart.print(':');
  Serial.print("[sent] ");
  Serial.print(name);
  Serial.print(':');
}

void sendReading(const char *name, int value) {
  sendReading(name, (long)value);
}

void sendReading(const char *name, long value) {
  printName(name);
  uart.println(value);
  Serial.println(value);
}

void sendReading(const char *name, unsigned long value) {
  printName(name);
  uart.println(value);
  Serial.println(value);
}

void sendReading(const char *name, float value) {
  printName(name);
  uart.println(value);
  Serial.println(value);
}

// Handles "SET:NAME:value". Anything else is just printed.
static void handleLine(char *line) {
  Serial.print("[gateway] ");
  Serial.println(line);

  if (strncmp(line, "SET:", 4) != 0) return;

  char *name = line + 4;
  char *sep = strchr(name, ':');
  if (!sep) return;
  *sep = '\0';
  char *valueStr = sep + 1;

  char *end;
  float value = (float)strtod(valueStr, &end);
  if (end == valueStr) {
    Serial.println("  -> bad setpoint value, ignored");
    return;
  }

  Setpoint *sp = findSetpoint(name);
  if (!sp) {
    Serial.println("  -> unknown setpoint name, ignored");
    return;
  }
  sp->value = value;

  // Confirm so the gateway stops resending it
  uart.print("ACK:");
  uart.print(name);
  uart.print(':');
  uart.println(value);
  Serial.print("[sent] ACK:");
  Serial.print(name);
  Serial.print(':');
  Serial.println(value);
}

void UARTLinkCheckIncoming() {
  static char buffer[64];
  static uint8_t len = 0;

  while (uart.available()) {
    char c = uart.read();
    if (c == '\r') continue;

    if (c == '\n') {
      buffer[len] = '\0';
      if (len > 0) handleLine(buffer);
      len = 0;
    } else if (len < sizeof(buffer) - 1) {
      buffer[len++] = c;
    }
  }
}

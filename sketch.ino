#include <WiFi.h>
#include <PubSubClient.h>

// ---------- Config ----------
const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASS = "";
const char* MQTT_HOST = "broker.hivemq.com";
const int   MQTT_PORT = 1883;
const char* TOPIC     = "nikhil-railway-7391/distance";

const uint8_t TRIG = 5, ECHO = 18, BUTTON = 4;

const unsigned long SAMPLE_MS       = 1000;
const unsigned long WIFI_TRY_MS     = 10000;   // first WiFi attempt timeout
const unsigned long BACKOFF_MIN_MS  = 5000;
const unsigned long BACKOFF_MAX_MS  = 60000;
const int  FLUSH_PER_LOOP = 5;

// ---------- Ring buffer ----------
struct Reading { uint32_t t; int16_t cm; };
const int BUF_SIZE = 50;
Reading buf[BUF_SIZE];
int head = 0, tail = 0, count = 0;

void bufPush(const Reading& r) {
  buf[head] = r;
  head = (head + 1) % BUF_SIZE;
  if (count == BUF_SIZE) tail = (tail + 1) % BUF_SIZE;  // full: drop the oldest
  else count++;
}
bool bufPeek(Reading& r) { if (!count) return false; r = buf[tail]; return true; }
void bufPop() { tail = (tail + 1) % BUF_SIZE; count--; }

// ---------- State ----------
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);

bool simulateOffline = false;
unsigned long lastSample = 0;
unsigned long lastButtonMs = 0;
bool lastButtonState = HIGH;

bool wifiStarted = false;
unsigned long wifiStartedAt = 0, wifiTimeout = WIFI_TRY_MS;
unsigned long nextMqtt = 0, mqttBackoff = BACKOFF_MIN_MS;

// ---------- Sensor ----------
int readCm() {
  digitalWrite(TRIG, LOW);  delayMicroseconds(2);
  digitalWrite(TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  long us = pulseIn(ECHO, HIGH, 25000);   // 25 ms timeout
  return us == 0 ? 999 : us / 58;         // no echo = nothing in range
}

// ---------- Button: toggles simulated outage ----------
void handleButton(unsigned long now) {
  bool s = digitalRead(BUTTON);
  if (lastButtonState == HIGH && s == LOW && now - lastButtonMs > 250) {
    lastButtonMs = now;
    simulateOffline = !simulateOffline;
    Serial.println(simulateOffline ? ">>> NETWORK DOWN (simulated)" : ">>> NETWORK RESTORED");
    if (!simulateOffline) {              // retry immediately
      wifiStarted = false;
      wifiTimeout = WIFI_TRY_MS;
      nextMqtt = 0;
      mqttBackoff = BACKOFF_MIN_MS;
    }
  }
  lastButtonState = s;
}

// ---------- Reconnect with backoff (non-blocking) ----------
void maintainConnection(unsigned long now) {
  if (simulateOffline) {
    if (mqtt.connected()) mqtt.disconnect();
    if (WiFi.status() == WL_CONNECTED) WiFi.disconnect();
    wifiStarted = false;
    return;
  }

  // --- WiFi ---
  if (WiFi.status() != WL_CONNECTED) {
    if (!wifiStarted || now - wifiStartedAt >= wifiTimeout) {
      Serial.printf("WiFi connecting (timeout %lu s)\n", wifiTimeout / 1000);
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASS, 6);   // channel 6 = fast on Wokwi
      wifiStarted = true;
      wifiStartedAt = now;
      wifiTimeout = min(wifiTimeout * 2, BACKOFF_MAX_MS);
    }
    return;
  }

  if (wifiStarted) {                          // just connected
    wifiStarted = false;
    wifiTimeout = WIFI_TRY_MS;
    nextMqtt = 0;
    Serial.print("WiFi connected, IP: ");
    Serial.println(WiFi.localIP());
  }

  // --- MQTT ---
  if (!mqtt.connected() && now >= nextMqtt) {
    String id = "railway-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    Serial.println("MQTT connecting...");
    if (mqtt.connect(id.c_str())) {
      Serial.println("MQTT connected");
      mqttBackoff = BACKOFF_MIN_MS;
    } else {
      Serial.printf("MQTT failed, rc=%d (retry in %lu s)\n", mqtt.state(), mqttBackoff / 1000);
      nextMqtt = now + mqttBackoff;
      mqttBackoff = min(mqttBackoff * 2, BACKOFF_MAX_MS);
    }
  }
}

// ---------- Publish buffered readings, oldest first ----------
void flushBuffer(unsigned long now) {
  if (!mqtt.connected()) return;
  Reading r;
  for (int i = 0; i < FLUSH_PER_LOOP && bufPeek(r); i++) {
    char payload[80];
    bool late = (now - r.t) > 2 * SAMPLE_MS;
    snprintf(payload, sizeof(payload),
             "{\"t\":%lu,\"cm\":%d,\"buffered\":%s}",
             (unsigned long)r.t, r.cm, late ? "true" : "false");
    if (mqtt.publish(TOPIC, payload)) {
      bufPop();                          // remove only after a successful publish
      Serial.printf("Sent %s  (left in buffer: %d)\n", payload, count);
    } else {
      break;                             // keep it, try again next loop
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG, OUTPUT);
  pinMode(ECHO, INPUT);
  pinMode(BUTTON, INPUT_PULLUP);
  WiFi.mode(WIFI_STA);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setSocketTimeout(3);
}

void loop() {
  unsigned long now = millis();

  handleButton(now);
  maintainConnection(now);
  if (mqtt.connected()) mqtt.loop();

  if (now - lastSample >= SAMPLE_MS) {
    lastSample += SAMPLE_MS;
    Reading r = { (uint32_t)now, (int16_t)readCm() };
    bufPush(r);                          // always buffer first
    if (!mqtt.connected()) Serial.printf("Offline - buffered %d reading(s)\n", count);
  }

  flushBuffer(now);
}

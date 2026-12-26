#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <time.h>
#include <math.h>
#include "ca_cert.h"  // Same public ROOT_CA as Node 2

// Sentinel AI - Step 19: receive, validate and aggregate.
// Only change the username if your EMQX Node 3 account differs.
const char* HOST = "a3364314.aka.eu-central-1.emqxsl.com";
const char* USER = "sentinel_node3";
const char* CLIENT_ID = "sentinel-node3-edge-wokwi";
const char* STATUS[] = {"sentinel/node1/status", "sentinel/node2/status"};
const char* DATA[] = {"sentinel/node1/telemetry", "sentinel/node2/telemetry"};
const char* NAME[] = {"node1", "node2"};
const char* FIRST[] = {"battery_temp", "current"};
const char* SECOND[] = {"voltage", "humidity"};
constexpr uint32_t MAX_AGE = 20000, LOCAL_AGE = 7500;
constexpr uint32_t SAMPLE_MS = 2500, RETRY_MS = 5000;

DHT dht(4, DHT22);
WiFiClientSecure tls;
PubSubClient mqtt(tls);
String password;
bool wifiUp = false, ntpStarted = false, clockReady = false;
bool session = false, attempted = false, dirty = true;
uint32_t lastWiFi = 0, lastTry = 0, lastPrint = 0;
uint32_t localAt = 0;
float ambient = NAN;
bool localOK = false;

// BEGIN aggregation logic
struct Source {
  bool online = false, valid = false;
  float a = 0, b = 0;
  uint32_t seq = 0, at = 0;
};
Source src[2];
float features[5];

bool inRange(float x, float lo, float hi) {
  return isfinite(x) && x >= lo && x <= hi;
}

bool pairOK(int i, float a, float b) {
  if (i == 0) return inRange(a,-55,125) && inRange(b,0,15);
  return inRange(a,0,20) && inRange(b,0,100);
}

const char* stateOf(int i, uint32_t now) {
  if (!src[i].online) return "OFFLINE/UNKNOWN";
  if (!src[i].valid) return "WAITING/INVALID";
  if (now - src[i].at > MAX_AGE) return "STALE";
  return "FRESH";
}

bool aggregate(uint32_t now) {
  for (float &x : features) x = NAN;
  if (!session || !localOK || now - localAt > LOCAL_AGE ||
      !inRange(ambient,-40,80)) return false;
  for (int i = 0; i < 2; i++) {
    const Source &s = src[i];
    if (!s.online || !s.valid || now - s.at > MAX_AGE ||
        !pairOK(i,s.a,s.b)) return false;
  }
  features[0] = src[0].a; // battery temperature, C
  features[1] = src[0].b; // voltage, V
  features[2] = src[1].a; // simulated current, A
  features[3] = src[1].b; // relative humidity, %
  features[4] = ambient;  // ambient temperature, C
  return true;
}
// END aggregation logic

void resetSession() {
  session = false;
  src[0] = Source{};
  src[1] = Source{};
  dirty = true;
}

void onMessage(char* topic, byte* payload, unsigned int length) {
  int i = -1;
  bool status = false;
  for (int k = 0; k < 2; k++) {
    if (!strcmp(topic, STATUS[k])) { i = k; status = true; break; }
    if (!strcmp(topic, DATA[k])) { i = k; break; }
  }
  if (i < 0) return;
  dirty = true;
  Source &s = src[i];
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload, length);
  if (err || strcmp(doc["node"] | "", NAME[i])) {
    s.valid = false;
    if (status) s.online = false;
    Serial.printf("[REJECT] %s: JSON or node ID\n", topic);
    return;
  }
  if (status) {
    s.online = !strcmp(doc["status"] | "", "online");
    s.valid = false; // wait for a new sample after any status transition
    Serial.printf("[STATUS] %s %s\n", NAME[i],
                  s.online ? "online" : "offline/unknown");
    return;
  }
  if (!s.online) {
    Serial.printf("[WAIT] %s needs online status\n", NAME[i]);
    return;
  }
  if (!doc[FIRST[i]].is<float>() || !doc[SECOND[i]].is<float>() ||
      !doc["seq"].is<uint32_t>()) {
    s.valid = false;
    Serial.printf("[REJECT] %s: missing or invalid fields\n", NAME[i]);
    return;
  }
  float a = doc[FIRST[i]].as<float>();
  float b = doc[SECOND[i]].as<float>();
  uint32_t seq = doc["seq"].as<uint32_t>();
  if (!pairOK(i,a,b) || seq == 0) {
    s.valid = false;
    Serial.printf("[REJECT] %s: range or seq\n", NAME[i]);
    return;
  }
  if (s.valid && seq <= s.seq) {
    Serial.printf("[IGNORE] %s: old or duplicate seq\n", NAME[i]);
    return;
  }
  s.a = a; s.b = b; s.seq = seq; s.at = millis(); s.valid = true;
  Serial.printf("[RX] %s seq=%lu %s=%.2f %s=%.2f\n",
    NAME[i], (unsigned long)seq, FIRST[i], a, SECOND[i], b);
}

void serviceNetwork() {
  if (WiFi.status() != WL_CONNECTED) {
    if (wifiUp) {
      Serial.println("[WiFi] Lost connection");
      tls.stop(); resetSession(); wifiUp = false; attempted = false;
    }
    if (millis() - lastWiFi >= 15000) {
      lastWiFi = millis(); WiFi.reconnect();
    }
    return;
  }
  if (!wifiUp) {
    wifiUp = true;
    Serial.println("[WiFi] Connected");
  }
  if (!ntpStarted) {
    configTime(0,0,"pool.ntp.org","time.google.com");
    ntpStarted = true;
    Serial.println("[NTP] Synchronizing clock...");
  }
  if (!clockReady) {
    if (time(nullptr) < 1700000000) return;
    clockReady = true;
    Serial.println("[NTP] Clock ready");
    Serial.println("[MQTT] Enter Node 3 password in Serial Monitor");
  }
  if (!password.length()) {
    if (Serial.available()) {
      password = Serial.readStringUntil('\n');
      if (password.endsWith("\r")) password.remove(password.length()-1);
      if (password.length()) Serial.println("[MQTT] Password received");
    }
    return;
  }
  if (session && mqtt.connected() && mqtt.loop()) return;
  if (session) {

  Serial.println("==============================");
  Serial.println("[MQTT] Session lost");

  Serial.print("[DEBUG] MQTT State: ");
  Serial.println(mqtt.state());

  Serial.print("[DEBUG] WiFi Status: ");
  Serial.println(WiFi.status());

  Serial.print("[DEBUG] Signal Strength: ");
  Serial.print(WiFi.RSSI());
  Serial.println(" dBm");

  Serial.print("[DEBUG] Uptime: ");
  Serial.print(millis() / 1000);
  Serial.println(" seconds");

  Serial.println("==============================");

  resetSession();
  tls.stop();
}
  if (attempted && millis() - lastTry < RETRY_MS) return;
  attempted = true;
  Serial.println("[TLS/MQTT] Connecting...");
  if (!mqtt.connect(CLIENT_ID, USER, password.c_str())) {
    int rc = mqtt.state();
    Serial.printf("[MQTT] Failed rc=%d\n", rc);
    tls.stop(); lastTry = millis();
    if (rc == 4 || rc == 5) {
      password = "";
      Serial.println("[MQTT] Check Node 3 account, then re-enter password");
    }
    return;
  }
  Serial.println("[TLS/MQTT] Connected with CA verification");
  resetSession();
  bool ok = true;
  for (int i=0;i<2;i++) ok &= mqtt.subscribe(STATUS[i],1);
  for (int i=0;i<2;i++) ok &= mqtt.subscribe(DATA[i],1);
  if (!ok) {
    Serial.println("[MQTT] Subscription send failed");
    mqtt.disconnect(); lastTry = millis(); return;
  }
  session = true;
  Serial.println("[MQTT] 4 subscription requests sent");
}

void setup() {
  Serial.begin(115200);
  Serial.setTimeout(1000);
  Serial.println("\nSentinel AI - Node 3 - Step 19");
  dht.begin(); localAt = millis();
  tls.setCACert(ROOT_CA);
  mqtt.setServer(HOST,8883);
  mqtt.setCallback(onMessage);
  mqtt.setBufferSize(512);
// MQTT connection stability test
mqtt.setKeepAlive(60);
mqtt.setSocketTimeout(15);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin("Wokwi-GUEST","",6);
  lastWiFi = millis();
  Serial.println("[WiFi] Connecting to Wokwi-GUEST");
}

void loop() {
  serviceNetwork();
  if (millis() - localAt >= SAMPLE_MS) {
    ambient = dht.readTemperature();
    localAt = millis();
    localOK = inRange(ambient,-40,80);
    dirty = true;
  }
  uint32_t now = millis();
  if (dirty || now - lastPrint >= 2500) {
    dirty = false; lastPrint = now;
    bool ready = aggregate(now);
    Serial.printf("[STATE] node1=%s node2=%s ambient=%.2f C\n",
                  stateOf(0,now),stateOf(1,now),ambient);
    if (ready) {
      Serial.printf("[READY 5/5] X=[%.2f, %.2f, %.2f, %.2f, %.2f]\n",
        features[0],features[1],features[2],features[3],features[4]);
    } else {
      Serial.println("[BLOCKED] Waiting for fresh valid data");
    }
  }
  delay(10);
}

// SentinelAI - Step 32: MQTT data age, native ANN latency, memory diagnostics.
// Copy the actual Template ID (starts with TMPL) from Blynk.Console.
// Never put a device Auth Token or MQTT password in this file.
#define BLYNK_TEMPLATE_ID "TMPL6lV2zCSox"
#define BLYNK_TEMPLATE_NAME "SentinelAI Battery Monitoring"
#define BLYNK_PRINT Serial

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <time.h>
#include <math.h>
#include "ca_cert.h"  // Existing EMQX public CA certificate
#include "edge_inference.h"
#include <BlynkSimpleEsp32_SSL.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

// Existing MQTT receive, validate and aggregate logic.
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
// Demo cadence: normal updates every 15 s; status/class changes sooner.
// Minimum 3 s between complete cloud updates, without blocking MQTT.
constexpr uint32_t CLOUD_PERIOD_MS = 15000, CLOUD_MIN_MS = 3000;
constexpr uint32_t CLOUD_RETRY_MS = 20000, CLOUD_CONNECT_MS = 15000;
// Step 32: independent V9 cadence; V10 piggybacks on existing cloud updates.
constexpr uint32_t AGE_REPORT_MS = 5000, MEMORY_REPORT_MS = 10000;
constexpr float AGE_DISPLAY_MAX_S = 60.0f;
constexpr uint32_t PERF_BATCH = 100;
// Float32 numerical payload of the trained 5-32-16-7 ANN + scaler.
// This is not the complete firmware size or runtime RAM usage.
constexpr size_t MODEL_PARAMS = 5*32 + 32 + 32*16 + 16 + 16*7 + 7;
constexpr size_t SCALER_PARAMS = 2*5;
static_assert(sizeof(float) == 4, "Expected float32 on ESP32");
constexpr size_t MODEL_NUMERIC_BYTES =
    (MODEL_PARAMS + SCALER_PARAMS) * sizeof(float);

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

// Step 32: main loop owns these observations. Do not reset on MQTT reconnect;
// keep elapsed time since the last accepted sample, even during node loss.
uint32_t lastAcceptedAt[2] = {0, 0};
bool seenAccepted[2] = {false, false};
uint32_t perfCount = 0, perfMin = UINT32_MAX, perfMax = 0;
uint64_t perfSum = 0;
uint32_t lastMemory = 0;

static void recordInference(uint32_t elapsedUs) {
  ++perfCount;
  if (elapsedUs < perfMin) perfMin = elapsedUs;
  if (elapsedUs > perfMax) perfMax = elapsedUs;
  perfSum += elapsedUs;
  if (perfCount % 10 == 0) {
    double mean = (double)perfSum / perfCount;
    Serial.printf("[PERF] n=%lu | last=%lu us | min=%lu us | mean=%.2f us | max=%lu us\n",
        (unsigned long)perfCount, (unsigned long)elapsedUs,
        (unsigned long)perfMin, mean, (unsigned long)perfMax);
    if (perfCount == PERF_BATCH) {
      Serial.printf("[PERF 100] mean=%.2f us | max=%lu us | mean/sample=%.4f%%\n",
          mean, (unsigned long)perfMax, mean / (SAMPLE_MS * 1000.0) * 100.0);
      perfCount = 0; perfMin = UINT32_MAX; perfMax = 0; perfSum = 0;
    }
  }
}

static void printMemory(const char* phase) {
  uint32_t total = ESP.getHeapSize();
  uint32_t freeNow = ESP.getFreeHeap();
  uint32_t minFree = ESP.getMinFreeHeap();
  uint32_t used = total >= freeNow ? total - freeNow : 0;
  Serial.printf("[MEMORY] %s | heap_total=%lu B | free=%lu B | used_approx=%lu B | min_free=%lu B\n",
      phase, (unsigned long)total, (unsigned long)freeNow,
      (unsigned long)used, (unsigned long)minFree);
}

// BEGIN cloud bridge: only loop() writes this mailbox; only the Blynk
// task runs the Blynk library. Queue copies the snapshot by value.
enum class CloudState : uint8_t {
  MQTT_OFFLINE, WAITING, INVALID_LOCAL, STALE, INFERENCE_ERROR, READY
};

struct CloudSnapshot {
  CloudState state;
  float x[5];
  int classId;
  uint32_t createdAt;
  uint32_t validForMs;
  uint32_t rxAt[2];
  bool rxSeen[2];
  uint32_t inferenceUs;
};

QueueHandle_t cloudQueue = nullptr;
bool cloudPrompted = false, cloudTaskStarted = false;
static char blynkToken[80] = "";

// Explicit declarations keep Arduino's auto-prototype generation safe.
static const char* cloudStateName(CloudState state);
static CloudState snapshotState(const CloudSnapshot& snap, uint32_t now);
static void queueInvalid(CloudState state);
static void copyRxTimes(CloudSnapshot& snap);
static float ageSeconds(const CloudSnapshot& snap, int i, uint32_t now);
static void sendAge(const CloudSnapshot& snap);
static CloudState blockedReason(uint32_t now);
static void sendCloud(const CloudSnapshot& snap, CloudState state);

static const char* cloudStateName(CloudState state) {
  switch (state) {
    case CloudState::MQTT_OFFLINE: return "MQTT_OFFLINE";
    case CloudState::WAITING: return "WAITING_FOR_DATA";
    case CloudState::INVALID_LOCAL: return "LOCAL_SENSOR_INVALID";
    case CloudState::STALE: return "DATA_STALE";
    case CloudState::INFERENCE_ERROR: return "INFERENCE_ERROR";
    case CloudState::READY: return "READY_5/5";
  }
  return "WAITING_FOR_DATA";
}

static CloudState snapshotState(const CloudSnapshot& snap, uint32_t now) {
  if (snap.state == CloudState::READY &&
      now - snap.createdAt > snap.validForMs) {
    return CloudState::STALE;
  }
  return snap.state;
}

// Keep both accepted timestamps in the same by-value mailbox as the data.
static void copyRxTimes(CloudSnapshot& snap) {
  for (int i=0; i<2; ++i) {
    snap.rxAt[i] = lastAcceptedAt[i];
    snap.rxSeen[i] = seenAccepted[i];
  }
}
static float ageSeconds(const CloudSnapshot& snap, int i, uint32_t now) {
  if (!snap.rxSeen[i]) return -1.0f;
  return (now - snap.rxAt[i]) / 1000.0f;
}
// Called only by Blynk worker, even if inference is blocked.
// V9 reports elapsed time since the older last accepted MQTT sample.
// -1 = at least one source never received; 60 = 60 s or more.
static void sendAge(const CloudSnapshot& snap) {
  uint32_t now = millis();
  float a1 = ageSeconds(snap, 0, now);
  float a2 = ageSeconds(snap, 1, now);
  float age = (a1 < 0 || a2 < 0) ? -1.0f : (a1 > a2 ? a1 : a2);
  float shown = age > AGE_DISPLAY_MAX_S ? AGE_DISPLAY_MAX_S : age;
  Blynk.virtualWrite(V9, shown);
  Serial.printf("[NETWORK] node1_age=%.2f s | node2_age=%.2f s | max_age=%.2f s | V9=%.2f s\n",
                a1, a2, age, shown);
}

static void queueInvalid(CloudState state) {
  if (!cloudQueue) return;
  CloudSnapshot snap{};
  snap.state = state;
  snap.classId = -1;
  snap.createdAt = millis();
  copyRxTimes(snap);
  xQueueOverwrite(cloudQueue, &snap);
}

// Determine the reason for aggregate() returning false.
static CloudState blockedReason(uint32_t now) {
  if (!session) return CloudState::MQTT_OFFLINE;
  if (!localOK) return CloudState::INVALID_LOCAL;
  if (now - localAt > LOCAL_AGE) return CloudState::STALE;
  for (int i = 0; i < 2; i++) {
    if (!src[i].online || !src[i].valid) return CloudState::WAITING;
    if (now - src[i].at > MAX_AGE) return CloudState::STALE;
  }
  return CloudState::WAITING;
}

// Only called after aggregate() and successful native inference.
static void queueReady(int classId, uint32_t now, uint32_t inferenceUs) {
  if (!cloudQueue) return;
  CloudSnapshot snap{};
  snap.state = CloudState::READY;
  snap.classId = classId;
  snap.createdAt = now;
  snap.inferenceUs = inferenceUs;
  copyRxTimes(snap);
  // Snapshot expires as soon as ANY of its five features expires.
  // aggregate(now) already checked these ages, so no unsigned underflow.
  snap.validForMs = LOCAL_AGE - (now - localAt);
  for (int i = 0; i < 2; i++) {
    uint32_t remaining = MAX_AGE - (now - src[i].at);
    if (remaining < snap.validForMs) snap.validForMs = remaining;
  }
  for (int i = 0; i < 5; i++) snap.x[i] = features[i];
  xQueueOverwrite(cloudQueue, &snap);
}

// The Blynk task alone calls this. The writes are sequential,
// not an atomic cloud transaction. V7 communicates validity.
static void sendCloud(const CloudSnapshot& snap, CloudState state) {
  if (state == CloudState::READY) {
    Blynk.virtualWrite(V0, snap.x[0]);
    Blynk.virtualWrite(V1, snap.x[1]);
    Blynk.virtualWrite(V2, snap.x[2]);
    Blynk.virtualWrite(V3, snap.x[3]);
    Blynk.virtualWrite(V4, snap.x[4]);
    Blynk.virtualWrite(V5, sentinel_ai::CLASS_NAMES[snap.classId]);
    Blynk.virtualWrite(V6, snap.classId);
    Blynk.virtualWrite(V7, cloudStateName(state));
    Blynk.virtualWrite(V10, snap.inferenceUs);
    Serial.printf("[BLYNK] UPDATE SENT: %.2f,%.2f,%.2f,%.2f,%.2f | %s | class=%d | %s\n",
        snap.x[0], snap.x[1], snap.x[2], snap.x[3], snap.x[4],
        sentinel_ai::CLASS_NAMES[snap.classId], snap.classId, cloudStateName(state));
  } else {
    // Keep the last valid numeric values/history; do not fabricate zeros.
    Blynk.virtualWrite(V7, cloudStateName(state));
    Blynk.virtualWrite(V5, "NO_VALID_DATA");
    Blynk.virtualWrite(V6, -1);
    Blynk.virtualWrite(V10, -1);
    Serial.printf("[BLYNK] UPDATE SENT: NO_VALID_DATA | class=-1 | %s\n",
                  cloudStateName(state));
  }
}

static void blynkWorker(void* parameter) {
  (void)parameter;
  Blynk.config(blynkToken);  // Separate TLS client; reuse existing Wi-Fi.
  bool sent = false, wasOnline = false, tried = false;
  bool ageSent = false;
  uint32_t lastAgeSend = 0;
  CloudState lastState = CloudState::MQTT_OFFLINE;
  int lastClass = -1;
  uint32_t lastSend = 0, lastTryCloud = 0, lastLog = 0;

  for (;;) {
    if (WiFi.status() != WL_CONNECTED || time(nullptr) < 1700000000) {
      if (Blynk.connected()) Blynk.disconnect();
      if (wasOnline) Serial.println("[BLYNK] STATUS: OFFLINE");
      wasOnline = false;
      sent = false;
      ageSent = false;
      tried = false;
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    }

    if (!Blynk.connected()) {
      if (wasOnline) Serial.println("[BLYNK] STATUS: OFFLINE");
      wasOnline = false;
      sent = false;
      ageSent = false;

      if (tried && millis() - lastTryCloud < CLOUD_RETRY_MS) {
        vTaskDelay(pdMS_TO_TICKS(100));
        continue;
      }
      tried = true;
      Serial.println("[BLYNK] Connecting TLS...");
      bool ok = Blynk.connect(CLOUD_CONNECT_MS);
      lastTryCloud = millis();
      if (!ok) {
        Blynk.disconnect();
        Serial.println("[BLYNK] CONNECTION: FAILED (retry later)");
        vTaskDelay(pdMS_TO_TICKS(100));
        continue;
      }
      wasOnline = true;
      Serial.println("[BLYNK] CONNECTION: PASS");
      Serial.printf("[MEMORY] Free heap: %u bytes\n",
                    (unsigned)ESP.getFreeHeap());
    }

    Blynk.run();
    if (!Blynk.connected()) {
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }

    CloudSnapshot snap{};
    if (xQueuePeek(cloudQueue, &snap, 0) == pdTRUE) {
      uint32_t now = millis();
      CloudState state = snapshotState(snap, now);
      int classId = state == CloudState::READY ? snap.classId : -1;
      bool changed = !sent || state != lastState || classId != lastClass;
      bool periodic = state == CloudState::READY &&
                      now - lastSend >= CLOUD_PERIOD_MS;
      if ((!sent || now - lastSend >= CLOUD_MIN_MS) &&
          (changed || periodic)) {
        sendCloud(snap, state);
        lastSend = millis();
        lastState = state;
        lastClass = classId;
        sent = Blynk.connected();
        if (sent && state == CloudState::READY) {
          Serial.printf("[PERF CLOUD] V10=%lu us\n", (unsigned long)snap.inferenceUs);
        }
      }
      // Independent heartbeat so V9 rises during data loss, even when
      // there are no new valid measurements. At most one extra pin write.
      if (Blynk.connected() &&
          (!ageSent || millis() - lastAgeSend >= AGE_REPORT_MS)) {
        sendAge(snap);
        lastAgeSend = millis();
        ageSent = Blynk.connected();
      }
    }

    if (millis() - lastLog >= 10000) {
      lastLog = millis();
      Serial.printf("[BLYNK] STATUS: %s | heap=%u bytes\n",
        Blynk.connected() ? "ONLINE" : "OFFLINE",
        (unsigned)ESP.getFreeHeap());
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

// Non-blocking Serial line reader, shared by the two credential prompts.
// User presses Enter after each secret. Secrets are never printed.
static bool readCredential(String& result) {
  static char line[128];
  static size_t used = 0;
  static bool overflow = false;
  while (Serial.available()) {
    int c = Serial.read();
    if (c < 0) break;
    if (c == '\r') continue;
    if (c == '\n') {
      line[used] = '\0';
      result = overflow ? String("") : String(line);
      if (overflow) Serial.println("[INPUT] Too long; enter again");
      memset(line, 0, sizeof(line));
      used = 0;
      overflow = false;
      return result.length() > 0;
    }
    if (used < sizeof(line) - 1) line[used++] = (char)c;
    else overflow = true;
  }
  return false;
}

// Prompt only AFTER the first successful MQTT connection. MQTT keeps
// working even if the user never enters a Blynk token.
static void serviceBlynkCredentials() {
  if (cloudTaskStarted || !cloudQueue || !password.length()) return;
  if (!cloudPrompted) {
    if (!session) return;
    cloudPrompted = true;
    Serial.println("[BLYNK] Enter new Auth Token, then press Enter");
  }
  String token;
  if (!readCredential(token)) return;
  token.trim();
  if (!token.length() || token.length() >= sizeof(blynkToken)) {
    Serial.println("[BLYNK] Invalid token length; enter again");
    return;
  }
  token.toCharArray(blynkToken, sizeof(blynkToken));
  token = "";
  // ESP32 FreeRTOS stack argument is bytes. Task uses its own TLS client.
  BaseType_t result = xTaskCreate(blynkWorker, "BlynkTask", 16384,
                                  nullptr, 1, nullptr);
  if (result == pdPASS) {
    cloudTaskStarted = true;
    Serial.println("[BLYNK] Task started; token received");
  } else {
    memset(blynkToken, 0, sizeof(blynkToken));
    Serial.println("[BLYNK] Task creation FAILED; MQTT remains active");
    Serial.println("[BLYNK] Enter token again to retry");
  }
}
// END cloud bridge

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
  queueInvalid(CloudState::MQTT_OFFLINE);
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
  lastAcceptedAt[i] = s.at;
  seenAccepted[i] = true;
  Serial.printf("[RX] %s seq=%lu %s=%.2f %s=%.2f\n",
    NAME[i], (unsigned long)seq, FIRST[i], a, SECOND[i], b);
}

void serviceNetwork() {
  if (WiFi.status() != WL_CONNECTED) {
    if (wifiUp) {
      Serial.println("[WiFi] Lost connection");
      resetSession(); tls.stop(); wifiUp = false; attempted = false;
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
    if (readCredential(password)) {
      Serial.println("[MQTT] Password received");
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
    resetSession(); tls.stop();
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
      if (!cloudTaskStarted) cloudPrompted = false;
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
  Serial.println("\nSentinelAI - Step 32 - Edge AI Performance");
  Serial.printf("[MODEL] ANN=%u parameters | scaler=%u | float32_payload=%u B (%.3f KiB)\n",
      (unsigned)MODEL_PARAMS, (unsigned)SCALER_PARAMS,
      (unsigned)MODEL_NUMERIC_BYTES, MODEL_NUMERIC_BYTES / 1024.0);
  printMemory("BOOT");
  cloudQueue = xQueueCreate(1, sizeof(CloudSnapshot));
  if (cloudQueue) queueInvalid(CloudState::MQTT_OFFLINE);
  else Serial.println("[BLYNK] Queue creation FAILED; MQTT remains active");
  dht.begin(); localAt = millis();
  tls.setCACert(ROOT_CA);
  mqtt.setServer(HOST,8883);
  mqtt.setCallback(onMessage);
  mqtt.setBufferSize(512);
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
  serviceBlynkCredentials();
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
      // Measure only native prediction (including its preprocessing).
      // No Serial, MQTT or Blynk operations inside the timed interval.
      uint32_t t0 = micros();
      int classId = sentinel_ai::predict(features);
      uint32_t elapsedUs = micros() - t0;
      if (classId >= 0 && classId < sentinel_ai::OUTPUT_SIZE) {
        Serial.printf("[AI] Class ID: %d | Prediction: %s\n",
                      classId, sentinel_ai::CLASS_NAMES[classId]);
        Serial.printf("[COMPARE] %.9g,%.9g,%.9g,%.9g,%.9g,%d\n",
                      features[0], features[1], features[2], features[3],
                      features[4], classId);
        queueReady(classId, now, elapsedUs);
        recordInference(elapsedUs);
      } else {
        queueInvalid(CloudState::INFERENCE_ERROR);
        Serial.println("[AI] INFERENCE ERROR");
      }
    } else {
      queueInvalid(blockedReason(now));
      Serial.println("[BLOCKED] Waiting for fresh valid data");
    }
  }
  if (millis() - lastMemory >= MEMORY_REPORT_MS) {
    lastMemory = millis();
    printMemory(session ? "MQTT_ACTIVE" : "MQTT_NOT_CONNECTED");
  }
  delay(10);
}
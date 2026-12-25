
#include <DHT.h>
#include <math.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <time.h>
#include "ca_cert.h"

// ==============================
// SENSOR CONFIGURATION
// ==============================

const int DHT_PIN = 4;
const int CURRENT_PIN = 34;

#define DHT_TYPE DHT22

const float MAX_CURRENT = 20.0;
const float ADC_MAX = 4095.0;

DHT dhtSensor(DHT_PIN, DHT_TYPE);

// ==============================
// WIFI AND MQTT CONFIGURATION
// ==============================

const char* WIFI_SSID = "Wokwi-GUEST";

// EDIT 1: Copy the exact host from Node 1
const char* MQTT_HOST = "a3364314.aka.eu-central-1.emqxsl.com";
const int MQTT_PORT = 8883;

const char* MQTT_USERNAME = "sentinel_node2";
const char* MQTT_CLIENT_ID = "sentinel-node2-wokwi";

const char* TELEMETRY_TOPIC = "sentinel/node2/telemetry";
const char* STATUS_TOPIC = "sentinel/node2/status";

const char* ONLINE_PAYLOAD =
    "{\"node\":\"node2\",\"status\":\"online\"}";

const char* OFFLINE_PAYLOAD =
    "{\"node\":\"node2\",\"status\":\"offline\"}";

WiFiClientSecure secureClient;
PubSubClient mqtt(secureClient);

// ==============================
// CREDENTIALS AND SYSTEM STATE
// ==============================

String mqttPassword = "";

bool passwordReady = false;
bool wifiReady = false;
bool tlsVerified = false;
bool mqttAttempted = false;

// ==============================
// TIMING CONFIGURATION
// ==============================

const unsigned long SAMPLE_INTERVAL = 2500;
const unsigned long PUBLISH_INTERVAL = 5000;
const unsigned long RECONNECT_INTERVAL = 5000;

unsigned long lastSample = 0;
unsigned long lastPublish = 0;
unsigned long lastWiFiAttempt = 0;
unsigned long lastMQTTAttempt = 0;

unsigned long wifiStart = 0;
unsigned long sequenceNumber = 0;
// Controlled network failure test
const unsigned long TEST_DROP_DURATION = 30000;

bool testDropActive = false;
unsigned long testDropStart = 0;

// ==============================
// CURRENT CONVERSION
// ==============================

float readBatteryCurrent(int adcRaw) {
  return (adcRaw / ADC_MAX) * MAX_CURRENT;
}

// ==============================
// SENSOR VALIDATION
// ==============================

bool isHumidityValid(float humidity) {
  return isfinite(humidity)
         && humidity >= 0.0
         && humidity <= 100.0;
}

// ==============================
// PASSWORD INPUT
// ==============================

void readMQTTPassword() {

  if (!tlsVerified || passwordReady) {
    return;
  }

  if (Serial.available()) {

    mqttPassword = Serial.readStringUntil('\n');

    if (mqttPassword.endsWith("\r")) {
      mqttPassword.remove(mqttPassword.length() - 1);
    }

    if (mqttPassword.length() > 0) {
      passwordReady = true;
      mqttAttempted = false;

      Serial.println("[MQTT] Password received");
    }
  }
}

void serviceConnection() {
    if (testDropActive) {
    return;
  }

  // Check Wi-Fi connection
  if (WiFi.status() != WL_CONNECTED) {

    if (wifiReady) {
      Serial.println("[Recovery] WiFi disconnected");

      secureClient.stop();

      wifiReady = false;
      tlsVerified = false;
    }

    if (millis() - lastWiFiAttempt >= RECONNECT_INTERVAL) {

      lastWiFiAttempt = millis();
      wifiStart = millis();

      Serial.println("[Recovery] Reconnecting WiFi...");

      WiFi.reconnect();
    }

    return;
  }

  // Report successful Wi-Fi connection
  if (!wifiReady) {

    wifiReady = true;
    tlsVerified = false;
    mqttAttempted = false;

    Serial.println("[WiFi] Connection SUCCESS");

    Serial.print("[WiFi] IP Address: ");
    Serial.println(WiFi.localIP());

    Serial.print("[WiFi] Signal Strength: ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");

    Serial.print("[WiFi] Connection Time: ");
    Serial.print(millis() - wifiStart);
    Serial.println(" ms");

    Serial.println("[TLS] Synchronizing clock...");

    configTime(
      0,
      0,
      "pool.ntp.org",
      "time.google.com"
    );
  }

  // Wait for NTP clock synchronization
  if (time(nullptr) < 1700000000) {
    return;
  }

  // Maintain MQTT connection
  if (mqtt.connected()) {
    mqtt.loop();
    return;
  }

  if (tlsVerified && !passwordReady) {
    return;
  }

  // Limit connection retry frequency
  if (mqttAttempted &&
      millis() - lastMQTTAttempt < RECONNECT_INTERVAL) {
    return;
  }

  mqttAttempted = true;

  // Verify TLS certificate
  if (!tlsVerified) {

    Serial.println("[TLS] Clock Ready");
    Serial.println("[TLS] Verifying EMQX certificate...");

    unsigned long startTLS = millis();

    bool success = secureClient.connect(
      MQTT_HOST,
      MQTT_PORT
    );

    secureClient.stop();

    lastMQTTAttempt = millis();

    if (!success) {
      Serial.println("[TLS] Certificate/Connection FAILED");
      return;
    }

    tlsVerified = true;

    Serial.println("[TLS] Certificate Verification SUCCESS");
    Serial.println("[TLS] Test Secure Connection Established");

    Serial.print("[TLS] Connection Time: ");
    Serial.print(millis() - startTLS);
    Serial.println(" ms");

    if (!passwordReady) {
      Serial.println("[MQTT] Enter Node 2 password in Serial Monitor");
      return;
    }
  }

  if (!passwordReady) {
    return;
  }

  // Authenticate Node 2
  Serial.println("[MQTT] Authenticating Node 2...");

  unsigned long startMQTT = millis();

  bool connected = mqtt.connect(
    MQTT_CLIENT_ID,
    MQTT_USERNAME,
    mqttPassword.c_str(),
    STATUS_TOPIC,
    1,
    true,
    OFFLINE_PAYLOAD
  );

  lastMQTTAttempt = millis();

  if (connected) {

    Serial.println("[MQTT] Connection SUCCESS");

    Serial.print("[MQTT] Connection Time: ");
    Serial.print(millis() - startMQTT);
    Serial.println(" ms");

    // Publish retained online status
    if (mqtt.publish(STATUS_TOPIC, ONLINE_PAYLOAD, true)) {

      Serial.println("[MQTT] Online Status Published");

    } else {

      Serial.println("[MQTT] Status Publish FAILED");
      secureClient.stop();
    }

  } else {

    int errorCode = mqtt.state();

    Serial.print("[MQTT] Connection FAILED. Code: ");
    Serial.println(errorCode);

    // Allow password correction
    if (errorCode == 4 || errorCode == 5) {

      passwordReady = false;
      mqttPassword = "";

      Serial.println("[MQTT] Enter Node 2 password again");
    }
  }
}

void sampleAndPublish() {

  if (millis() - lastSample < SAMPLE_INTERVAL) {
    return;
  }

  lastSample = millis();

  // Read both sensors
  float humidity = dhtSensor.readHumidity();

  int adcRaw = analogRead(CURRENT_PIN);
  float current = readBatteryCurrent(adcRaw);

  Serial.print("ADC Raw: ");
  Serial.println(adcRaw);

  Serial.print("Battery Current: ");
  Serial.print(current, 2);
  Serial.println(" A");

  // Reject invalid sensor data
  if (!isHumidityValid(humidity)) {

    Serial.println("Humidity Sensor: ERROR");
    Serial.println("Data Status: INVALID");
    Serial.println("[MQTT] Invalid Sensor Data - Publish Skipped");
    Serial.println("------------------------------");

    return;
  }

  Serial.print("Humidity: ");
  Serial.print(humidity, 2);
  Serial.println(" %");

  Serial.println("Data Status: VALID");

  // Publish fresh valid measurements
 if (!testDropActive &&
    mqtt.connected() &&
    millis() - lastPublish >= PUBLISH_INTERVAL) {

    lastPublish = millis();

    sequenceNumber++;

    char payload[160];

    snprintf(
      payload,
      sizeof(payload),
      "{\"node\":\"node2\",\"current\":%.2f,"
      "\"humidity\":%.2f,\"seq\":%lu}",
      current,
      humidity,
      sequenceNumber
    );

    Serial.print("[MQTT] Payload: ");
    Serial.println(payload);

    unsigned long publishStart = millis();

    if (mqtt.publish(TELEMETRY_TOPIC, payload, false)) {

      Serial.println("[MQTT] Telemetry Publish SUCCESS");

    } else {

      Serial.println("[MQTT] Telemetry Publish FAILED");
    }

    Serial.print("[MQTT] Publish Time: ");
    Serial.print(millis() - publishStart);
    Serial.println(" ms");
  }

  Serial.println("------------------------------");
}

// Simulate an unexpected network failure
void readTestCommand() {

  if (!passwordReady || !Serial.available()) {
    return;
  }

  String command = Serial.readStringUntil('\n');
  command.trim();

  if (command == "TEST_DROP") {

    if (testDropActive || !mqtt.connected()) {
      Serial.println("[TEST] MQTT must be connected");
      return;
    }

    testDropActive = true;
    testDropStart = millis();

    Serial.println("[TEST] Simulating Network Failure");

    // Disable automatic Wi-Fi recovery temporarily
    WiFi.setAutoReconnect(false);

    // Close transport without MQTT DISCONNECT
    secureClient.stop();

    // Disconnect Wi-Fi without erasing credentials
    WiFi.disconnect(false, false);

    wifiReady = false;
    tlsVerified = false;
    mqttAttempted = false;

    Serial.println("[TEST] Network suspended for 30 seconds");
  }
}

// Restore network availability
void serviceTestDrop() {

  if (!testDropActive) {
    return;
  }

  if (millis() - testDropStart >= TEST_DROP_DURATION) {

    testDropActive = false;

    Serial.println("[TEST] Restoring Network");

    WiFi.setAutoReconnect(true);

    wifiStart = millis();
    lastWiFiAttempt = millis();

    WiFi.begin(WIFI_SSID, "", 6);
  }
}

void setup() {

  Serial.begin(115200);

  dhtSensor.begin();

  pinMode(CURRENT_PIN, INPUT);
  analogReadResolution(12);

  Serial.println("==============================");
  Serial.println("Sentinel AI - Node 2");
  Serial.println("Current and Humidity Monitoring");
  Serial.println("Secure MQTT Integration");
  Serial.println("==============================");

  // EDIT 2: Use the actual CA variable from Node 1
  secureClient.setCACert(ROOT_CA);

  secureClient.setHandshakeTimeout(15);

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setKeepAlive(15);
  mqtt.setSocketTimeout(5);
  mqtt.setBufferSize(256);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  Serial.println("[WiFi] Connecting to Wokwi-GUEST");

  wifiStart = millis();
  lastWiFiAttempt = millis();

  WiFi.begin(WIFI_SSID, "", 6);
}

void loop() {

  readMQTTPassword();

  readTestCommand();

  serviceTestDrop();

  serviceConnection();

  sampleAndPublish();

  delay(10);
}
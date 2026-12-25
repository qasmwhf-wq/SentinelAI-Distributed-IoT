
#include <time.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include "ca_cert.h"
#include <PubSubClient.h>

// Node 1 Pin Configuration
#define TEMP_PIN 4
#define VOLTAGE_PIN 34

// ADC and simulated battery range
const float ADC_MAX = 4095.0;
const float BATTERY_MAX = 15.0;

// Wi-Fi Configuration
const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASSWORD = "";

const unsigned long WIFI_TIMEOUT = 20000;

// Secure MQTT Broker Configuration
const char* MQTT_HOST = "a3364314.aka.eu-central-1.emqxsl.com";
const int MQTT_PORT = 8883;

WiFiClientSecure secureClient;

PubSubClient mqtt(secureClient);

const char* MQTT_CLIENT_ID = "sentinel-node1-wokwi";
const char* MQTT_USERNAME = "sentinel_node1";

const char* TELEMETRY_TOPIC = "sentinel/node1/telemetry";
const char* STATUS_TOPIC = "sentinel/node1/status";

unsigned long sequenceNumber = 0;
unsigned long lastPublish = 0;

const unsigned long PUBLISH_INTERVAL = 5000;

// Automatic Reconnection
String mqttPassword = "";

bool credentialsReady = false;
bool testDropActive = false;

unsigned long lastReconnectAttempt = 0;
unsigned long testDropStart = 0;

const unsigned long RECONNECT_INTERVAL = 5000;
const unsigned long TEST_DROP_DURATION = 20000;

bool tlsReady = false;

// DS18B20 initialization
OneWire oneWire(TEMP_PIN);
DallasTemperature sensors(&oneWire);

// Read battery temperature
float readBatteryTemperature() {
  sensors.requestTemperatures();
  return sensors.getTempCByIndex(0);
}

// Convert ADC reading to simulated voltage
float readBatteryVoltage(int adcRaw) {
  return (adcRaw / ADC_MAX) * BATTERY_MAX;
}


// Connect ESP32 to Wi-Fi
bool connectWiFi() {

  WiFi.mode(WIFI_STA);

  Serial.print("[WiFi] Connecting to ");
  Serial.println(WIFI_SSID);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD, 6);

  unsigned long startTime = millis();

  while (WiFi.status() != WL_CONNECTED) {

    if (millis() - startTime >= WIFI_TIMEOUT) {
      Serial.println();
      Serial.println("[WiFi] Connection FAILED");
      return false;
    }

    delay(250);
    Serial.print(".");
  }

  Serial.println();
  Serial.println("[WiFi] Connection SUCCESS");

  Serial.print("[WiFi] IP Address: ");
  Serial.println(WiFi.localIP());

  Serial.print("[WiFi] Signal Strength: ");
  Serial.print(WiFi.RSSI());
  Serial.println(" dBm");

  Serial.print("[WiFi] Connection Time: ");
  Serial.print(millis() - startTime);
  Serial.println(" ms");

  return true;
}


// Verify the EMQX server certificate
bool testTLS() {

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[TLS] WiFi unavailable");
    return false;
  }

  // Synchronize clock for certificate validation
  configTime(0, 0, "pool.ntp.org", "time.google.com");

  Serial.println("[TLS] Synchronizing clock...");

  unsigned long start = millis();

  while (time(nullptr) < 1735689600) {

    if (millis() - start >= 20000) {
      Serial.println("[TLS] Clock synchronization FAILED");
      return false;
    }

    delay(250);
  }

  Serial.println("[TLS] Clock Ready");

  secureClient.setCACert(ROOT_CA);
  secureClient.setHandshakeTimeout(15);

  Serial.println("[TLS] Verifying EMQX certificate...");

  start = millis();

  if (!secureClient.connect(MQTT_HOST, MQTT_PORT)) {
    Serial.println("[TLS] Connection FAILED");
    secureClient.stop();
    return false;
  }

  Serial.println("[TLS] Certificate Verification SUCCESS");
  Serial.println("[TLS] Secure Connection Established");

  Serial.print("[TLS] Connection Time: ");
  Serial.print(millis() - start);
  Serial.println(" ms");

  secureClient.stop();

  return true;
}



bool connectMQTT(const char* password) {

  Serial.println("[MQTT] Authenticating Node 1...");

  unsigned long start = millis();

  if (!mqtt.connect(
        MQTT_CLIENT_ID,
        MQTT_USERNAME,
        password,
        STATUS_TOPIC,
        1,
        true,
        "{\"node\":\"node1\",\"status\":\"offline\"}"
      )) {

    Serial.println("[MQTT] Authentication or Connection FAILED");

    Serial.print("[MQTT] Return Code: ");
    Serial.println(mqtt.state());

    return false;
  }

  Serial.println("[MQTT] Connection SUCCESS");

  Serial.print("[MQTT] Connection Time: ");
  Serial.print(millis() - start);
  Serial.println(" ms");

  bool statusSent = mqtt.publish(
    STATUS_TOPIC,
    "{\"node\":\"node1\",\"status\":\"online\"}",
    true
  );

  if (statusSent) {
    Serial.println("[MQTT] Online Status Published");
  } else {
    Serial.println("[MQTT] Status Publish FAILED");
  }

  return true;
}


// Publish valid battery telemetry using QoS 1
void publishTelemetry(float temperature, float voltage) {

  if (!mqtt.connected()) {
    return;
  }

  // Prevent invalid temperature data from reaching Edge AI
  if (temperature == DEVICE_DISCONNECTED_C ||
      !isfinite(temperature)) {

    Serial.println("[MQTT] Invalid Sensor Data - Publish Skipped");
    return;
  }

  sequenceNumber++;

  char payload[160];

  snprintf(
    payload,
    sizeof(payload),
    "{\"node\":\"node1\",\"battery_temp\":%.2f,"
    "\"voltage\":%.2f,\"seq\":%lu}",
    temperature,
    voltage,
    sequenceNumber
  );

  unsigned long start = millis();

  bool success = mqtt.publish(
  TELEMETRY_TOPIC,
  payload,
  false
);

  Serial.print("[MQTT] Payload: ");
  Serial.println(payload);

  if (success) {

    Serial.println("[MQTT] Telemetry Publish SUCCESS");

    Serial.print("[MQTT] Publish Time: ");
    Serial.print(millis() - start);
    Serial.println(" ms");

  } else {

    Serial.println("[MQTT] Telemetry Publish FAILED");
  }
}


// Automatic Wi-Fi and MQTT Recovery
void serviceConnection() {

  if (!tlsReady) {
    return;
  }

  // Read credentials or a test command
  if (Serial.available()) {

    String input = Serial.readStringUntil('\n');

    if (input.endsWith("\r")) {
      input.remove(input.length() - 1);
    }

    // Simulate an unexpected network interruption
    if (input == "TEST_DROP" && mqtt.connected()) {

      Serial.println("[TEST] Simulating Network Failure");

      secureClient.stop();

      WiFi.setAutoReconnect(false);
      WiFi.disconnect(false, false);

      testDropActive = true;
      testDropStart = millis();

      return;
    }

    // Store the MQTT password temporarily in RAM
    if (!mqtt.connected() &&
        input.length() > 0 &&
        input != "TEST_DROP" &&
        !testDropActive) {

      mqttPassword = input;
      credentialsReady = true;

      lastReconnectAttempt =
        millis() - RECONNECT_INTERVAL;
    }
  }

  // Keep the test outage active for 20 seconds
  if (testDropActive) {

    if (millis() - testDropStart < TEST_DROP_DURATION) {
      return;
    }

    testDropActive = false;

    lastReconnectAttempt =
      millis() - RECONNECT_INTERVAL;

    Serial.println("[Recovery] Starting Network Recovery");
  }

  // Recover Wi-Fi connection
  if (WiFi.status() != WL_CONNECTED) {

    if (millis() - lastReconnectAttempt >=
        RECONNECT_INTERVAL) {

      lastReconnectAttempt = millis();

      secureClient.stop();

      Serial.println("[Recovery] Reconnecting WiFi...");

      WiFi.begin(WIFI_SSID, WIFI_PASSWORD, 6);
    }

    return;
  }

  // Maintain the MQTT session
  if (mqtt.connected()) {
    mqtt.loop();
  }

  // Recover MQTT connection
  if (!mqtt.connected() && credentialsReady) {

    if (millis() - lastReconnectAttempt >=
        RECONNECT_INTERVAL) {

      lastReconnectAttempt = millis();

      secureClient.stop();

      Serial.println("[Recovery] Connecting MQTT...");

      bool connected = connectMQTT(
        mqttPassword.c_str()
      );

      if (connected) {

        Serial.println("[Recovery] MQTT Connection Ready");

      } else if (mqtt.state() == 4 ||
                 mqtt.state() == 5) {

        credentialsReady = false;
        mqttPassword = "";

        Serial.println("[MQTT] Check credentials and enter password again");
      }
    }
  }
}


void setup() {

  Serial.begin(115200);

  // Initialize temperature sensor
  sensors.begin();

  // Initialize ADC
  pinMode(VOLTAGE_PIN, INPUT);
  analogReadResolution(12);

  Serial.println("==============================");
  Serial.println("Sentinel AI - Node 1");
  Serial.println("Battery Monitoring");
  Serial.println("Wi-Fi Integration Test");
  Serial.println("==============================");

  // Establish Wi-Fi connection
  if (connectWiFi()) {
    Serial.println("[System] Network Ready");
  } else {
    Serial.println("[System] Local Monitoring Mode");
  }

  Serial.println("==============================");
  tlsReady = testTLS();
 if (tlsReady) {

  mqtt.setServer(MQTT_HOST, MQTT_PORT);

  mqtt.setKeepAlive(10);
  mqtt.setSocketTimeout(5);
  mqtt.setBufferSize(256);

  Serial.println("[MQTT] Enter Node 1 password in Serial Monitor");
}
}


void loop() {

  // Manage Wi-Fi and MQTT
  serviceConnection();

  // Read sensors
  float temperature = readBatteryTemperature();
  int adcRaw = analogRead(VOLTAGE_PIN);
  float voltage = readBatteryVoltage(adcRaw);

  // Local temperature monitoring
  if (temperature == DEVICE_DISCONNECTED_C) {
    Serial.println("Temperature Sensor: ERROR");
  } else {
    Serial.print("Battery Temperature: ");
    Serial.print(temperature, 2);
    Serial.println(" C");
  }

  Serial.print("ADC Raw: ");
  Serial.println(adcRaw);

  Serial.print("Battery Voltage: ");
  Serial.print(voltage, 2);
  Serial.println(" V");

  // Publish only while connected
  if (!testDropActive &&
      WiFi.status() == WL_CONNECTED &&
      mqtt.connected() &&
      millis() - lastPublish >= PUBLISH_INTERVAL) {

    lastPublish = millis();

    publishTelemetry(temperature, voltage);
  }

  Serial.println("------------------------------");

  delay(1000);
}

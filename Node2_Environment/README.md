\# Sentinel AI – Node 2

\## Current and Humidity Monitoring



\### Overview



Node 2 is an ESP32-based sensing node responsible for

monitoring simulated battery current and environmental

relative humidity in the Sentinel AI distributed IoT system.



\### Hardware Components



\- ESP32 DevKit C V4

\- DHT22 humidity sensor

\- Potentiometer

\- 10 kOhm pull-up resistor



\### Pin Configuration



| Component | ESP32 Pin |

|---|---|

| DHT22 VCC | 3V3 |

| DHT22 DATA | GPIO4 |

| DHT22 GND | GND |

| Potentiometer VCC | 3V3 |

| Potentiometer SIG | GPIO34 |

| Potentiometer GND | GND |



\### Current Conversion



Current (A) = (ADC Raw / 4095.0) \* 20.0



The 0–20 A range represents an assumed simulation range,

not a physical battery current rating.



\### Software Libraries



\- DHT sensor library

\- Adafruit Unified Sensor

\- PubSubClient

\- WiFi

\- WiFiClientSecure



\### Communication



\- MQTT over TLS

\- EMQX Cloud Broker

\- Port: 8883

\- JSON telemetry



\### MQTT Topics



\- sentinel/node2/telemetry

\- sentinel/node2/status



\### Reliability Features



\- Sensor data validation

\- Invalid telemetry prevention

\- Last Will and Testament (LWT)

\- Retained device status

\- Automatic Wi-Fi reconnection

\- Automatic MQTT reconnection

\- Runtime password entry

\- Network failure testing using TEST\_DROP



\### Operation Instructions



1\. Open the project in Wokwi.

2\. Start the simulation.

3\. Wait for Wi-Fi and TLS verification.

4\. Enter the Node 2 MQTT password in the Serial Monitor.

5\. Observe telemetry messages using MQTTX.



The MQTT password is entered at runtime and is not

hardcoded in the source code.



\### Testing



All planned Node 2 validation scenarios were reported

as successfully completed.



Testing evidence is available in:



Testing/Node2/



\### Project



SentinelAI-Distributed-IoT


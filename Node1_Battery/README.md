\# Sentinel AI – Node 1: Battery Monitoring



\## Overview



ESP32-based battery monitoring node developed using Wokwi simulation.



\## Features



\- DS18B20 battery temperature monitoring.

\- 12-bit ADC and simulated battery voltage measurement.

\- Secure MQTT communication using TLS.

\- MQTT authentication and JSON telemetry.

\- Last Will and Testament (LWT).

\- Automatic Wi-Fi and MQTT reconnection.

\- Sensor fault detection and invalid data filtering.

\- Connection and publishing performance measurements.



\## Libraries



\- OneWire

\- DallasTemperature

\- PubSubClient



\## Wokwi Project



https://wokwi.com/projects/484304422014344193



\## Security



The MQTT password is entered at runtime and temporarily stored in RAM. No password is embedded in the source code.



\## Validation



Functional tests and recovery evidence are available in `Testing/Node1`.




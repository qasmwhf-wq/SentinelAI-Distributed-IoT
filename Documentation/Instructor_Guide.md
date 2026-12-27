# SentinelAI | Instructor guide
**Palestine Polytechnic University** · Introduction to IoT-8602-2,1-1st26  
RahafNatsheh · 221053

[Project home](../README.md) · [Part A · Sensors and MQTT](Assignment2_Part_A.pdf) · [Part B · ML and Blynk](Assignment2_Part_B_Blynk.pdf) · [Review test captures](../Testing/Blynk/) · [Inspect Node 3](../Node3_EdgeAI/)

[Main report](Assignment2.pdf) · [Shared setup guide](SentinelAI_Setup_Guide.pdf) · [Part B lab book](SentinelAI_Colab_Labbook.pdf) · [Reconstructed notebook](../Machine_Learning/Training/SentinelAI_Dataset_Generation.ipynb)

For a full rebuild, use the setup guide, pp. 3–8 for the three boards and pp. 9–13 for Colab and Blynk. For a short demo, start on p. 14.

## Review without running the simulations

| Question | Report pages | Original observation |
|---|---|---|
| Did the cloud connection work before integration? | B 9–10 | [Standalone Blynk test](../Testing/Blynk/Step30/30A2_Blynk_Independent_Connection_Test_PASS.png) |
| Can an online device report invalid inputs? | B 11–12 | [Blocked](../Testing/Blynk/Step30/30F_Blynk_Invalid_Data_Inference_Blocked_PASS.png) · [Classification restored](../Testing/Blynk/Step32/32D6_Blynk_Network_Recovery_PASS.png) |
| Which cases were tested? | B 13–16 | Open section 2 for all seven images |
| Where are latency and freshness displayed? | B 17–21 | [Live labels](../Testing/Blynk/Step32/32C1_Blynk_Live_Performance_Monitoring_PASS.png) · [History](../Testing/Blynk/Step32/32D4_MQTT_Freshness_and_Automatic_Recovery_Chart_PASS.png) |
| What does inference cost? | B 23–24 | [100 calls](../Testing/Blynk/Step32/32E_TinyML_100_Inferences_Latency_Benchmark_PASS.png) · [Model storage](../Testing/Blynk/Step32/32F1_ANN_Model_Memory_Footprint.png) |

## Run the demonstration

Open each section to run a test or inspect the recorded evidence. The controls on this page do not send commands to the ESP32s.

<details open>
<summary><strong>1. Start the three Wokwi simulations</strong></summary>

1. Open [Node 1](https://wokwi.com/projects/484304422014344193), [Node 2](https://wokwi.com/projects/484358352295607297) and [Node 3](https://wokwi.com/projects/484371990489958401) in separate tabs. Stop any MQTTX publishers that use the same topics.
2. Start the two publishers. Enter their respective MQTT passwords privately when prompted. Check for successful publication.
3. Start Node 3 and enter its MQTT password. Look for four subscription requests, two FRESH sources and READY 5/5. If status is missing, restart the affected publisher while Node 3 is subscribed.
4. Observe local inference before entering the Blynk token. Then enter the token privately in the Node 3 serial input. Open the authorized [Blynk console](https://blynk.cloud/) and select **Devices → SentinelAI Node 3 Edge AI → Live**.
5. Compare the latest UPDATE SENT line with V0–V7. Allow a full 15-second update interval after readings settle.

Credentials are supplied privately by the project owner. For a review without credentials, use Part A, pp. 11–15 and Part B, pp. 9–24. The standalone Blynk test on Part B, p. 9 used the same project URL as Node 3. The current sketch may be the integrated version.

</details>

<details>
<summary><strong>2. Choose one of seven sensor tests</strong></summary>

Set Node 1 battery temperature and voltage, Node 2 current and humidity, and Node 3 ambient temperature. Start from the baseline for each row. Adjust the potentiometers using the serial readings. Click each class to inspect a recorded run. The targets below are repeatable examples. Individual gauge values may differ from the screenshots.

| Expected class | What to change from baseline |
|---|---|
| [0 NORMAL](../Testing/Blynk/Step31/31A1_Full_System_Normal_Operation_PASS.png) | Set 31.69°C, 12.61 V, 8 A, 50.5% RH and 25.4°C ambient |
| [1 LOW_VOLTAGE](../Testing/Blynk/Step31/31B1_Live_Sensor_Low_Voltage_Detection_PASS.png) | Set voltage to 9.50 V |
| [2 HIGH_VOLTAGE](../Testing/Blynk/Step31/31C1_Live_Sensor_High_Voltage_Detection_PASS.png) | Set voltage to 14.72 V |
| [3 OVERCURRENT](../Testing/Blynk/Step31/31D1_Live_Sensor_Overcurrent_Detection_PASS.png) | Set current to 18 A |
| [4 THERMAL_STRESS](../Testing/Blynk/Step31/31E1_Live_Sensor_Thermal_Stress_Detection_PASS.png) | Set battery temperature to 65°C |
| [5 ENVIRONMENTAL_STRESS](../Testing/Blynk/Step31/31F1_Live_Sensor_Environmental_Stress_PASS.png) | Set humidity to 95% |
| [6 MULTIPLE_FAULTS](../Testing/Blynk/Step31/31G1_Live_Sensor_Multiple_Faults_Detection_PASS.png) | Set battery temperature to 66.12°C, voltage to 12.55 V, current to 17.77 A and humidity to 90.5% |

**Pass** when all five readings agree to display precision, both predictions and IDs match the expected row, and V7 reads READY_5/5. [See Step 31](../Testing/Blynk/Step31/).

</details>

<details>
<summary><strong>3. Interrupt Node 2 and verify automatic recovery</strong></summary>

Keep Nodes 1 and 3 running. Stop Node 2 only. An offline message may block inference immediately. Otherwise wait more than 20 simulated seconds after the last accepted sample. Allow time for a dashboard refresh.

| Observe | Expected result |
|---|---|
| Loss | BLOCKED, NO_VALID_DATA, class −1 and V10 = −1 |
| Age | V9 reports the older accepted remote sample age, capped at 60 s. A status failure can block inference earlier. |
| Recovery | Restart Node 2, enter its password and wait for fresh data. Node 3 should resume classification without a restart. |

Use V7 to interpret retained gauges. V8 is instantaneous power in watts and may retain a previous value. [Review loss and recovery](../Testing/Blynk/Step30/).

</details>

<details>
<summary><strong>4. Verify the performance measurements</strong></summary>

Leave both sources publishing. Search the serial log for <code>[PERF] n=100</code>. Only successful calls count. The recorded Wokwi batch ranged from 122 to 658 µs with a mean of 504.52 µs. A new run can differ.

Compare BOOT, MQTT_ACTIVE before Blynk login, concurrent operation and recovery. The heap is shared by the entire application. The ANN and scaler contain 849 float32 values, or 3,396 bytes. [Inspect Step 32](../Testing/Blynk/Step32/).

</details>

<details>
<summary><strong>5. Trace the model from CSV to C++</strong></summary>

Open the [dataset](../Dataset/) and [Python materials](../Machine_Learning/). Follow the training split, scaler, validation checkpoint and independent test. Check the [exported header](../Node3_EdgeAI/model_weights.h) against the [native forward pass](../Node3_EdgeAI/edge_inference.h).

The model reproduced 2,026 of 2,100 synthetic labels. The float32 replay agreed with all 2,100 Python predictions, including the model’s errors. The seven Wokwi cases exercise deployment separately.

</details>

<details>
<summary><strong>6. Diagnose a mismatch</strong></summary>

| Symptom | First check |
|---|---|
| Blynk online but class −1 | Inspect V7, both source states and local DHT22 validity. |
| Correct serial class, old dashboard | Compare the last UPDATE SENT line with the live device and wait for the next push. |
| Voltage gauge works but history is empty | Confirm V1 history is enabled and its formula disabled. Wait for new samples. |
| MQTT session lost | Check the connection log, unique client IDs and subsequent resubscription. A reconnect attempt alone does not prove recovery. |
| V9 under 20 s but classification blocked | Check status flags, required new samples and the 7.5 s local limit. |

</details>

[Back to project home](../README.md) · [Read Part A](Assignment2_Part_A.pdf) · [Read Part B](Assignment2_Part_B_Blynk.pdf)

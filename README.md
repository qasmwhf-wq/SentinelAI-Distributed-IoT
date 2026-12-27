# SentinelAI | Distributed battery fault classification

[![SentinelAI project map showing the main report, appendices and instructor guide](Documentation/SentinelAI_Project_Map.png)](Documentation/SentinelAI_Project_Map.png)

**Assignment2 · Palestine Polytechnic University**  
Introduction to IoT-8602-2,1-1st26 · RahafNatsheh · 221053

Two simulated ESP32 publishers send four battery and environmental readings through EMQX Cloud. A third ESP32 adds ambient temperature, checks whether all five readings are usable and classifies the battery locally. Blynk displays the decision and its supporting measurements.

**[Start with Assignment2](Documentation/Assignment2.pdf)**  ·  **[Open the interactive instructor guide](Documentation/Instructor_Guide.md)**

**Reading order.** Start with the six-page main report. Open Appendix A for sensing and MQTT, then Appendix B for inference and Blynk. Use the lab book to reproduce Part B and the setup guide to run either part.

| Read the reports | What to look for |
|---|---|
| [Appendix A · Sensors, MQTT and Node 3](Documentation/Assignment2_Part_A.pdf) · 15 pages | Broker permissions, wiring, sensor failures, freshness and recovery |
| [Appendix B · Machine learning and Blynk](Documentation/Assignment2_Part_B_Blynk.pdf) · 25 pages | Python training, C++ inference, seven dashboard cases, chart history, timing and memory |
| [Part B companion · Colab Lab Book](Documentation/SentinelAI_Colab_Labbook.pdf) · 16 pages | [Reconstructed notebook](Machine_Learning/Training/SentinelAI_Dataset_Generation.ipynb), rule tests, dataset generation and model export |
| [Shared setup guide](Documentation/SentinelAI_Setup_Guide.pdf) · 14 pages | Wokwi, GPIO, broker configuration, MQTTX, Colab, Blynk and troubleshooting |

Part A, page 15 defines the feature order. Follow it into Part B, page 3 and the Colab Lab Book, page 4 to see how the same measurements become training columns.

Download the PDFs to use their linked menus in a PDF reader. The guide also links directly to the original screenshots.

## Follow one decision

1. [Node 1](https://wokwi.com/projects/484357041047025665) measures battery temperature and voltage. [Node 2](https://wokwi.com/projects/484358352295607297) supplies current and humidity.
2. [Node 3](https://wokwi.com/projects/484371990489958401) checks both remote pairs and its local temperature. A missing input blocks prediction.
3. Compare the [14.72 V case](Testing/Blynk/Step31/31C1_Live_Sensor_High_Voltage_Detection_PASS.png) with the [blocked state](Testing/Blynk/Step30/30F_Blynk_Invalid_Data_Inference_Blocked_PASS.png) and [restored classification](Testing/Blynk/Step32/32D6_Blynk_Network_Recovery_PASS.png).

## Recorded results

| Test | Result |
|---|---|
| Held-out synthetic data | 2,026 correct out of 2,100 (96.48%) |
| Float32 replay against Python | 2,100 matching decisions out of 2,100 |
| 100 simulated inferences | Mean 504.52 µs, range 122–658 µs |
| ANN parameters and scaler | 3,396 bytes of float32 values |

The tests describe a simulated system with synthetic labels. Real battery operation would require independent validation.

[Python training script](Machine_Learning/Training/train_sentinelai.py) · [Dataset](Dataset/SentinelAI_Dataset_14000.csv) · [Python and evaluation](Machine_Learning/) · [Native inference](Node3_EdgeAI/edge_inference.h) · [Test archive](Testing/Blynk/)

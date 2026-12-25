# 01 — Probe and Gateway Hardware Architecture

[Index](README.md)

The assembly guide describes the Probe’s physical build with the active LMC6482AIN stage. The HQ ESP32 (ESP32 QG in the French documentation) runs the Gateway firmware role. The assembly document does not cover its physical build. The Gateway blocks below are based on the `gateway` build environment and its firmware loop. [Assembly guide](../../hw/assemblage.md) · [platformio.ini](../../../platformio.ini) · [src/main.cpp](../../../src/main.cpp).

## Probe

| Block | Function and interface |
| --- | --- |
| Heltec WiFi LoRa 32 V4.3, ESP32-S3 | Controls acquisition, runs sensor fusion, formats Alert Frames, and manages the communication links. |
| HLK-LD2420 radar, 24 GHz | Provides a digital presence output and a UART link for commands and observations. The fusion firmware decodes the UART stream and uses range and radar energy readings when available. |
| 35 mm piezo disc | Converts mechanical vibrations into an electrical signal for structural listening. The active LMC6482AIN stage biases and amplifies the signal before it reaches the protected ADC input. |
| MPU-6050 IMU | Provides three-axis acceleration and rotation rates over I²C. The firmware uses them to assess Probe stability, invalidate radar observations while the Probe moves, and ignore knocks while it is handheld. |
| SX1262 LoRa radio and KCT8103L RF front end | Transmits Alert Frames, messages, and RF scan reports through the 915 MHz antenna. Receives commands and messages from HQ. |
| ESP32-S3 BLE and Wi-Fi | Periodically listens for BLE advertisements and, on demand, scans BLE followed by 2.4 GHz Wi-Fi. The shipped configuration disables SoftAP/UDP. |
| Power and field console | USB-C powers the board. The Probe supplies 3.3 V to the radar and IMU. The Android phone acts as the USB-OTG host for the bidirectional serial link. |

```mermaid
flowchart LR
    r["HLK-LD2420 radar"] <-->|"UART"| m["ESP32-S3<br/>Acquisition and fusion"]
    i["MPU-6050 IMU"] -->|"I²C · acceleration and rotation"| m
    p["35 mm piezo disc"] --> c["Analog conditioning"] -->|"ADC"| m
    b["Ambient radio signals"] -->|"BLE and Wi-Fi listening"| m
    m <-->|"SPI"| l["SX1262 and RF front end"] <-->|"Antenna · LoRa"| q["Gateway"]
    a["Android phone"] <-->|"Serial · USB-OTG"| m
    u["USB power"] -.-> m
    m -.->|"3.3 V rail"| r
    m -.->|"3.3 V rail"| i
```

[Physical assembly](../../hw/assemblage.md) · [Firmware configuration](../../../src/config.h) · [Radar driver](../../../src/hal/hal_radar.cpp) · [IMU driver](../../../src/hal/hal_imu.cpp) · [Piezo driver](../../../src/hal/hal_piezo.cpp) · [LoRa driver](../../../src/hal/hal_lora.cpp) · [Android link](../../../app/lib/platform/probe_link_usb.dart).

## HQ ESP32 — Gateway

The Gateway uses the same Heltec ESP32-S3 target, SX1262 radio, and RF front end. It listens on LoRa while idle. It forwards Alert Frames byte for byte and adds radio measurements to the wrappers for tactical messages and RF scan reports. In the other direction, it converts serial command lines into radio frames. The `gateway` profile disables the Probe sensors and local RF scanning by default.

The Gateway’s USB link provides the serial port the Station opens on the PC. The PC also serves the Web console, which communicates with the Station over WebSocket. The `gateway` firmware does not carry telemetry over Wi-Fi. The assembly document provides no details on the HQ ESP32 power setup.

The common board initialization keeps the Vext rail powered on both boards, including when the firmware turns off the onboard display. [Board initialization](../../../src/hal/hal_board.cpp).

```mermaid
flowchart LR
    s["Probe"] <-->|"LoRa · antenna"| l["SX1262 and RF front end"]
    l <-->|"SPI"| q["HQ ESP32-S3<br/>Bidirectional relay"]
    q <-->|"USB · serial"| st["Local Station on PC"]
    st <-->|"Local WebSocket"| w["Operator Console"]
```

[Role and configuration](../../../src/config.h) · [Gateway firmware loop](../../../src/main.cpp) · [Radio](../../../src/hal/hal_lora.cpp) · [Station serial input](../../../station/main.py).

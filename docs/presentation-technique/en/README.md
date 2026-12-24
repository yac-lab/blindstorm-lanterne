# BlindStorm — Technical Overview

[Documentation index (French)](../../README.md) · [French version](../README.md)

BlindStorm is a Team Lanterne prototype designed to guide the search for people trapped under rubble when internet access and communications infrastructure are limited. The Probe combines radar observations and structural vibrations, using an inertial sensor to account for its own movement. It sends indications for the operator to interpret.

## End-to-end architecture

```mermaid
flowchart LR
    s["Probe<br/>Acquisition and fusion"] <-->|"LoRa 915 MHz"| p["Gateway<br/>HQ ESP32"]
    p <-->|"Serial over USB"| st["Local Station<br/>Python"]
    st <-->|"Local WebSocket · JSON"| w["Operator Console<br/>Flutter Web"]
    s <-->|"Serial over USB-OTG"| a["Field Console<br/>Flutter Android"]
    d["Bundled recordings and voice alerts"] --> w
    d --> a
```

The Probe decides locally when to produce an Alert Frame and makes the same bytes available over LoRa and USB-OTG. The Gateway forwards radio frames to the Station, which publishes readings and alerts to the Operator Console. The return path carries tactical messages and RF scan requests. The Android app can operate directly with the Probe without a Station. Standalone Demo mode uses bundled assets.

## Contents

1. [Probe and Gateway hardware architecture](01-hardware-architecture.md)
2. [Software architecture and protocols](02-software-architecture-and-protocols.md)
3. [Deployment, testing, and demonstration](03-deployment-testing-and-demo.md)

## Prototype status

| Area | Implemented or documented |
| --- | --- |
| Acquisition and fusion | HLK-LD2420 radar initialization and readings, MPU-6050 motion gating, piezo-based structural listening, embedded classification, and v2 Alert Frames. |
| Transport and operator interface | LoRa and serial relay, local WebSocket, Android USB-OTG input, bidirectional tactical messaging, on-demand RF scanning, local replay, and Haitian Creole voice alerts. |
| Documented physical checks | The assembly guide lists confirmed breadboard positions and measured voltages for the Probe’s active stage. |
| Software checks | The native C++, Python, and Flutter suites cover codecs, sensor-fusion scenarios, fragmented streams, WebSocket reconnection and state recovery, and commands. The verification script also covers builds and the Web asset audit. |

[Assembly document](../../hw/assemblage.md) · [Native tests](../../../test/native/) · [Station tests](../../../station/test_station.py) · [Application tests](../../../app/test/) · [Verification script](../../../scripts/verify.ps1).

On 24 December 2026 at `dcfb0a8`, both native suites (82 tests per role), all three PlatformIO builds (`probe`, `probe_diag`, `gateway`), the 56 Station tests, the 91 Flutter VM tests, Flutter analysis, and the Web build with its offline audit passed. The 11 guided diagnostic tests ran separately. See the [verification commands](03-deployment-testing-and-demo.md#build-and-verification) and [Probe bench results (French)](../../hw/diagnostic-sonde.md).

## Limitations

- Presence states and scores are outputs of the classifier and fusion rules. An alert identifies a signal for the operator to investigate. An idle state cannot rule out a person’s presence.
- Distance is the reading reported by the radar when the firmware considers it usable. It can be unknown. BLE and Wi-Fi observations yield device counts. They cannot locate or identify a victim.
- LoRa is half-duplex. Messages and requests are sent twice without a radio acknowledgment. RF scanning temporarily suspends LoRa on the Probe.
- The electrical checks and software suites cover the documented assembly and reproducible behaviors. The sources establish neither a guaranteed range under rubble nor a generalizable detection rate. Medical validation is outside their scope.
